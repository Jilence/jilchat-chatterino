// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/solrino/SolrinoBadges.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/ImageSet.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <chrono>

namespace chatterino {

namespace {

using namespace std::chrono_literals;

constexpr auto BADGES_URL =
    "https://solrino-badges.solrino-badge-server.workers.dev/v2/badges";
constexpr auto IMAGE_HOST = "solrino.solrino-badge-server.workers.dev";
constexpr qsizetype MAX_PAYLOAD_SIZE = 4 * 1024 * 1024;
/// Solrino's socket names each change, so this only catches missed ones
constexpr auto REFRESH_INTERVAL = 5min;
constexpr auto SOCKET_URL =
    "wss://solrino-badges.solrino-badge-server.workers.dev/v2/badges/socket";
constexpr int SOCKET_RETRY_FIRST = 15 * 1000;
constexpr int SOCKET_RETRY_MAX = 5 * 60 * 1000;
constexpr std::size_t MAX_SOCKET_MESSAGE = 64 * 1024;

/// Hands what the socket says to the badges on the GUI thread
class SocketListener : public WebSocketListener
{
public:
    SocketListener(QPointer<SolrinoBadges> badges, quint64 generation)
        : badges_(std::move(badges))
        , generation_(generation)
    {
    }

    void onOpen() override
    {
        this->post([](SolrinoBadges &badges, quint64 generation) {
            badges.socketOpened(generation);
        });
    }

    void onTextMessage(QByteArray data) override
    {
        this->post([data = std::move(data)](SolrinoBadges &badges,
                                            quint64 generation) {
            badges.socketMessage(generation, data);
        });
    }

    void onBinaryMessage(QByteArray /*data*/) override
    {
    }

    void onClose(std::unique_ptr<WebSocketListener> /*self*/) override
    {
        this->post([](SolrinoBadges &badges, quint64 generation) {
            badges.socketClosed(generation);
        });
    }

private:
    void post(auto action)
    {
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [badges = this->badges_, generation = this->generation_,
             action = std::move(action)] {
                if (badges)
                {
                    action(*badges, generation);
                }
            },
            Qt::QueuedConnection);
    }

    QPointer<SolrinoBadges> badges_;
    quint64 generation_;
};

bool validImageUrl(const QString &value)
{
    const QUrl url(value, QUrl::StrictMode);
    return value.size() <= 2048 && url.isValid() &&
           url.scheme() == QStringLiteral("https") &&
           url.host() == QLatin1String(IMAGE_HOST) &&
           url.userInfo().isEmpty() && url.port(-1) == -1 &&
           !url.hasFragment() &&
           url.path().startsWith(QStringLiteral("/assets/badges/"));
}

bool validUserId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 20 && id.front() != QLatin1Char('0') &&
           std::ranges::all_of(id, [](QChar c) {
               return c >= QLatin1Char('0') && c <= QLatin1Char('9');
           });
}

EmotePtr makeBadge(const QJsonObject &object)
{
    const auto id = object.value("id").toString();
    const auto tooltip = object.value("tooltip").toString();
    const auto images = object.value("images").toObject();
    const auto image1x = images.value("1x").toString();
    const auto image2x = images.value("2x").toString();
    const auto image3x = images.value("3x").toString();
    if (id.isEmpty() || id.size() > 64 || tooltip.isEmpty() ||
        tooltip.size() > 256 || !validImageUrl(image1x) ||
        !validImageUrl(image2x) || !validImageUrl(image3x))
    {
        return nullptr;
    }

    // The images are 18, 36 and 72 pixels square
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{QStringLiteral("solrino:") + id},
        .images =
            ImageSet{
                Image::fromUrl(Url{image1x}, 1.0, QSize(18, 18)),
                Image::fromUrl(Url{image2x}, 0.5, QSize(36, 36)),
                Image::fromUrl(Url{image3x}, 0.25, QSize(72, 72)),
            },
        .tooltip = Tooltip{tooltip.toHtmlEscaped()},
        .homePage = Url{},
        .id = EmoteId{image1x},
    });
}

}  // namespace

void SolrinoBadges::initialize()
{
    this->refreshTimer_.setInterval(REFRESH_INTERVAL);
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, this, [this] {
        if (getSettings()->showBadgesSolrino)
        {
            this->load();
        }
    });
    this->refreshTimer_.start();

    this->reconnectTimer_.setSingleShot(true);
    QObject::connect(&this->reconnectTimer_, &QTimer::timeout, this, [this] {
        this->connectSocket();
    });
    // A change is fetched a moment later, so not every client asks at once
    this->changeTimer_.setSingleShot(true);
    QObject::connect(&this->changeTimer_, &QTimer::timeout, this, [this] {
        this->fetch(true, {});
    });

    // Nothing is requested from Solrino while its badges are turned off
    getSettings()->showBadgesSolrino.connect(
        [this](bool enabled, const auto &) {
            if (enabled)
            {
                QTimer::singleShot(3500, this, [this] {
                    this->load();
                    this->connectSocket();
                });
            }
            else
            {
                this->disconnectSocket();
            }
        },
        this->signalHolder_);
}

SolrinoBadges::~SolrinoBadges()
{
    this->socket_.close();
}

std::optional<EmotePtr> SolrinoBadges::getBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    const auto found = this->users_.find(userID);
    if (found == this->users_.end())
    {
        return std::nullopt;
    }
    return found->second;
}

bool SolrinoBadges::applyPayload(const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() > MAX_PAYLOAD_SIZE)
    {
        return false;
    }
    const auto document = QJsonDocument::fromJson(payload);
    const auto root = document.object();
    if (!document.isObject() || root.value("schemaVersion").toInt() != 2 ||
        !root.value("badges").isArray() || !root.value("users").isObject())
    {
        return false;
    }

    std::unordered_map<QString, EmotePtr> catalog;
    const auto badges = root.value("badges").toArray();
    for (const auto &value : badges)
    {
        const auto object = value.toObject();
        if (auto badge = makeBadge(object))
        {
            catalog.emplace(object.value("id").toString(), std::move(badge));
        }
        if (catalog.size() > 256)
        {
            return false;
        }
    }

    const auto entries = root.value("users").toObject();
    if (entries.size() > 200000)
    {
        return false;
    }
    std::unordered_map<QString, EmotePtr> users;
    for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
    {
        if (!validUserId(it.key()))
        {
            continue;
        }
        const auto user = it.value().toObject();
        // Someone who picked a badge in Solrino gets that one, and someone who
        // picked none gets none. Otherwise it's their first badge, like in
        // Solrino.
        QString chosen;
        if (user.contains("activeBadge"))
        {
            chosen = user.value("activeBadge").toString();
        }
        else
        {
            const auto owned = user.value("badges").toArray();
            if (!owned.isEmpty())
            {
                chosen = owned.first().toString();
            }
        }
        const auto badge = catalog.find(chosen);
        if (badge != catalog.end())
        {
            users.emplace(it.key(), badge->second);
        }
    }

    std::unique_lock lock(this->mutex_);
    this->users_ = std::move(users);
    this->generation_ = root.value("generation").toString();
    return true;
}

void SolrinoBadges::load(const std::function<void(bool)> &onDone)
{
    this->fetch(false, onDone);
}

void SolrinoBadges::fetch(bool bypassCache,
                          const std::function<void(bool)> &onDone)
{
    QUrl url(QString::fromLatin1(BADGES_URL));
    if (bypassCache)
    {
        // A change the socket named may not be in a cached copy yet
        QUrlQuery query;
        query.addQueryItem(
            QStringLiteral("refresh"),
            QString::number(QDateTime::currentMSecsSinceEpoch()));
        url.setQuery(query);
    }
    NetworkRequest(url)
        .header("Accept", "application/json")
        .timeout(8000)
        .caller(this)
        .onSuccess([this, onDone](const NetworkResult &result) {
            const auto &payload = result.getData();
            if (payload != this->lastPayload_)
            {
                if (!this->applyPayload(payload))
                {
                    qCWarning(chatterinoApp)
                        << "[Solrino] Ignoring an invalid badge list.";
                    if (onDone)
                    {
                        onDone(false);
                    }
                    return;
                }
                this->lastPayload_ = payload;
                WindowManager::notifyBadgesUpdated();
            }
            if (onDone)
            {
                onDone(true);
            }
        })
        .onError([onDone](const NetworkResult &result) {
            qCWarning(chatterinoApp)
                << "[Solrino] Badge request failed:" << result.formatError();
            if (onDone)
            {
                onDone(false);
            }
        })
        .execute();
}

void SolrinoBadges::connectSocket()
{
    if (!getSettings()->showBadgesSolrino || this->socket_.isValid())
    {
        return;
    }
    if (!this->sockets_)
    {
        this->sockets_ =
            std::make_unique<WebSocketPool>(QStringLiteral("solrino"));
    }
    WebSocketOptions options;
    options.url = QUrl(QString::fromLatin1(SOCKET_URL));
    options.maxMessageBytes = MAX_SOCKET_MESSAGE;
    this->socket_ = this->sockets_->createSocket(
        std::move(options),
        std::make_unique<SocketListener>(this, ++this->socketGeneration_));
}

void SolrinoBadges::disconnectSocket()
{
    this->reconnectTimer_.stop();
    this->changeTimer_.stop();
    // A listener of a closed socket is ignored from here on
    ++this->socketGeneration_;
    this->socket_.close();
    this->socket_ = {};
    this->socketWasOpen_ = false;
}

void SolrinoBadges::socketOpened(quint64 generation)
{
    if (generation != this->socketGeneration_)
    {
        return;
    }
    this->reconnectDelay_ = 0;
    // Changes while it was down were not named, so catch up
    if (this->socketWasOpen_)
    {
        this->fetch(true, {});
    }
    this->socketWasOpen_ = true;
}

void SolrinoBadges::socketMessage(quint64 generation, const QByteArray &data)
{
    if (generation != this->socketGeneration_)
    {
        return;
    }
    const auto root = QJsonDocument::fromJson(data).object();
    if (root.value("type").toString() != QStringLiteral("badge_v2_changed"))
    {
        return;
    }
    const auto changed = root.value("generation").toString();
    if (changed.isEmpty() || changed.size() > 256 ||
        changed == this->generation_)
    {
        return;
    }
    if (!this->changeTimer_.isActive())
    {
        this->changeTimer_.start(
            int(QRandomGenerator::global()->bounded(100, 1201)));
    }
}

void SolrinoBadges::socketClosed(quint64 generation)
{
    if (generation != this->socketGeneration_)
    {
        return;
    }
    this->socket_ = {};
    if (!getSettings()->showBadgesSolrino)
    {
        return;
    }
    this->reconnectDelay_ =
        this->reconnectDelay_ == 0
            ? SOCKET_RETRY_FIRST
            : std::min(this->reconnectDelay_ * 2, SOCKET_RETRY_MAX);
    this->reconnectTimer_.start(this->reconnectDelay_);
}

}  // namespace chatterino
