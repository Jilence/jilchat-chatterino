// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/jiltv/Jiltv.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/MessageBuilder.hpp"
#include "providers/jiltv/JiltvAuth.hpp"
#include "providers/jiltv/JiltvPaint.hpp"
#include "providers/jiltv/JiltvStream.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "util/PostToThread.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QTimeZone>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <tuple>
#include <vector>

namespace chatterino {

using namespace Qt::Literals;

namespace {

constexpr int LOOKUP_BATCH = 100;
constexpr int LOOKUP_DELAY_MS = 150;
/// Changes arrive as events (user.cosmetics, user.personal_emotes), so
/// answers can be kept long; at 5 minutes every visible name was asked again
/// whenever the chat was drawn after that.
constexpr qint64 WORN_TTL_SECS = 30 * 60;
constexpr qint64 PERSONAL_TTL_SECS = 15 * 60;
constexpr int CATALOG_INTERVAL_MS = 10 * 60 * 1000;
/// A presence expires after 10 minutes
constexpr int PRESENCE_INTERVAL_MS = 5 * 60 * 1000;
/// How often paints with day phases check whether the next phase started.
constexpr int PHASE_CHECK_MS = 30 * 1000;
constexpr auto PRESENCE_MUTATION =
    "mutation($c: ID!) { updatePresence(channelId: $c) { lastSeenAt } }";

constexpr int FLAG_ZERO_WIDTH = 2;
constexpr int FLAG_PENDING = 16;

const QString WEB_URL = QStringLiteral("https://jiltv.app");

QString rarityName(const QString &r)
{
    static const std::unordered_map<QString, QString> names{
        {QStringLiteral("COMMON"), QStringLiteral("Common")},
        {QStringLiteral("UNCOMMON"), QStringLiteral("Uncommon")},
        {QStringLiteral("RARE"), QStringLiteral("Rare")},
        {QStringLiteral("EPIC"), QStringLiteral("Epic")},
        {QStringLiteral("LEGENDARY"), QStringLiteral("Legendary")},
        {QStringLiteral("MYTHIC"), QStringLiteral("Mythic")},
    };
    const auto it = names.find(r);
    return it == names.end() ? QString{} : it->second;
}

/// One set's emotes; `kind` goes into the tooltip ("Channel", "Global").
EmoteMap parseEmotes(const QJsonArray &emotes, const QString &cdn,
                     const QString &kind)
{
    EmoteMap map;
    const bool showPending = getSettings()->jiltvShowPendingEmotes;
    for (const auto &value : emotes)
    {
        const auto e = value.toObject();
        const auto id = e.value("id").toString();
        const auto name = e.value("name").toString();
        const int flags = e.value("f").toInt();
        if (id.isEmpty() || name.isEmpty() ||
            ((flags & FLAG_PENDING) != 0 && !showPending))
        {
            continue;
        }
        const auto version = QString::number(e.value("v").toInt());
        const QSize base(std::max(1, e.value("w").toInt(28)),
                         std::max(1, e.value("h").toInt(28)));
        const auto url = [&](int scale) {
            return Url{u"%1/%2/%3/%4x.webp"_s.arg(cdn, id, version,
                                                  QString::number(scale))};
        };
        auto tooltip = name.toHtmlEscaped() + QStringLiteral("<br>JilTV ") +
                       kind + QStringLiteral(" Emote");
        const auto original = e.value("original_name").toString();
        if (!original.isEmpty() && original != name)
        {
            tooltip +=
                QStringLiteral("<br>Alias of ") + original.toHtmlEscaped();
        }
        Emote emote{
            .name = EmoteName{name},
            .images =
                ImageSet{
                    Image::fromUrl(url(1), 1, base, Image::Source::Jiltv),
                    Image::fromUrl(url(2), 0.5, base * 2, Image::Source::Jiltv),
                    Image::fromUrl(url(4), 0.25, base * 4,
                                   Image::Source::Jiltv),
                },
            .tooltip = Tooltip{tooltip},
            .homePage = Url{WEB_URL + QStringLiteral("/emotes/") + id},
            .zeroWidth =
                e.value("zwo").toBool() || (flags & FLAG_ZERO_WIDTH) != 0,
            .id = EmoteId{id},
        };
        if (!original.isEmpty() && original != name)
        {
            emote.baseName = EmoteName{original};
        }
        // The key first: the right side of = runs first and moves `emote`.
        auto key = emote.name;
        map[key] = std::make_shared<const Emote>(std::move(emote));
    }
    return map;
}

/// One emote change announced in chat after a live update.
struct LiveChange {
    enum class Kind : std::uint8_t { Added, Removed, Renamed };
    Kind kind;
    QString name;
    QString oldName;
    EmotePtr old;
};

/// The emotes of a bootstrap answer: `{set: {emotes}}` or `{sets: [...]}`.
EmoteMap parseBootstrap(const QJsonObject &root, const QString &kind)
{
    const auto cdn = root.value("cdn").toString();
    if (root.contains("sets"))
    {
        EmoteMap map;
        for (const auto &set : root.value("sets").toArray())
        {
            for (auto &&[k, v] : parseEmotes(
                     set.toObject().value("emotes").toArray(), cdn, kind))
            {
                // The first set that has a name wins, like in the extension.
                map.try_emplace(k, v);
            }
        }
        return map;
    }
    return parseEmotes(root.value("set").toObject().value("emotes").toArray(),
                       cdn, kind);
}

}  // namespace

Jiltv &Jiltv::instance()
{
    static Jiltv instance;
    return instance;
}

Jiltv::Jiltv()
    : global_(std::make_shared<const EmoteMap>())
{
    this->catalogTimer_.setInterval(CATALOG_INTERVAL_MS);
    QObject::connect(&this->catalogTimer_, &QTimer::timeout, [this] {
        this->loadCatalog();
    });
    this->catalogTimer_.start();
    this->presenceTimer_.setInterval(PRESENCE_INTERVAL_MS);
    QObject::connect(&this->presenceTimer_, &QTimer::timeout,
                     &this->presenceTimer_, [this] {
                         this->updatePresence();
                     });
    this->presenceTimer_.start();
    // Paints with looks by time of day switch when a phase starts; the
    // chat is drawn again then, so names on screen change too.
    this->phaseTimer_.setInterval(PHASE_CHECK_MS);
    QObject::connect(&this->phaseTimer_, &QTimer::timeout, &this->phaseTimer_,
                     [this] {
                         this->updatePhases();
                     });
    this->phaseTimer_.start();
    this->network_ = new QNetworkAccessManager();
    QObject::connect(QCoreApplication::instance(),
                     &QCoreApplication::aboutToQuit, [this] {
                         this->channelStreams_.clear();
                         this->cosmeticsStream_.reset();
                         delete this->network_;
                         this->network_ = nullptr;
                     });
}

Jiltv::~Jiltv() = default;

QString Jiltv::apiUrl() const
{
    auto url = getSettings()->jiltvApiUrl.getValue().trimmed();
    while (url.endsWith(u'/'))
    {
        url.chop(1);
    }
    return url.isEmpty() ? QStringLiteral("https://api.jiltv.app") : url;
}

// --- cosmetics ---

void Jiltv::loadCatalog(const std::function<void(bool)> &done)
{
    if (!getSettings()->enableJiltv)
    {
        if (done)
        {
            done(false);
        }
        return;
    }
    NetworkRequest(
        QUrl(this->apiUrl() + QStringLiteral("/v1/cosmetics/catalog")))
        .timeout(30000)
        .onSuccess([this, done](const NetworkResult &result) {
            this->applyCatalog(result.parseJson());
            this->followCosmetics();
            if (done)
            {
                done(true);
            }
        })
        .onError([done](const NetworkResult &result) {
            qCWarning(chatterinoSeventv)
                << "JilTV catalog failed:" << result.formatError();
            if (done)
            {
                done(false);
            }
        })
        .execute();
}

void Jiltv::reloadCosmetics(const std::function<void(bool)> &done)
{
    {
        // Kept until the new answer is there, so nothing disappears
        const std::scoped_lock lock(this->mutex_);
        const auto stale = QDateTime::fromSecsSinceEpoch(0, QTimeZone::UTC);
        for (auto &[key, worn] : this->worn_)
        {
            worn.fetched = stale;
        }
    }
    this->loadCatalog(done);
}

void Jiltv::updatePhases()
{
    bool changed = false;
    {
        const auto update = [&changed](const std::shared_ptr<Paint> &paint) {
            if (auto *jp = dynamic_cast<JiltvPaint *>(paint.get());
                jp != nullptr && jp->hasPhases())
            {
                changed = jp->updatePhase() || changed;
            }
        };
        const std::scoped_lock lock(this->mutex_);
        for (const auto &[id, paint] : this->paints_)
        {
            update(paint);
        }
        // Drafts shown with a preview link are not in the catalog.
        for (const auto &[channel, preview] : this->previews_)
        {
            update(preview.paint);
        }
    }
    if (changed)
    {
        getApp()->getWindows()->invalidateChannelViewBuffers();
    }
}

namespace {

/// A catalog badge entry as an emote; `label` is the tooltip's last line.
EmotePtr makeBadge(const QJsonObject &b, const QString &cdn,
                   const QString &label)
{
    const auto id = b.value("id").toString();
    const auto image = b.value("data").toObject().value("image").toString();
    const Url url{cdn + QStringLiteral("/badges/") + image};
    const QSize base(18, 18);
    auto tooltip = b.value("name").toString().toHtmlEscaped();
    if (const auto r = rarityName(b.value("r").toString()); !r.isEmpty())
    {
        tooltip += QStringLiteral(" (") + r + QStringLiteral(")");
    }
    tooltip += QStringLiteral("<br>") + label;
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{QStringLiteral("jiltv:") + id},
        .images =
            ImageSet{
                Image::fromAutoscaledUrl(url, 18, Image::Source::Jiltv),
                Image::fromUrl(url, 0.5, base * 2, Image::Source::Jiltv),
                Image::fromUrl(url, 0.25, base * 4, Image::Source::Jiltv),
            },
        .tooltip = Tooltip{tooltip},
        .homePage = Url{WEB_URL},
        .id = EmoteId{id},
    });
}

}  // namespace

void Jiltv::applyCatalog(const QJsonObject &root)
{
    const auto cdn = root.value("cdn").toString();
    std::unordered_map<QString, std::shared_ptr<Paint>> paints;
    for (const auto &value : root.value("paints").toArray())
    {
        const auto p = value.toObject();
        const auto id = p.value("id").toString();
        if (id.isEmpty())
        {
            continue;
        }
        auto name = p.value("name").toString();
        if (const auto r = rarityName(p.value("r").toString()); !r.isEmpty())
        {
            name += QStringLiteral(" (") + r + QStringLiteral(")");
        }
        paints[id] = std::make_shared<JiltvPaint>(
            id, name, p.value("data").toObject(), cdn,
            p.value("texture").toObject(), p.value("phaseTextures").toObject());
    }

    std::unordered_map<QString, EmotePtr> badges;
    for (const auto &value : root.value("badges").toArray())
    {
        const auto b = value.toObject();
        const auto id = b.value("id").toString();
        const auto data = b.value("data").toObject();
        const auto image = data.value("image").toString();
        if (id.isEmpty() || image.isEmpty())
        {
            continue;
        }
        badges[id] = makeBadge(b, cdn, QStringLiteral("JilTV Badge"));
    }

    // Frames are square, transparent in the middle, and drawn at 120 % of
    // the profile picture
    std::unordered_map<QString, ImagePtr> frames;
    const auto decorations = root.value("decorations").toArray();
    for (const auto &value : decorations)
    {
        const auto d = value.toObject();
        const auto id = d.value("id").toString();
        const auto image = d.value("data").toObject().value("image").toString();
        if (id.isEmpty() || image.isEmpty())
        {
            continue;
        }
        frames[id] = frameImage(cdn + QStringLiteral("/decorations/") + image);
    }

    // Name fonts: a TTF each (the WOFF2 pieces are for browsers). Files are
    // only fetched when a name needs one; loaded ones are kept.
    std::unordered_map<QString, NameFontEntry> fonts;
    for (const auto &value : root.value("fonts").toArray())
    {
        const auto f = value.toObject();
        const auto id = f.value("id").toString();
        const auto data = f.value("data").toObject();
        const auto ttf = data.value("ttf").toString();
        if (id.isEmpty() || ttf.isEmpty())
        {
            continue;
        }
        fonts[id] = {
            .ttf = ttf,
            .weight = data.value("weight").toInt(400),
            .italic = data.value("italic").toBool(),
            .hard = data.value("hard").toBool(),
            // Out of range or missing: as the clients do, 1 and 0.
            .scale =
                [&] {
                    const auto s = data.value("scale").toDouble(1);
                    return s >= 0.5 && s <= 3 ? s : 1.0;
                }(),
            .offset =
                [&] {
                    const auto o = data.value("offset").toDouble(0);
                    return o >= -0.5 && o <= 0.5 ? o : 0.0;
                }(),
        };
    }

    {
        const std::scoped_lock lock(this->mutex_);
        this->paints_ = std::move(paints);
        this->badges_ = std::move(badges);
        this->frames_ = std::move(frames);
        for (auto &[id, f] : fonts)
        {
            const auto old = this->fonts_.find(id);
            if (old != this->fonts_.end() && old->second.ttf == f.ttf)
            {
                f.family = old->second.family;
                f.loading = old->second.loading;
                f.failed = old->second.failed;
            }
        }
        this->fonts_ = std::move(fonts);
        this->cdn_ = cdn;
    }
    getApp()->getWindows()->invalidateChannelViewBuffers();
    WindowManager::notifyBadgesUpdated();
}

namespace {

/// Cache key of a login in a channel ("login#channel"; channel empty for
/// none): answers differ per channel (outfits, personal presets).
QString cacheKey(const QString &login, const QString &channel)
{
    return login.toLower() + QChar(u'#') + channel.toLower();
}

QString keyLogin(const QString &key)
{
    return key.section(u'#', 0, 0);
}

QString keyChannel(const QString &key)
{
    return key.section(u'#', 1);
}

/// Takes up to `limit` keys of one channel out of `pending` (one request
/// answers one channel). Returns the channel and whether a key in the batch
/// was in `fresh` (asked past the API's cache).
std::pair<QString, bool> takeBatch(QSet<QString> &pending,
                                   QSet<QString> &inFlight,
                                   QSet<QString> &fresh, QStringList &batch,
                                   qsizetype limit)
{
    if (pending.isEmpty())
    {
        return {};
    }
    const auto channel = keyChannel(*pending.begin());
    bool anyFresh = false;
    for (auto it = pending.begin();
         it != pending.end() && batch.size() < limit;)
    {
        if (keyChannel(*it) != channel)
        {
            ++it;
            continue;
        }
        batch.append(*it);
        inFlight.insert(*it);
        anyFresh |= fresh.remove(*it);
        it = pending.erase(it);
    }
    return {channel, anyFresh};
}

/// The lookup URL for the logins of `keys` in `channel`.
QUrl lookupUrl(const QString &api, const QString &path, const QStringList &keys,
               const QString &channel, bool fresh)
{
    QStringList logins;
    for (const auto &k : keys)
    {
        logins.append(keyLogin(k));
    }
    QUrl url(api + path);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("logins"), logins.join(u','));
    if (!channel.isEmpty())
    {
        query.addQueryItem(QStringLiteral("channel"), channel);
    }
    if (fresh)
    {
        // Right after a change: past the minute the API's answers are cached.
        query.addQueryItem(
            QStringLiteral("t"),
            QString::number(QDateTime::currentMSecsSinceEpoch()));
    }
    url.setQuery(query);
    return url;
}

}  // namespace

std::optional<Jiltv::Worn> Jiltv::worn(const QString &login,
                                       const QString &channel)
{
    if (!getSettings()->enableJiltv || login.isEmpty())
    {
        return std::nullopt;
    }
    const auto key = cacheKey(login, channel);
    const std::scoped_lock lock(this->mutex_);
    std::optional<Worn> out;
    const auto now = QDateTime::currentDateTimeUtc();
    const auto it = this->worn_.find(key);
    if (it != this->worn_.end())
    {
        out = it->second;
        if (it->second.fetched.secsTo(now) < WORN_TTL_SECS)
        {
            return out;
        }
    }
    // The same look everywhere: an answer for another channel (or none)
    // will do, so a chatter isn't asked again for every open split.
    if (const auto u = this->wornUniform_.find(keyLogin(key));
        u != this->wornUniform_.end() && u->second != key)
    {
        const auto other = this->worn_.find(u->second);
        if (other != this->worn_.end() && other->second.uniform &&
            other->second.fetched.secsTo(now) < WORN_TTL_SECS)
        {
            return other->second;
        }
    }
    if (!this->inFlight_.contains(key))
    {
        this->pending_.insert(key);
        if (!this->flushScheduled_)
        {
            this->flushScheduled_ = true;
            postToThread([this] {
                QTimer::singleShot(LOOKUP_DELAY_MS, [this] {
                    this->flushLookups();
                });
            });
        }
    }
    return out;
}

bool Jiltv::storeWorn(const QString &key, const QString &paint,
                      const QString &badge, const std::optional<QString> &frame,
                      const std::optional<QString> &banner,
                      const std::optional<QString> &avatar,
                      const std::optional<QString> &font, bool &badgeChanged)
{
    auto &slot = this->worn_[key];
    const auto newFrame = frame.value_or(slot.frame);
    const auto newBanner = banner.value_or(slot.banner);
    const auto newAvatar = avatar.value_or(slot.avatar);
    const auto newFont = font.value_or(slot.font);
    const bool changed = slot.paint != paint || slot.badge != badge ||
                         slot.frame != newFrame || slot.banner != newBanner ||
                         slot.avatar != newAvatar || slot.font != newFont;
    badgeChanged |= slot.badge != badge;
    // Another font changes the width of the name: a redraw isn't enough.
    // Always queued: the caller holds mutex_, and laying out asks nameFont(),
    // which takes it again (postToThread would run it right here on the GUI
    // thread).
    if (slot.font != newFont && !this->fontLayoutQueued_.exchange(true))
    {
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [this] {
                this->fontLayoutQueued_ = false;
                getApp()->getWindows()->forceLayoutChannelViews();
            },
            Qt::QueuedConnection);
    }
    slot = {
        .paint = paint,
        .badge = badge,
        .fetched = QDateTime::currentDateTimeUtc(),
        .frame = newFrame,
        .banner = newBanner,
        .avatar = newAvatar,
        .font = newFont,
        .uniform = slot.uniform,
    };
    return changed;
}

void Jiltv::flushLookups()
{
    QStringList batch;
    QString channel;
    bool fresh = false;
    {
        const std::scoped_lock lock(this->mutex_);
        this->flushScheduled_ = false;
        std::tie(channel, fresh) = takeBatch(this->pending_, this->inFlight_,
                                             this->fresh_, batch, LOOKUP_BATCH);
        if (!this->pending_.isEmpty())
        {
            this->flushScheduled_ = true;
            QTimer::singleShot(LOOKUP_DELAY_MS, [this] {
                this->flushLookups();
            });
        }
    }
    if (batch.isEmpty())
    {
        return;
    }

    // `fresh`: asked again after a change, so names already drawn get their
    // new badge too (badges are part of the built message).
    const auto finish = [this, batch, fresh](const QJsonObject &users,
                                             bool ok) {
        bool changed = false;
        bool badgeChanged = false;
        {
            const std::scoped_lock lock(this->mutex_);
            for (const auto &key : batch)
            {
                this->inFlight_.remove(key);
                if (!ok)
                {
                    continue;  // asked again the next time it's drawn
                }
                const auto u = users.value(keyLogin(key)).toObject();
                changed |= this->storeWorn(
                    key, u.value("p").toString(), u.value("b").toString(),
                    u.value("d").toString(), u.value("bn").toString(),
                    u.value("av").toString(), u.value("f").toString(),
                    badgeChanged);
            }
        }
        if (changed)
        {
            getApp()->getWindows()->invalidateChannelViewBuffers();
        }
        if (fresh && badgeChanged)
        {
            WindowManager::notifyBadgesUpdated();
        }
    };

    if (!this->combinedUnsupported_)
    {
        // One request for the look and the personal emotes.
        NetworkRequest(lookupUrl(this->apiUrl(),
                                 QStringLiteral("/v1/chat/twitch"), batch,
                                 channel, fresh))
            .timeout(20000)
            .onSuccess([this, batch, fresh](const NetworkResult &result) {
                {
                    const std::scoped_lock lock(this->mutex_);
                    for (const auto &key : batch)
                    {
                        this->inFlight_.remove(key);
                    }
                }
                this->storeCombined(batch, result.parseJson(), fresh);
            })
            .onError([this, batch, finish](const NetworkResult &result) {
                if (result.status() == 404)
                {
                    this->combinedUnsupported_ = true;
                    // An older server: ask again the separate way.
                    {
                        const std::scoped_lock lock(this->mutex_);
                        for (const auto &key : batch)
                        {
                            this->pending_.insert(key);
                        }
                    }
                    finish({}, false);
                    QTimer::singleShot(0, [this] {
                        this->flushLookups();
                    });
                    return;
                }
                finish({}, false);
            })
            .execute();
        return;
    }

    NetworkRequest(lookupUrl(this->apiUrl(),
                             QStringLiteral("/v1/cosmetics/twitch"), batch,
                             channel, fresh))
        .timeout(20000)
        .onSuccess([finish](const NetworkResult &result) {
            finish(result.parseJson().value("users").toObject(), true);
        })
        .onError([finish](const NetworkResult &) {
            finish({}, false);
        })
        .execute();
}

void Jiltv::storeCombined(const QStringList &keys, const QJsonObject &root,
                          bool fresh)
{
    const auto users = root.value("users").toObject();
    const auto cdn = root.value("cdn").toString();
    const auto now = QDateTime::currentDateTimeUtc();
    bool changed = false;
    bool badgeChanged = false;
    {
        const std::scoped_lock lock(this->mutex_);
        for (const auto &key : keys)
        {
            const auto login = keyLogin(key);
            // Chatters with nothing are left out of the answer.
            const auto u = users.value(login).toObject();
            changed |= this->storeWorn(
                key, u.value("p").toString(), u.value("b").toString(),
                u.value("d").toString(), u.value("bn").toString(),
                u.value("av").toString(), u.value("f").toString(),
                badgeChanged);
            const bool sameLook = !u.value("o").toBool();
            this->worn_[key].uniform = sameLook;
            if (sameLook)
            {
                this->wornUniform_[login] = key;
            }
            else
            {
                this->wornUniform_.erase(login);
            }
            this->pending_.remove(key);

            const bool sameEmotes = !u.value("pc").toBool();
            this->personal_[key] = {
                .emotes = std::make_shared<const EmoteMap>(parseEmotes(
                    u.value("e").toArray(), cdn, QStringLiteral("Personal"))),
                .fetched = now,
                .uniform = sameEmotes,
            };
            if (sameEmotes)
            {
                this->personalUniform_[login] = key;
            }
            else
            {
                this->personalUniform_.erase(login);
            }
            this->personalPending_.remove(key);
        }
    }
    if (changed)
    {
        getApp()->getWindows()->invalidateChannelViewBuffers();
    }
    if (fresh && badgeChanged)
    {
        WindowManager::notifyBadgesUpdated();
    }
}

void Jiltv::refreshWorn(const QString &login)
{
    const QString prefix = login.toLower() + QChar(u'#');
    {
        const std::scoped_lock lock(this->mutex_);
        bool any = false;
        for (const auto &[key, w] : this->worn_)
        {
            if (key.startsWith(prefix) && !this->inFlight_.contains(key))
            {
                this->pending_.insert(key);
                this->fresh_.insert(key);
                any = true;
            }
        }
        if (!any || this->flushScheduled_)
        {
            return;
        }
        this->flushScheduled_ = true;
    }
    QTimer::singleShot(0, [this] {
        this->flushLookups();
    });
}

void Jiltv::prefetch(const QString &login, const QString &channel)
{
    (void)this->worn(login, channel);
}

std::shared_ptr<Paint> Jiltv::paint(const QString &login,
                                    const QString &channel)
{
    if (this->previewsActive_.load(std::memory_order_relaxed) &&
        !channel.isEmpty())
    {
        const std::scoped_lock lock(this->mutex_);
        if (const auto it = this->previews_.find(channel.toLower());
            it != this->previews_.end() && it->second.paint)
        {
            return it->second.paint;
        }
    }
    const auto w = this->worn(login, channel);
    if (!w || w->paint.isEmpty())
    {
        return nullptr;
    }
    const std::scoped_lock lock(this->mutex_);
    const auto it = this->paints_.find(w->paint);
    return it == this->paints_.end() ? nullptr : it->second;
}

ImagePtr Jiltv::frame(const QString &login, const QString &channel)
{
    if (!getSettings()->showJiltvFrames)
    {
        return nullptr;
    }
    const auto w = this->worn(login, channel);
    if (!w || w->frame.isEmpty())
    {
        return nullptr;
    }
    return this->frameById(w->frame);
}

QString Jiltv::bannerUrl(const QString &login)
{
    if (!getSettings()->showUsercardBanners ||
        getSettings()->usercardBannerSource.getValue() ==
            QStringLiteral("twitch"))
    {
        return {};
    }
    // The banner is the same in every channel.
    const auto w = this->worn(login, {});
    if (!w || w->banner.isEmpty())
    {
        return {};
    }
    const std::scoped_lock lock(this->mutex_);
    if (this->cdn_.isEmpty())
    {
        return {};  // the catalog isn't there yet
    }
    return this->cdn_ + QStringLiteral("/banners/") + w->banner +
           QStringLiteral("/card.webp");
}

QString Jiltv::avatarUrl(const QString &login)
{
    if (!getSettings()->showJiltvAvatars)
    {
        return {};
    }
    // The picture is the same in every channel.
    const auto w = this->worn(login, {});
    if (!w || w->avatar.isEmpty())
    {
        return {};
    }
    const std::scoped_lock lock(this->mutex_);
    if (this->cdn_.isEmpty())
    {
        return {};  // the catalog isn't there yet
    }
    return this->cdn_ + QStringLiteral("/avatars/") + w->avatar +
           QStringLiteral("/full.webp");
}

Jiltv::NameFont Jiltv::makeNameFont(const NameFontEntry &f, const QFont &base)
{
    QFont font(base);
    font.setFamilies({f.family});
    font.setWeight(static_cast<QFont::Weight>(f.weight));
    font.setItalic(f.italic);
    // Size in pixels (1 em), like the font-size the web clients use.
    qreal px = 0;
    if (font.pointSizeF() > 0)
    {
        font.setPointSizeF(font.pointSizeF() * f.scale);
        px = font.pointSizeF() * QFontMetricsF(font).fontDpi() / 72.0;
    }
    else if (font.pixelSize() > 0)
    {
        font.setPixelSize(std::max(1, qRound(font.pixelSize() * f.scale)));
        px = font.pixelSize();
    }
    return NameFont{.font = font, .shift = f.offset * px};
}

std::optional<Jiltv::NameFont> Jiltv::nameFont(const QString &login,
                                               const QString &channel,
                                               const QFont &base)
{
    auto *s = getSettings();
    if (!s->enableJiltv || !s->showJiltvFonts)
    {
        return std::nullopt;
    }
    if (this->previewsActive_.load(std::memory_order_relaxed) &&
        !channel.isEmpty())
    {
        const std::scoped_lock lock(this->mutex_);
        const auto it = this->previews_.find(channel.toLower());
        if (it != this->previews_.end() && it->second.font)
        {
            const auto &f = *it->second.font;
            if (f.family.isEmpty() || (f.hard && s->hideHardJiltvFonts))
            {
                return std::nullopt;
            }
            return makeNameFont(f, base);
        }
    }
    const auto w = this->worn(login, channel);
    if (!w || w->font.isEmpty())
    {
        return std::nullopt;
    }
    if (s->hideHardJiltvFonts)
    {
        const std::scoped_lock lock(this->mutex_);
        const auto it = this->fonts_.find(w->font);
        if (it != this->fonts_.end() && it->second.hard)
        {
            return std::nullopt;
        }
    }
    return this->fontById(w->font, base);
}

std::optional<Jiltv::NameFont> Jiltv::fontById(const QString &id,
                                               const QFont &base)
{
    if (id.isEmpty())
    {
        return std::nullopt;
    }
    QString url;
    {
        const std::scoped_lock lock(this->mutex_);
        const auto it = this->fonts_.find(id);
        if (it == this->fonts_.end() || this->cdn_.isEmpty())
        {
            return std::nullopt;
        }
        auto &f = it->second;
        if (!f.family.isEmpty())
        {
            return makeNameFont(f, base);
        }
        if (f.loading || f.failed)
        {
            return std::nullopt;
        }
        f.loading = true;
        url = this->cdn_ + QStringLiteral("/fonts/") + f.ttf;
    }
    this->loadFont(id, url);
    return std::nullopt;
}

void Jiltv::loadFont(const QString &id, const QString &url)
{
    NetworkRequest(QUrl(url))
        .timeout(30000)
        .onSuccess([this, id](const NetworkResult &result) {
            const auto data = result.getData();
            postToThread([this, id, data] {
                // Added under its own family name; the file stays loaded for
                // the session.
                const auto added =
                    QFontDatabase::addApplicationFontFromData(data);
                const auto families =
                    added < 0 ? QStringList{}
                              : QFontDatabase::applicationFontFamilies(added);
                {
                    const std::scoped_lock lock(this->mutex_);
                    const auto it = this->fonts_.find(id);
                    if (it != this->fonts_.end())
                    {
                        it->second.loading = false;
                        it->second.failed = families.isEmpty();
                        if (!families.isEmpty())
                        {
                            it->second.family = families.front();
                        }
                    }
                }
                if (families.isEmpty())
                {
                    qCWarning(chatterinoSeventv)
                        << "JilTV font could not be read:" << id;
                    return;
                }
                getApp()->getWindows()->forceLayoutChannelViews();
            });
        })
        .onError([this, id](const NetworkResult &result) {
            qCWarning(chatterinoSeventv)
                << "JilTV font failed:" << result.formatError();
            const std::scoped_lock lock(this->mutex_);
            const auto it = this->fonts_.find(id);
            if (it != this->fonts_.end())
            {
                it->second.loading = false;
                it->second.failed = true;
            }
        })
        .execute();
}

ImagePtr Jiltv::frameImage(const QString &url)
{
    constexpr int frameDecodeSize = 160;
    return Image::fromUrl(Url{url}, 1.0,
                          QSize(frameDecodeSize, frameDecodeSize),
                          Image::Source::Jiltv);
}

ImagePtr Jiltv::frameById(const QString &id) const
{
    const std::scoped_lock lock(this->mutex_);
    const auto it = this->frames_.find(id);
    return it == this->frames_.end() ? nullptr : it->second;
}

std::shared_ptr<Paint> Jiltv::paintById(const QString &id) const
{
    const std::scoped_lock lock(this->mutex_);
    const auto it = this->paints_.find(id);
    return it == this->paints_.end() ? nullptr : it->second;
}

EmotePtr Jiltv::badge(const QString &login, const QString &channel)
{
    if (!getSettings()->showBadgesJiltv)
    {
        return nullptr;
    }
    if (this->previewsActive_.load(std::memory_order_relaxed) &&
        !channel.isEmpty())
    {
        const std::scoped_lock lock(this->mutex_);
        if (const auto it = this->previews_.find(channel.toLower());
            it != this->previews_.end() && it->second.badge)
        {
            return it->second.badge;
        }
    }
    const auto w = this->worn(login, channel);
    if (!w || w->badge.isEmpty())
    {
        return nullptr;
    }
    const std::scoped_lock lock(this->mutex_);
    const auto it = this->badges_.find(w->badge);
    return it == this->badges_.end() ? nullptr : it->second;
}

// --- developer previews ---

void Jiltv::setPreview(const QString &channel, const QString &link,
                       std::function<void(bool, const QString &)> done)
{
    if (!this->previewTimerWired_)
    {
        // Qt::UniqueConnection doesn't work with lambdas (the connect fails
        // and the timer ticks for nothing), so wire it exactly once.
        this->previewTimerWired_ = true;
        this->previewTimer_.setInterval(3000);
        QObject::connect(&this->previewTimer_, &QTimer::timeout,
                         &this->previewTimer_, [this] {
                             this->refreshPreviews();
                         });
    }
    const auto key = channel.toLower();
    quint64 generation;
    {
        const std::scoped_lock lock(this->mutex_);
        generation = ++this->nextPreviewGeneration_;
        this->previewGenerations_[key] = generation;
        if (const auto it = this->previews_.find(key);
            it != this->previews_.end())
        {
            it->second.refreshing.clear();
        }
    }
    this->fetchPreview(key, link.trimmed(), generation, std::move(done));
}

void Jiltv::fetchPreview(const QString &key, const QString &link,
                         quint64 generation,
                         std::function<void(bool, const QString &)> done)
{
    // A full link is used as it is (it may point at a local server); a bare
    // token goes to the configured API.
    QUrl url(link);
    if (!link.startsWith(QStringLiteral("http")))
    {
        url = QUrl(this->apiUrl() + QStringLiteral("/v1/cosmetics/preview/") +
                   link.section('/', -1));
    }
    NetworkRequest(url)
        .timeout(15000)
        .onSuccess([this, key, link, generation,
                    done](const NetworkResult &result) {
            const auto hash = QCryptographicHash::hash(
                result.getData(), QCryptographicHash::Sha1);
            {
                // Unchanged since last time (the usual refresh): nothing to do.
                const std::scoped_lock lock(this->mutex_);
                const auto g = this->previewGenerations_.find(key);
                if (g == this->previewGenerations_.end() ||
                    g->second != generation || !getSettings()->jiltvDeveloper)
                {
                    return;
                }
                const auto it = this->previews_.find(key);
                if (!done && (it == this->previews_.end() ||
                              (it->second.paintLink == link &&
                               it->second.paintHash == hash) ||
                              (it->second.badgeLink == link &&
                               it->second.badgeHash == hash) ||
                              (it->second.fontLink == link &&
                               it->second.fontHash == hash) ||
                              (it->second.paintLink != link &&
                               it->second.badgeLink != link &&
                               it->second.fontLink != link)))
                {
                    return;
                }
            }
            const auto root = result.parseJson();
            const auto cdn = root.value("cdn").toString();
            std::shared_ptr<Paint> paint;
            EmotePtr badge;
            std::shared_ptr<NameFontEntry> font;
            QString fontURL;
            QString name;
            if (const auto paints = root.value("paints").toArray();
                !paints.isEmpty())
            {
                const auto p = paints.first().toObject();
                name = p.value("name").toString();
                paint = std::make_shared<JiltvPaint>(
                    p.value("id").toString(),
                    name + QStringLiteral(" (Preview)"),
                    p.value("data").toObject(), cdn,
                    p.value("texture").toObject(),
                    p.value("phaseTextures").toObject());
            }
            else if (const auto badges = root.value("badges").toArray();
                     !badges.isEmpty())
            {
                const auto b = badges.first().toObject();
                name = b.value("name").toString();
                badge = makeBadge(b, cdn, QStringLiteral("JilTV Preview"));
            }
            else if (const auto fonts = root.value("fonts").toArray();
                     !fonts.isEmpty())
            {
                const auto f = fonts.first().toObject();
                const auto data = f.value("data").toObject();
                const auto ttf = data.value("ttf").toString();
                if (!f.value("id").toString().isEmpty() && !ttf.isEmpty() &&
                    !cdn.isEmpty())
                {
                    name = f.value("name").toString();
                    const auto scale = data.value("scale").toDouble(1);
                    const auto offset = data.value("offset").toDouble(0);
                    font = std::make_shared<NameFontEntry>();
                    font->ttf = ttf;
                    font->weight = data.value("weight").toInt(400);
                    font->italic = data.value("italic").toBool();
                    font->hard = data.value("hard").toBool();
                    font->scale = scale >= 0.5 && scale <= 3 ? scale : 1;
                    font->offset = offset >= -0.5 && offset <= 0.5 ? offset : 0;
                    fontURL = cdn + QStringLiteral("/fonts/") + ttf;
                }
            }
            if (!paint && !badge && !font)
            {
                if (done)
                {
                    done(false, QStringLiteral(
                                    "The link has no paint, badge or font."));
                }
                return;
            }
            {
                const std::scoped_lock lock(this->mutex_);
                auto &slot = this->previews_[key];
                if (paint)
                {
                    slot.paint = paint;
                    slot.paintLink = link;
                    slot.paintHash = hash;
                }
                else if (font)
                {
                    // Size/offset edits reuse the downloaded file. Keep draft
                    // fonts separate from the published catalog and other chats.
                    if (slot.font && slot.fontURL == fontURL)
                    {
                        font->family = slot.font->family;
                    }
                    slot.font = font;
                    slot.fontLink = link;
                    slot.fontURL = fontURL;
                    slot.fontHash = hash;
                }
                else
                {
                    slot.badge = badge;
                    slot.badgeLink = link;
                    slot.badgeHash = hash;
                }
                slot.name = name;
            }
            this->previewsActive_ = true;
            this->previewTimer_.start();
            getApp()->getWindows()->forceLayoutChannelViews();
            if (font && font->family.isEmpty())
            {
                this->loadPreviewFont(key, font, fontURL);
            }
            WindowManager::notifyBadgesUpdated();
            if (done)
            {
                done(true, name);
            }
        })
        .onError([done](const NetworkResult &result) {
            // Refreshes stay quiet: the next one tries again.
            if (done)
            {
                done(false, result.formatError());
            }
        })
        .finally([this, key, link, generation] {
            const std::scoped_lock lock(this->mutex_);
            const auto g = this->previewGenerations_.find(key);
            const auto it = this->previews_.find(key);
            if (g != this->previewGenerations_.end() &&
                g->second == generation && it != this->previews_.end())
            {
                it->second.refreshing.remove(link);
            }
        })
        .execute();
}

void Jiltv::loadPreviewFont(const QString &channel,
                            const std::shared_ptr<NameFontEntry> &font,
                            const QString &url)
{
    NetworkRequest(QUrl(url))
        .timeout(30000)
        .onSuccess([this, channel, font](const NetworkResult &result) {
            const auto data = result.getData();
            postToThread([this, channel, font, data] {
                {
                    const std::scoped_lock lock(this->mutex_);
                    const auto it = this->previews_.find(channel);
                    if (!getSettings()->jiltvDeveloper ||
                        it == this->previews_.end() || it->second.font != font)
                    {
                        return;
                    }
                }
                const auto added =
                    QFontDatabase::addApplicationFontFromData(data);
                const auto families =
                    added < 0 ? QStringList{}
                              : QFontDatabase::applicationFontFamilies(added);
                {
                    const std::scoped_lock lock(this->mutex_);
                    font->failed = families.isEmpty();
                    if (!families.isEmpty())
                    {
                        font->family = families.front();
                    }
                }
                getApp()->getWindows()->forceLayoutChannelViews();
            });
        })
        .onError([this, font](const NetworkResult &) {
            // Retry on a subsequent studio save or when the link is entered again.
            const std::scoped_lock lock(this->mutex_);
            font->failed = true;
        })
        .execute();
}

void Jiltv::refreshPreviews()
{
    // Developer mode switched off meanwhile: end everything, timer included.
    if (!getSettings()->jiltvDeveloper)
    {
        this->clearPreviews();
        return;
    }
    std::vector<std::tuple<QString, QString, quint64>> links;
    {
        const std::scoped_lock lock(this->mutex_);
        for (auto &[key, p] : this->previews_)
        {
            for (const auto &link : {p.paintLink, p.badgeLink, p.fontLink})
            {
                if (!link.isEmpty() && !p.refreshing.contains(link))
                {
                    p.refreshing.insert(link);
                    links.emplace_back(key, link,
                                       this->previewGenerations_.at(key));
                }
            }
        }
    }
    if (links.empty())
    {
        this->previewsChanged();
        return;
    }
    for (const auto &[key, link, generation] : links)
    {
        this->fetchPreview(key, link, generation, {});
    }
}

bool Jiltv::clearPreview(const QString &channel)
{
    bool had = false;
    {
        const std::scoped_lock lock(this->mutex_);
        had = this->previews_.erase(channel.toLower()) > 0;
        this->previewGenerations_.erase(channel.toLower());
    }
    if (had)
    {
        getApp()->getWindows()->forceLayoutChannelViews();
        WindowManager::notifyBadgesUpdated();
    }
    this->previewsChanged();
    return had;
}

void Jiltv::previewsChanged()
{
    bool any = false;
    {
        const std::scoped_lock lock(this->mutex_);
        any = !this->previews_.empty();
    }
    this->previewsActive_ = any;
    if (!any)
    {
        this->previewTimer_.stop();
    }
}

void Jiltv::clearPreviews()
{
    {
        const std::scoped_lock lock(this->mutex_);
        this->previews_.clear();
        this->previewGenerations_.clear();
    }
    this->previewsChanged();
    getApp()->getWindows()->forceLayoutChannelViews();
    WindowManager::notifyBadgesUpdated();
}

std::vector<std::pair<QString, QString>> Jiltv::previews() const
{
    const std::scoped_lock lock(this->mutex_);
    std::vector<std::pair<QString, QString>> out;
    out.reserve(this->previews_.size());
    for (const auto &[channel, p] : this->previews_)
    {
        out.emplace_back(channel, p.name);
    }
    return out;
}

// --- emotes ---

void Jiltv::loadGlobalEmotes()
{
    if (!getSettings()->enableJiltv || !getSettings()->enableJiltvEmotes)
    {
        const std::scoped_lock lock(this->mutex_);
        this->global_ = std::make_shared<const EmoteMap>();
        return;
    }
    NetworkRequest(QUrl(this->apiUrl() + QStringLiteral("/v1/sets/global")))
        .timeout(30000)
        .onSuccess([this](const NetworkResult &result) {
            auto map = std::make_shared<const EmoteMap>(
                parseBootstrap(result.parseJson(), QStringLiteral("Global")));
            const std::scoped_lock lock(this->mutex_);
            this->global_ = std::move(map);
        })
        .execute();
}

void Jiltv::loadChannelEmotes(const QString &roomId,
                              std::function<void(int)> done)
{
    if (roomId.isEmpty() || !getSettings()->enableJiltv ||
        !getSettings()->enableJiltvEmotes)
    {
        {
            const std::scoped_lock lock(this->mutex_);
            this->channels_.erase(roomId);
            this->channelSetNames_.erase(roomId);
        }
        if (done)
        {
            done(NO_JILTV_EMOTES);
        }
        return;
    }
    NetworkRequest(QUrl(this->apiUrl() +
                        QStringLiteral("/v1/channels/twitch/") + roomId +
                        QStringLiteral("/bootstrap")))
        .timeout(30000)
        .onSuccess([this, roomId, done](const NetworkResult &result) {
            const auto root = result.parseJson();
            auto map = std::make_shared<const EmoteMap>(
                parseBootstrap(root, QStringLiteral("Channel")));
            auto setName =
                root.value("set").toObject().value("name").toString();
            const auto channelId =
                root.value("channel").toObject().value("id").toString();
            const auto n = static_cast<int>(map->size());
            qCDebug(chatterinoSeventv)
                << "JilTV: channel" << roomId << "has" << n << "emotes";
            {
                const std::scoped_lock lock(this->mutex_);
                this->channels_[roomId] = std::move(map);
                this->channelSetNames_[roomId] = std::move(setName);
                this->channelIds_[roomId] = channelId;
            }
            // Closed while loading: no stream for a chat that's gone.
            if (!getApp()
                     ->getTwitch()
                     ->getChannelOrEmptyByID(roomId)
                     ->isEmpty())
            {
                this->follow(roomId);
            }
            this->reportPresence(roomId);
            if (done)
            {
                done(n);
            }
        })
        .onError([this, roomId, done](const NetworkResult &result) {
            // 404: the channel doesn't use JilTV.
            qCWarning(chatterinoSeventv)
                << "JilTV: channel" << roomId
                << "emotes failed:" << result.formatError();
            {
                const std::scoped_lock lock(this->mutex_);
                this->channels_.erase(roomId);
                this->channelSetNames_.erase(roomId);
            }
            if (done)
            {
                done(result.status() == 404 ? NO_JILTV_EMOTES
                                            : JILTV_EMOTES_FAILED);
            }
        })
        .execute();
}

void Jiltv::updatePresence()
{
    getApp()->getTwitch()->forEachChannel([this](const ChannelPtr &chan) {
        if (const auto *channel = dynamic_cast<TwitchChannel *>(chan.get()))
        {
            this->reportPresence(channel->roomId());
        }
    });
}

void Jiltv::reportPresence(const QString &roomId)
{
    if (!getSettings()->enableJiltv || roomId.isEmpty())
    {
        return;
    }
    QString channelId;
    {
        const std::scoped_lock lock(this->mutex_);
        const auto it = this->channelIds_.find(roomId);
        if (it == this->channelIds_.end() || it->second.isEmpty())
        {
            return;  // the channel doesn't use JilTV
        }
        channelId = it->second;
    }

    JiltvAuth::instance().load(QCoreApplication::instance(), [channelId] {
        auto &auth = JiltvAuth::instance();
        if (!auth.signedIn())
        {
            return;
        }
        auth.graphql(
            QString::fromLatin1(PRESENCE_MUTATION), {{"c", channelId}},
            [](const QJsonObject &) {},
            [channelId](const QString &error) {
                qCDebug(chatterinoSeventv)
                    << "JilTV: presence in" << channelId << "failed:" << error;
            });
    });
}

std::shared_ptr<const EmoteMap> Jiltv::channelEmotes(
    const QString &roomId) const
{
    if (!getSettings()->enableJiltv || !getSettings()->enableJiltvEmotes)
    {
        return nullptr;
    }
    const std::scoped_lock lock(this->mutex_);
    const auto it = this->channels_.find(roomId);
    return it == this->channels_.end() ? nullptr : it->second;
}

void Jiltv::loadPersonalEmotes(const QString &login, std::function<void()> done,
                               const QString &channel)
{
    if (login.isEmpty() || !getSettings()->enableJiltv ||
        !getSettings()->enableJiltvEmotes)
    {
        return;
    }
    const auto key = cacheKey(login, channel);
    NetworkRequest(lookupUrl(this->apiUrl(),
                             QStringLiteral("/v1/personal-emotes/twitch"),
                             {key}, keyChannel(key), false))
        .timeout(30000)
        .onSuccess(
            [this, key, done = std::move(done)](const NetworkResult &result) {
                this->storePersonalEmotes({key}, result.parseJson());
                if (done)
                {
                    done();
                }
            })
        .execute();
}

void Jiltv::storePersonalEmotes(const QStringList &keys,
                                const QJsonObject &root)
{
    const auto users = root.value("users").toObject();
    const auto cdn = root.value("cdn").toString();
    const auto now = QDateTime::currentDateTimeUtc();
    const std::scoped_lock lock(this->mutex_);
    for (const auto &key : keys)
    {
        this->personal_[key] = {
            .emotes = std::make_shared<const EmoteMap>(
                parseEmotes(users.value(keyLogin(key)).toArray(), cdn,
                            QStringLiteral("Personal"))),
            .fetched = now,
        };
    }
}

std::optional<EmotePtr> Jiltv::personalEmote(const QString &login,
                                             EmoteNameView name,
                                             const QString &channel)
{
    const auto emotes = this->usePersonalEmotes(login, channel);
    if (!emotes)
    {
        return std::nullopt;
    }
    const auto it = emotes->find(name);
    return it == emotes->end() ? std::nullopt : std::optional(it->second);
}

JiltvEmoteScope Jiltv::emoteScope(const QString &login, const QString &roomId,
                                  const QString &channel)
{
    return {
        .personal =
            JiltvEmoteLookup::of(this->usePersonalEmotes(login, channel)),
        .channel = JiltvEmoteLookup::of(this->channelEmotes(roomId)),
        .global = JiltvEmoteLookup::of(this->globalEmotes()),
    };
}

std::shared_ptr<const EmoteMap> Jiltv::usePersonalEmotes(const QString &login,
                                                         const QString &channel)
{
    if (login.isEmpty() || !getSettings()->enableJiltv ||
        !getSettings()->enableJiltvEmotes)
    {
        return nullptr;
    }
    const auto key = cacheKey(login, channel);
    const std::scoped_lock lock(this->mutex_);
    std::shared_ptr<const EmoteMap> emotes;
    bool fresh = false;
    const auto now = QDateTime::currentDateTimeUtc();
    if (const auto it = this->personal_.find(key); it != this->personal_.end())
    {
        emotes = it->second.emotes;
        fresh = it->second.fetched.secsTo(now) < PERSONAL_TTL_SECS;
    }
    // The same emotes everywhere: another channel's answer will do.
    if (!fresh)
    {
        if (const auto u = this->personalUniform_.find(keyLogin(key));
            u != this->personalUniform_.end() && u->second != key)
        {
            const auto other = this->personal_.find(u->second);
            if (other != this->personal_.end() && other->second.uniform &&
                other->second.fetched.secsTo(now) < PERSONAL_TTL_SECS)
            {
                emotes = other->second.emotes;
                fresh = true;
            }
        }
    }
    if (!fresh && !this->personalInFlight_.contains(key))
    {
        this->personalPending_.insert(key);
        if (!this->personalFlushScheduled_)
        {
            this->personalFlushScheduled_ = true;
            postToThread([this] {
                QTimer::singleShot(LOOKUP_DELAY_MS, [this] {
                    this->flushPersonalLookups();
                });
            });
        }
    }
    return emotes;
}

void Jiltv::flushPersonalLookups()
{
    QStringList batch;
    QString channel;
    bool fresh = false;
    {
        const std::scoped_lock lock(this->mutex_);
        this->personalFlushScheduled_ = false;
        std::tie(channel, fresh) =
            takeBatch(this->personalPending_, this->personalInFlight_,
                      this->personalFresh_, batch, LOOKUP_BATCH);
        if (!this->personalPending_.isEmpty())
        {
            this->personalFlushScheduled_ = true;
            QTimer::singleShot(LOOKUP_DELAY_MS, [this] {
                this->flushPersonalLookups();
            });
        }
    }
    if (batch.isEmpty())
    {
        return;
    }

    const auto done = [this, batch] {
        const std::scoped_lock lock(this->mutex_);
        for (const auto &key : batch)
        {
            this->personalInFlight_.remove(key);
        }
    };
    if (!this->combinedUnsupported_)
    {
        NetworkRequest(lookupUrl(this->apiUrl(),
                                 QStringLiteral("/v1/chat/twitch"), batch,
                                 channel, fresh))
            .timeout(20000)
            .onSuccess([this, batch, fresh, done](const NetworkResult &result) {
                done();
                this->storeCombined(batch, result.parseJson(), fresh);
            })
            .onError([this, batch, done](const NetworkResult &result) {
                done();
                if (result.status() == 404)
                {
                    this->combinedUnsupported_ = true;
                    {
                        const std::scoped_lock lock(this->mutex_);
                        for (const auto &key : batch)
                        {
                            this->personalPending_.insert(key);
                        }
                    }
                    QTimer::singleShot(0, [this] {
                        this->flushPersonalLookups();
                    });
                }
            })
            .execute();
        return;
    }
    NetworkRequest(lookupUrl(this->apiUrl(),
                             QStringLiteral("/v1/personal-emotes/twitch"),
                             batch, channel, fresh))
        .timeout(20000)
        .onSuccess([this, batch, done](const NetworkResult &result) {
            this->storePersonalEmotes(batch, result.parseJson());
            done();
        })
        .onError([done](const NetworkResult &) {
            done();  // asked again with the next message
        })
        .execute();
}

void Jiltv::refreshPersonal(const QString &login)
{
    const QString prefix = login.toLower() + QChar(u'#');
    {
        const std::scoped_lock lock(this->mutex_);
        bool any = false;
        for (const auto &[key, p] : this->personal_)
        {
            if (key.startsWith(prefix) &&
                !this->personalInFlight_.contains(key))
            {
                this->personalPending_.insert(key);
                this->personalFresh_.insert(key);
                any = true;
            }
        }
        if (!any || this->personalFlushScheduled_)
        {
            return;
        }
        this->personalFlushScheduled_ = true;
    }
    QTimer::singleShot(0, [this] {
        this->flushPersonalLookups();
    });
}

std::shared_ptr<const EmoteMap> Jiltv::personalEmotes(
    const QString &login, const QString &channel) const
{
    if (!getSettings()->enableJiltv || !getSettings()->enableJiltvEmotes)
    {
        return nullptr;
    }
    const std::scoped_lock lock(this->mutex_);
    const auto key = cacheKey(login, channel);
    if (const auto it = this->personal_.find(key); it != this->personal_.end())
    {
        return it->second.emotes;
    }
    const auto u = this->personalUniform_.find(keyLogin(key));
    if (u == this->personalUniform_.end())
    {
        return nullptr;
    }
    const auto other = this->personal_.find(u->second);
    return other != this->personal_.end() && other->second.uniform
               ? other->second.emotes
               : nullptr;
}

QString Jiltv::channelSetName(const QString &roomId) const
{
    const std::scoped_lock lock(this->mutex_);
    const auto it = this->channelSetNames_.find(roomId);
    return it == this->channelSetNames_.end() ? QString{} : it->second;
}

std::shared_ptr<const EmoteMap> Jiltv::globalEmotes() const
{
    if (!getSettings()->enableJiltv || !getSettings()->enableJiltvEmotes)
    {
        return nullptr;
    }
    const std::scoped_lock lock(this->mutex_);
    return this->global_;
}

std::optional<EmotePtr> Jiltv::channelEmote(const QString &roomId,
                                            EmoteNameView name) const
{
    const auto map = this->channelEmotes(roomId);
    if (!map)
    {
        return std::nullopt;
    }
    const auto it = map->find(name);
    return it == map->end() ? std::nullopt : std::optional(it->second);
}

std::optional<EmotePtr> Jiltv::globalEmote(EmoteNameView name) const
{
    const auto map = this->globalEmotes();
    if (!map)
    {
        return std::nullopt;
    }
    const auto it = map->find(name);
    return it == map->end() ? std::nullopt : std::optional(it->second);
}

// --- live updates ---

void Jiltv::follow(const QString &roomId)
{
    if (this->network_ == nullptr)
    {
        return;
    }
    const QUrl url(this->apiUrl() +
                   QStringLiteral("/v1/events/channels/twitch/") + roomId);
    auto &stream = this->channelStreams_[roomId];
    if (stream && stream->url() == url)
    {
        return;
    }
    stream = std::make_unique<JiltvStream>(
        url, [this, roomId](const QString &type, const QJsonObject &data) {
            this->onChannelEvent(roomId, type, data);
        });
}

void Jiltv::unfollow(const QString &roomId)
{
    // The chat was closed: its stream and emotes go. Opened again, the
    // channel loads its emotes fresh and follows anew (loadChannelEmotes).
    this->channelStreams_.erase(roomId);
    const std::scoped_lock lock(this->mutex_);
    this->channels_.erase(roomId);
    this->channelSetNames_.erase(roomId);
    this->channelIds_.erase(roomId);
}

void Jiltv::followCosmetics()
{
    if (this->network_ == nullptr)
    {
        return;
    }
    const QUrl url(this->apiUrl() + QStringLiteral("/v1/events/cosmetics"));
    if (this->cosmeticsStream_ && this->cosmeticsStream_->url() == url)
    {
        return;
    }
    this->cosmeticsStream_ = std::make_unique<JiltvStream>(
        url, [this](const QString &type, const QJsonObject &data) {
            const auto login = data.value("login").toString().toLower();
            if (login.isEmpty())
            {
                return;
            }
            if (type == u"user.cosmetics")
            {
                // "ch": they wear outfits in some channels (not named, so
                // nobody can list them). The fields are the global look;
                // every channel they are shown in here is asked again.
                if (data.value("ch").toBool())
                {
                    this->refreshWorn(login);
                    return;
                }
                this->setWorn(
                    login, data.value("p").toString(),
                    data.value("b").toString(), data.value("d").toString(),
                    data.value("bn").toString(), data.value("av").toString(),
                    data.value("f").toString());
            }
            else if (type == u"user.personal_emotes")
            {
                // Someone changed their personal emotes: the whole current
                // list, used from their next message on (and in our own
                // emote popup and completion when it's us). With presets
                // assigned to channels ("ch"), each channel is asked again.
                if (data.value("ch").toBool())
                {
                    this->refreshPersonal(login);
                    return;
                }
                QStringList keys{cacheKey(login, {})};
                {
                    const std::scoped_lock lock(this->mutex_);
                    for (const auto &[key, p] : this->personal_)
                    {
                        if (keyLogin(key) == login && key != keys.front())
                        {
                            keys.append(key);
                        }
                    }
                }
                this->storePersonalEmotes(
                    keys,
                    QJsonObject{
                        {"users", QJsonObject{{login, data.value("emotes")}}},
                        {"cdn", data.value("cdn")},
                    });
            }
        });
}

void Jiltv::setWorn(const QString &login, const QString &paint,
                    const QString &badge, const std::optional<QString> &frame,
                    const std::optional<QString> &banner,
                    const std::optional<QString> &avatar,
                    const std::optional<QString> &font)
{
    if (login.isEmpty())
    {
        return;
    }
    // The global look: without outfits it is the same in every channel.
    const auto lower = login.toLower();
    bool changed = false;
    bool badgeChanged = false;
    {
        const std::scoped_lock lock(this->mutex_);
        QStringList keys{cacheKey(lower, {})};
        for (const auto &[key, w] : this->worn_)
        {
            if (keyLogin(key) == lower && key != keys.front())
            {
                keys.append(key);
            }
        }
        for (const auto &key : keys)
        {
            changed |= this->storeWorn(key, paint, badge, frame, banner, avatar,
                                       font, badgeChanged);
        }
    }
    if (changed)
    {
        getApp()->getWindows()->invalidateChannelViewBuffers();
    }
}

namespace {

/// Reloads the channel's set, then says in chat what changed. Added and
/// renamed emotes need the new set to show their image: if it still lacks
/// one (a cache answered with the old set), it is loaded again shortly, so
/// the message never ends up as plain text that only F5 would fix.
void announceLiveChanges(const QString &roomId, const QString &actor,
                         std::vector<LiveChange> changes, bool switched,
                         int attempt)
{
    using Change = LiveChange;
    Jiltv::instance().loadChannelEmotes(roomId, [roomId, actor, changes,
                                                 switched, attempt](int) {
        const auto now = Jiltv::instance().channelEmotes(roomId);
        const bool missing =
            std::ranges::any_of(changes, [&now](const auto &c) {
                return c.kind != Change::Kind::Removed &&
                       (!now || !now->contains(EmoteName{c.name}));
            });
        if (missing && attempt < 2)
        {
            QTimer::singleShot(
                std::chrono::seconds(2), QCoreApplication::instance(),
                [roomId, actor, changes, switched, attempt]() mutable {
                    announceLiveChanges(roomId, actor, std::move(changes),
                                        switched, attempt + 1);
                });
            return;
        }
        auto channel = getApp()->getTwitch()->getChannelOrEmptyByID(roomId);
        auto *twitch = dynamic_cast<TwitchChannel *>(channel.get());
        if (twitch == nullptr)
        {
            return;
        }
        const auto emoteNamed = [&now](const QString &name) -> EmotePtr {
            if (!now)
            {
                return nullptr;
            }
            const auto it = now->find(EmoteName{name});
            return it == now->end() ? nullptr : it->second;
        };
        const auto liveEmote = [](const EmotePtr &emote, const QString &name) {
            if (emote)
            {
                return LiveUpdateEmote{emote};
            }
            LiveUpdateEmote e;
            e.name = name;
            return e;
        };

        for (const auto &change : changes)
        {
            switch (change.kind)
            {
                case Change::Kind::Added:
                    twitch->addJiltvEmoteUpdate(
                        true, actor,
                        liveEmote(emoteNamed(change.name), change.name));
                    break;
                case Change::Kind::Removed:
                    twitch->addJiltvEmoteUpdate(
                        false, actor, liveEmote(change.old, change.name));
                    break;
                case Change::Kind::Renamed: {
                    auto emote = emoteNamed(change.name);
                    twitch->addMessage(
                        MessageBuilder(liveUpdatesUpdateEmoteMessage,
                                       QStringLiteral("JilTV"), actor,
                                       change.name, change.oldName,
                                       emote ? emote : change.old)
                            .release(),
                        MessageContext::Original);
                }
                break;
            }
        }
        if (switched)
        {
            // The new set's name comes with the bootstrap just reloaded
            const auto setName = Jiltv::instance().channelSetName(roomId);
            if (!actor.isEmpty() && !setName.isEmpty())
            {
                twitch->addMessage(
                    MessageBuilder(liveUpdatesUpdateEmoteSetMessage,
                                   QStringLiteral("JilTV"), actor, setName)
                        .release(),
                    MessageContext::Original);
            }
            else if (!setName.isEmpty())
            {
                twitch->addSystemMessage(
                    u"The active JilTV Emote Set was switched to \"%1\"."_s.arg(
                        setName));
            }
            else
            {
                twitch->addSystemMessage(
                    actor.isEmpty()
                        ? QStringLiteral("The JilTV Emote Set was turned off.")
                        : actor + QStringLiteral(
                                      " turned off the JilTV Emote Set."));
            }
        }
    });
}

}  // namespace

void Jiltv::onChannelEvent(const QString &roomId, const QString &type,
                           const QJsonObject &data)
{
    if (type == u"presence.joined")
    {
        // A JilTV user arrived: know their cosmetics and personal emotes
        // before they write.
        // What they bring is what they wear in this channel (an outfit,
        // a preset assigned to it).
        const auto login = data.value("login").toString().toLower();
        const auto channel =
            getApp()->getTwitch()->getChannelOrEmptyByID(roomId)->getName();
        if (login.isEmpty() || channel.isEmpty())
        {
            return;
        }
        const auto key = cacheKey(login, channel);
        const auto cosmetics = data.value("cosmetics").toObject();
        bool changed = false;
        bool badgeChanged = false;
        {
            const std::scoped_lock lock(this->mutex_);
            changed =
                this->storeWorn(key, cosmetics.value("p").toString(),
                                cosmetics.value("b").toString(),
                                cosmetics.value("d").toString(),
                                cosmetics.value("bn").toString(),
                                cosmetics.value("av").toString(),
                                cosmetics.value("f").toString(), badgeChanged);
        }
        if (changed)
        {
            getApp()->getWindows()->invalidateChannelViewBuffers();
        }
        if (data.contains("personal_emotes"))
        {
            this->storePersonalEmotes(
                {key},
                QJsonObject{
                    {"users",
                     QJsonObject{{login, data.value("personal_emotes")}}},
                    {"cdn", data.value("cdn")},
                });
        }
        return;
    }
    if (!type.startsWith(u"set.") && type != u"channel.set_switched" &&
        type != u"emote.updated" && type != u"resync")
    {
        return;
    }

    // Say in chat what changed, with the same messages as 7TV and
    // BetterTTV. Names and images of removed and renamed emotes are taken
    // before the set is reloaded, while they are still in it.
    const auto current = this->channelEmotes(roomId);
    const auto emoteOf = [&current](const QString &id) -> EmotePtr {
        if (current)
        {
            for (const auto &[n, e] : *current)
            {
                if (e->id.string == id)
                {
                    return e;
                }
            }
        }
        return nullptr;
    };
    const auto nameOf = [&emoteOf](const QString &id) {
        const auto emote = emoteOf(id);
        return emote ? emote->name.string : id;
    };
    const auto actor = data.value("actor").toObject().value("name").toString();

    using Change = LiveChange;
    std::vector<Change> changes;
    const auto removed = [&](const QString &id) {
        changes.push_back({
            .kind = Change::Kind::Removed,
            .name = nameOf(id),
            .oldName = {},
            .old = emoteOf(id),
        });
    };
    const auto renamed = [&](const QString &id, const QString &name) {
        changes.push_back({
            .kind = Change::Kind::Renamed,
            .name = name,
            .oldName = nameOf(id),
            .old = emoteOf(id),
        });
    };
    const auto added = [&](const QString &name) {
        changes.push_back({
            .kind = Change::Kind::Added,
            .name = name,
            .oldName = {},
            .old = nullptr,
        });
    };

    bool switched = false;
    if (type == u"set.batch")
    {
        // Several changes at once (the website's set editor sends these):
        // removals first, then renames, then additions
        for (const auto &id : data.value("removed").toArray())
        {
            removed(id.toString());
        }
        for (const auto &r : data.value("renamed").toArray())
        {
            const auto o = r.toObject();
            renamed(o.value("emote_id").toString(), o.value("name").toString());
        }
        for (const auto &e : data.value("added").toArray())
        {
            added(e.toObject().value("name").toString());
        }
    }
    else if (type == u"set.emote_added")
    {
        added(data.value("emote").toObject().value("name").toString());
    }
    else if (type == u"set.emote_removed")
    {
        removed(data.value("emote_id").toString());
    }
    else if (type == u"set.emote_renamed")
    {
        renamed(data.value("emote_id").toString(),
                data.value("name").toString());
    }
    else if (type == u"channel.set_switched")
    {
        switched = true;
    }

    announceLiveChanges(roomId, actor, std::move(changes), switched, 0);
}

bool jiltvFirst()
{
    return getSettings()->enableJiltv && getSettings()->jiltvPriority;
}

}  // namespace chatterino
