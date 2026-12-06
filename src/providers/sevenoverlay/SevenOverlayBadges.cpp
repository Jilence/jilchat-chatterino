// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/sevenoverlay/SevenOverlayBadges.hpp"

#include "common/Literals.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <mutex>

namespace chatterino {

using namespace chatterino::literals;

namespace {

constexpr auto API_ROOT = "https://7overlay.com/api/public";
constexpr qsizetype MAX_PAYLOAD_SIZE = 16 * 1024 * 1024;
// The list is cheap to ask for again: unchanged, it is only a 304
constexpr int REFRESH_INTERVAL = 5 * 60 * 1000;
constexpr int FIRST_RETRY = 15 * 1000;

bool validUserId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 20 &&
           std::ranges::all_of(id, [](QChar c) {
               return c >= QLatin1Char('0') && c <= QLatin1Char('9');
           });
}

bool validBadgeId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 64 &&
           std::ranges::all_of(id, [](QChar c) {
               return c.isLetterOrNumber() || c == QLatin1Char('-') ||
                      c == QLatin1Char('_');
           });
}

/// The badge image at the given pixel size, with the version digest so a
/// changed artwork is not served from an old cache
QString imageUrl(const QString &id, const QString &format, int size,
                 const QString &version)
{
    QUrl url(QString::fromLatin1(API_ROOT) + QStringLiteral("/badges/") + id +
             QStringLiteral("/image.") + format);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("size"), QString::number(size));
    if (!version.isEmpty())
    {
        query.addQueryItem(QStringLiteral("v"), version);
    }
    url.setQuery(query);
    return url.toString();
}

std::shared_ptr<const Emote> makeBadge(const QJsonObject &object)
{
    const auto id = object.value("id").toString();
    const auto name = object.value("name").toString();
    const auto version = object.value("image_version").toString();
    const auto images = object.value("images").toObject();

    if (!validBadgeId(id) || name.size() > 256 || version.size() > 128)
    {
        return nullptr;
    }

    QString format;
    if (images.contains("webp"))
    {
        format = QStringLiteral("webp");
    }
    else if (images.contains("png"))
    {
        format = QStringLiteral("png");
    }
    else
    {
        return nullptr;
    }

    const auto tooltip =
        u"7Overlay "_s + (name.isEmpty() ? id : name).toHtmlEscaped();

    // Drawn at 18 px like the other badges; the hover preview takes the
    // largest tier at 72 px, so it stays as big as theirs
    constexpr QSize baseSize(18, 18);
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{QStringLiteral("7overlay:") + id},
        .images =
            ImageSet{
                Image::fromUrl(Url{imageUrl(id, format, 32, version)}, 1.0,
                               baseSize),
                Image::fromUrl(Url{imageUrl(id, format, 64, version)}, 0.5,
                               baseSize * 2),
                Image::fromUrl(Url{imageUrl(id, format, 128, version)}, 0.25,
                               baseSize * 4),
            },
        .tooltip = Tooltip{tooltip},
        .homePage = Url{},
        .id = EmoteId{id},
    });
}

}  // namespace

void SevenOverlayBadges::initialize()
{
    this->refreshTimer_.setInterval(REFRESH_INTERVAL);
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, this, [this] {
        this->requestBadges();
    });
    this->refreshTimer_.start();

    // Nothing is requested from 7Overlay while its badges are turned off.
    // The callback runs immediately, so an already-on setting fetches once
    // startup has settled.
    getSettings()->showBadgesSevenOverlay.connect(
        [this](bool enabled, auto) {
            if (enabled)
            {
                QTimer::singleShot(3500, this, [this] {
                    this->requestBadges();
                });
            }
        },
        this->signalHolder_);
}

std::vector<std::shared_ptr<const Emote>> SevenOverlayBadges::getBadges(
    const UserId &userID) const
{
    std::shared_lock lock(this->mutex_);
    const auto found = this->users_.find(userID.string);
    if (found == this->users_.end())
    {
        return {};
    }
    return {found->second};
}

void SevenOverlayBadges::setActiveBadge(const QString &userID,
                                        const QJsonObject &badge)
{
    if (!validUserId(userID))
    {
        return;
    }

    auto made = badge.isEmpty() ? nullptr : makeBadge(badge);
    {
        std::unique_lock lock(this->mutex_);
        // Fall back to the listed badge of that id
        if (!made && !badge.isEmpty())
        {
            const auto found = this->badges_.find(badge.value("id").toString());
            if (found != this->badges_.end())
            {
                made = found->second;
            }
        }
        if (made)
        {
            this->users_[userID] = std::move(made);
        }
        else
        {
            this->users_.erase(userID);
        }
    }
    this->badgesUpdated.invoke();
    WindowManager::notifyBadgesUpdated(userID);
}

bool SevenOverlayBadges::applyPayload(const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() > MAX_PAYLOAD_SIZE)
    {
        return false;
    }
    const auto document = QJsonDocument::fromJson(payload);
    if (!document.isObject())
    {
        return false;
    }
    const auto root = document.object();
    if (!root.value("badges").isArray() || !root.value("users").isObject())
    {
        return false;
    }

    boost::unordered_flat_map<QString, std::shared_ptr<const Emote>> badges;
    for (const auto &value : root.value("badges").toArray())
    {
        const auto object = value.toObject();
        if (!object.value("enabled").toBool(true))
        {
            continue;
        }
        if (auto badge = makeBadge(object))
        {
            badges.emplace(badge->id.string, std::move(badge));
        }
    }

    // Only users who show a badge are listed, as Twitch ID -> badge id
    boost::unordered_flat_map<QString, std::shared_ptr<const Emote>> users;
    const auto userObject = root.value("users").toObject();
    if (userObject.size() > 1000000)
    {
        return false;
    }
    for (auto it = userObject.begin(); it != userObject.end(); ++it)
    {
        if (!validUserId(it.key()))
        {
            continue;
        }
        const auto found = badges.find(it.value().toString());
        if (found != badges.end())
        {
            users.emplace(it.key(), found->second);
        }
    }

    // Users whose badge came, went or changed, so messages already shown
    // are built again with it
    std::vector<QString> changed;
    {
        std::unique_lock lock(this->mutex_);
        const auto badgeOf = [](const auto &map, const QString &id) {
            const auto found = map.find(id);
            return found == map.end() ? QString{} : found->second->id.string;
        };
        for (const auto &[id, badge] : users)
        {
            if (badgeOf(this->users_, id) != badge->id.string)
            {
                changed.push_back(id);
            }
        }
        for (const auto &[id, badge] : this->users_)
        {
            if (!users.contains(id))
            {
                changed.push_back(id);
            }
        }
        this->badges_ = std::move(badges);
        this->users_ = std::move(users);
    }
    for (const auto &id : changed)
    {
        WindowManager::notifyBadgesUpdated(id);
    }
    return true;
}

void SevenOverlayBadges::reload(std::function<void(bool)> onDone)
{
    if (onDone)
    {
        this->pendingCallbacks_.push_back(std::move(onDone));
    }
    this->requestBadges();
}

void SevenOverlayBadges::finishCallbacks(bool success)
{
    auto callbacks = std::move(this->pendingCallbacks_);
    this->pendingCallbacks_.clear();
    for (const auto &callback : callbacks)
    {
        callback(success);
    }
}

void SevenOverlayBadges::requestBadges()
{
    if (this->requestInFlight_)
    {
        return;
    }
    if (!getSettings()->showBadgesSevenOverlay)
    {
        this->finishCallbacks(false);
        return;
    }
    this->requestInFlight_ = true;

    NetworkRequest request(QString::fromLatin1(API_ROOT) +
                           QStringLiteral("/badges/all"));
    request =
        std::move(request).header("Accept", "application/json").timeout(15000);
    if (!this->etag_.isEmpty())
    {
        request = std::move(request).header("If-None-Match", this->etag_);
    }

    std::move(request)
        .caller(this)
        .onSuccess([this](const NetworkResult &result) {
            // Nothing changed since the last list
            if (result.status() == 304)
            {
                this->finishCallbacks(true);
                return;
            }
            if (!this->applyPayload(result.getData()))
            {
                qCWarning(chatterinoApp)
                    << "[7Overlay] Ignoring an invalid badge list.";
                this->finishCallbacks(false);
                return;
            }
            this->etag_ = result.etag();
            this->retryDelay_ = FIRST_RETRY;
            this->badgesUpdated.invoke();
            this->finishCallbacks(true);
        })
        .onError([this](const NetworkResult &result) {
            if (result.status() == 304)
            {
                this->finishCallbacks(true);
                return;
            }
            this->finishCallbacks(false);
            qCWarning(chatterinoApp) << "[7Overlay] Badge list request failed:"
                                     << result.formatError();
            // 7Overlay asks to retry a temporary outage with backoff; any
            // other error waits for the next refresh
            if (result.status() == 503)
            {
                QTimer::singleShot(this->retryDelay_, this, [this] {
                    this->requestBadges();
                });
                this->retryDelay_ =
                    std::min(this->retryDelay_ * 2, REFRESH_INTERVAL);
            }
        })
        .finally([this] {
            this->requestInFlight_ = false;
        })
        .execute();
}

}  // namespace chatterino
