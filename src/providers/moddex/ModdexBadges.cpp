// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/moddex/ModdexBadges.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/ImageSet.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRandomGenerator>
#include <QStringView>
#include <QUrl>

#include <algorithm>
#include <cstddef>
#include <mutex>
#include <utility>

namespace chatterino {

namespace {

constexpr auto BADGES_URL = "https://api.moddex.tv/v1/chat-badges";
constexpr QStringView IMAGE_HOST = u"moddex.tv";
constexpr auto SOCKET_URL = "wss://ws.moddex.tv/";
constexpr auto SOCKET_TOPIC = "chat_badges";
constexpr qsizetype MAX_PAYLOAD_SIZE = qsizetype{8} * 1024 * 1024;
constexpr std::size_t MAX_SOCKET_MESSAGE = std::size_t{64} * 1024;
constexpr int START_DELAY = 3500;
constexpr int SOCKET_RETRY_FIRST = 5 * 1000;
constexpr int SOCKET_RETRY_MAX = 5 * 60 * 1000;
/// Spread over this long, so a restart of the server isn't answered by
/// everyone at once
constexpr int SOCKET_RETRY_SPREAD = 3000;

/// Hands what the socket says to the badges on the GUI thread
class SocketListener : public WebSocketListener
{
    Q_DISABLE_COPY_MOVE(SocketListener)

public:
    SocketListener(QPointer<ModdexBadges> badges, quint64 generation)
        : badges_(std::move(badges))
        , generation_(generation)
    {
    }
    ~SocketListener() override = default;

    void onOpen() override
    {
        // The server speaks first
    }

    void onTextMessage(QByteArray data) override
    {
        this->post(
            [data = std::move(data)](ModdexBadges &badges, quint64 generation) {
                badges.socketMessage(generation, data);
            });
    }

    void onBinaryMessage(QByteArray /*data*/) override
    {
    }

    void onClose(std::unique_ptr<WebSocketListener> /*self*/) override
    {
        this->post([](ModdexBadges &badges, quint64 generation) {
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

    QPointer<ModdexBadges> badges_;
    quint64 generation_;
};

bool validImageUrl(const QString &value)
{
    const QUrl url(value, QUrl::StrictMode);
    return value.size() <= 2048 && url.isValid() &&
           url.scheme() == QStringLiteral("https") &&
           url.host() == IMAGE_HOST && url.userInfo().isEmpty();
}

bool validUserId(const QString &id)
{
    return !id.isEmpty() && id.size() <= 20 &&
           std::ranges::all_of(id, [](QChar c) {
               return c >= u'0' && c <= u'9';
           });
}

EmotePtr makeBadge(const QString &slug, const QJsonObject &object)
{
    const auto name = object.value("name").toString();
    const auto images = object.value("images").toObject();
    const auto image1x = images.value("1").toString();
    const auto image2x = images.value("2").toString();
    const auto image4x = images.value("4").toString();
    if (slug.isEmpty() || slug.size() > 128 || name.isEmpty() ||
        name.size() > 256 || !validImageUrl(image1x) ||
        !validImageUrl(image2x) || !validImageUrl(image4x))
    {
        return nullptr;
    }

    // The images are 18, 36 and 72 pixels square
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{QStringLiteral("moddex:") + slug},
        .images =
            ImageSet{
                Image::fromUrl(Url{image1x}, 1.0, QSize(18, 18)),
                Image::fromUrl(Url{image2x}, 0.5, QSize(36, 36)),
                Image::fromUrl(Url{image4x}, 0.25, QSize(72, 72)),
            },
        .tooltip = Tooltip{name.toHtmlEscaped()},
        .homePage = Url{},
        .id = EmoteId{image1x},
    });
}

}  // namespace

void ModdexBadges::initialize()
{
    this->reconnectTimer_.setSingleShot(true);
    QObject::connect(&this->reconnectTimer_, &QTimer::timeout, this, [this] {
        this->connectSocket();
    });

    // Nothing is requested from moddex while its badges are turned off
    getSettings()->showBadgesModdex.connect(
        [this](bool enabled, const auto &) {
            if (enabled)
            {
                QTimer::singleShot(START_DELAY, this, [this] {
                    if (getSettings()->showBadgesModdex)
                    {
                        this->load();
                        this->connectSocket();
                    }
                });
            }
            else
            {
                this->disconnectSocket();
            }
        },
        this->signalHolder_);
}

ModdexBadges::~ModdexBadges()
{
    this->socket_.close();
}

std::optional<EmotePtr> ModdexBadges::getBadge(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    const auto user = this->users_.constFind(userID);
    if (user == this->users_.cend())
    {
        return std::nullopt;
    }
    const auto badge = this->badges_.constFind(*user);
    if (badge == this->badges_.cend())
    {
        return std::nullopt;
    }
    return *badge;
}

bool ModdexBadges::applyPayload(const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() > MAX_PAYLOAD_SIZE)
    {
        return false;
    }
    const auto document = QJsonDocument::fromJson(payload);
    if (!document.isArray())
    {
        return false;
    }

    QHash<QString, EmotePtr> badges;
    QHash<QString, QString> users;
    const auto entries = document.array();
    for (const auto &value : entries)
    {
        const auto object = value.toObject();
        const auto slug = object.value("slug").toString();
        auto badge = makeBadge(slug, object);
        if (!badge)
        {
            continue;
        }
        badges.insert(slug, std::move(badge));

        const auto wearers = object.value("users").toArray();
        for (const auto &wearer : wearers)
        {
            const auto id = wearer.toString();
            if (validUserId(id))
            {
                users.insert(id, slug);
            }
        }
    }
    if (badges.isEmpty() && !entries.isEmpty())
    {
        return false;
    }

    std::unique_lock lock(this->mutex_);
    this->badges_ = std::move(badges);
    this->users_ = std::move(users);
    return true;
}

void ModdexBadges::load(const std::function<void(bool)> &onDone)
{
    ++this->loading_;
    NetworkRequest(QUrl(QString::fromLatin1(BADGES_URL)))
        .header("Accept", "application/json")
        .timeout(8000)
        .caller(this)
        .onSuccess([this, onDone](const NetworkResult &result) {
            const bool ok = this->applyPayload(result.getData());
            if (ok)
            {
                for (auto it = this->changesWhileLoading_.cbegin();
                     it != this->changesWhileLoading_.cend(); ++it)
                {
                    this->applyChange(it.key(), it.value());
                }
                WindowManager::notifyBadgesUpdated();
            }
            else
            {
                qCWarning(chatterinoApp)
                    << "[moddex] Ignoring an invalid badge list.";
            }
            if (onDone)
            {
                onDone(ok);
            }
        })
        .onError([onDone](const NetworkResult &result) {
            qCWarning(chatterinoApp)
                << "[moddex] Badge request failed:" << result.formatError();
            if (onDone)
            {
                onDone(false);
            }
        })
        .finally([this] {
            if (--this->loading_ == 0)
            {
                this->changesWhileLoading_.clear();
            }
        })
        .execute();
}

void ModdexBadges::applyChange(const QString &userID, const QString &slug)
{
    std::unique_lock lock(this->mutex_);
    if (slug.isEmpty())
    {
        this->users_.remove(userID);
    }
    else
    {
        this->users_.insert(userID, slug);
    }
}

void ModdexBadges::connectSocket()
{
    if (!getSettings()->showBadgesModdex || this->socket_.isValid())
    {
        return;
    }
    if (!this->sockets_)
    {
        this->sockets_ =
            std::make_unique<WebSocketPool>(QStringLiteral("moddex"));
    }
    WebSocketOptions options;
    options.url = QUrl(QString::fromLatin1(SOCKET_URL));
    options.maxMessageBytes = MAX_SOCKET_MESSAGE;
    this->socket_ = this->sockets_->createSocket(
        std::move(options),
        std::make_unique<SocketListener>(this, ++this->socketGeneration_));
}

void ModdexBadges::disconnectSocket()
{
    this->reconnectTimer_.stop();
    // A listener of a closed socket is ignored from here on
    ++this->socketGeneration_;
    this->socket_.close();
    this->socket_ = {};
    this->reconnectDelay_ = 0;
}

void ModdexBadges::socketMessage(quint64 generation, const QByteArray &data)
{
    if (generation != this->socketGeneration_)
    {
        return;
    }
    const auto root = QJsonDocument::fromJson(data).object();
    const auto op = root.value("op").toString();
    const auto body = root.value("d").toObject();

    if (op == QStringLiteral("HELLO"))
    {
        const QJsonObject subscribe{
            {"op", "SUBSCRIBE"},
            {"d", QJsonObject{{"topic", SOCKET_TOPIC}}},
        };
        this->socket_.sendText(
            QJsonDocument(subscribe).toJson(QJsonDocument::Compact));
        return;
    }
    if (op == QStringLiteral("SUBSCRIBED"))
    {
        this->reconnectDelay_ = 0;
        // Changes from before this were not named
        this->load();
        return;
    }
    if (op == QStringLiteral("ERROR"))
    {
        qCWarning(chatterinoApp)
            << "[moddex] Socket error:" << body.value("message").toString();
        return;
    }
    if (op != QStringLiteral("DISPATCH") ||
        body.value("type").toString() != QStringLiteral("chat_badge.changed"))
    {
        return;
    }

    const auto userID = body.value("userId").toString();
    const auto slugValue = body.value("slug");
    if (!validUserId(userID) || (!slugValue.isNull() && !slugValue.isString()))
    {
        return;
    }
    // null: the badge was taken off
    const auto slug = slugValue.toString();
    if (this->loading_ > 0)
    {
        this->changesWhileLoading_.insert(userID, slug);
    }
    this->applyChange(userID, slug);

    if (!slug.isEmpty() && !this->badges_.contains(slug))
    {
        // A badge that is newer than the list; it's in the one read now
        if (this->loading_ == 0)
        {
            this->load();
        }
        return;
    }
    WindowManager::notifyBadgesUpdated(userID);
}

void ModdexBadges::socketClosed(quint64 generation)
{
    if (generation != this->socketGeneration_)
    {
        return;
    }
    this->socket_ = {};
    if (!getSettings()->showBadgesModdex)
    {
        return;
    }
    this->reconnectDelay_ =
        this->reconnectDelay_ == 0
            ? SOCKET_RETRY_FIRST
            : std::min(this->reconnectDelay_ * 2, SOCKET_RETRY_MAX);
    this->reconnectTimer_.start(
        this->reconnectDelay_ +
        QRandomGenerator::global()->bounded(SOCKET_RETRY_SPREAD));
}

}  // namespace chatterino
