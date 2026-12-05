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
#include "singletons/WindowManager.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include <mutex>
#include <shared_mutex>

namespace chatterino {

using namespace chatterino::literals;

namespace {

constexpr auto API_ROOT = "https://7overlay.com/api/public";
constexpr qsizetype MAX_PAYLOAD_SIZE = 1024 * 1024;
constexpr qint64 REFRESH_INTERVAL = 30LL * 60 * 1000;
constexpr qint64 RETRY_AFTER_ERROR = 5LL * 60 * 1000;

bool validUserId(const QString &id)
{
    if (id.isEmpty() || id.size() > 20)
    {
        return false;
    }

    for (const QChar c : id)
    {
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
        {
            return false;
        }
    }

    return true;
}

bool validBadgeId(const QString &id)
{
    if (id.isEmpty() || id.size() > 64)
    {
        return false;
    }

    for (const QChar c : id)
    {
        if (!c.isLetterOrNumber() && c != QLatin1Char('-') &&
            c != QLatin1Char('_'))
        {
            return false;
        }
    }

    return true;
}

/// The badge image at the given pixel size, with the version digest so a
/// changed artwork is not served from an old cache
QString imageUrl(const QString &id, const QString &format, int size,
                 const QString &version)
{
    QUrl url(QString::fromLatin1(API_ROOT) + u"/badges/" + id + u"/image." +
             format);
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
    const auto description = object.value("description").toString();
    const auto version = object.value("image_version").toString();
    const auto images = object.value("images").toObject();

    if (!validBadgeId(id) || name.size() > 256 || description.size() > 1024 ||
        version.size() > 128)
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

    auto tooltip = u"7Overlay "_s + (name.isEmpty() ? id : name).toHtmlEscaped();
    if (!description.isEmpty())
    {
        tooltip += u"<br>"_s + description.toHtmlEscaped();
    }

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
    // Refresh cached user badges periodically.
    this->refreshTimer_.setInterval(static_cast<int>(REFRESH_INTERVAL));

    QObject::connect(&this->refreshTimer_, &QTimer::timeout, this, [this] {
        std::unique_lock lock(this->mutex_);
        this->fetchedAt_.clear();
    });

    this->refreshTimer_.start();
}

std::vector<std::shared_ptr<const Emote>> SevenOverlayBadges::getBadges(
    const UserId &userID)
{
    const auto id = userID.string;

    if (!validUserId(id))
    {
        return {};
    }

    std::vector<std::shared_ptr<const Emote>> result;
    bool needsRequest = false;

    {
        std::shared_lock lock(this->mutex_);

        const auto found = this->users_.constFind(id);
        if (found != this->users_.cend())
        {
            result = found.value();
        }

        const auto fetched = this->fetchedAt_.constFind(id);
        needsRequest = fetched == this->fetchedAt_.cend() ||
                       QDateTime::currentMSecsSinceEpoch() - fetched.value() >=
                           REFRESH_INTERVAL;
    }

    if (needsRequest)
    {
        this->requestUserBadge(id);
    }

    return result;
}

bool SevenOverlayBadges::applyPayload(const QString &userID,
                                      const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() > MAX_PAYLOAD_SIZE)
    {
        return false;
    }

    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(payload, &parseError);

    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        return false;
    }

    // Only the badge the user picked to show; null when hidden or none
    std::vector<std::shared_ptr<const Emote>> badges;
    const auto active = document.object().value("active_badge");
    if (active.isObject())
    {
        const auto object = active.toObject();
        if (object.value("usable").toBool(true))
        {
            if (auto badge = makeBadge(object))
            {
                badges.push_back(badge);
            }
        }
    }
    else if (!active.isNull() && !active.isUndefined())
    {
        return false;
    }

    {
        std::unique_lock lock(this->mutex_);

        this->users_.insert(userID, std::move(badges));
        this->fetchedAt_.insert(userID, QDateTime::currentMSecsSinceEpoch());
    }

    return true;
}

void SevenOverlayBadges::requestUserBadge(const QString &userID)
{
    {
        std::unique_lock lock(this->mutex_);

        if (this->requestsInFlight_.contains(userID))
        {
            return;
        }

        this->requestsInFlight_.insert(userID);
    }

    const auto url = QString::fromLatin1(API_ROOT) + u"/users/" + userID +
                     u"/badges";

    NetworkRequest(url)
        .header("Accept", "application/json")
        .timeout(8000)
        .caller(this)
        .onSuccess([this, userID](const NetworkResult &result) {
            if (!this->applyPayload(userID, result.getData()))
            {
                qCWarning(chatterinoApp)
                    << "[7Overlay] Invalid user badge response for Twitch ID:"
                    << userID;
                return;
            }

            this->badgesUpdated.invoke();
            WindowManager::notifyBadgesUpdated(userID);
        })
        .onError([this, userID](const NetworkResult &result) {
            // 7Overlay answers users without an account with 404: no badge,
            // asked again with the next refresh like any other user
            if (result.status() == 404)
            {
                std::unique_lock lock(this->mutex_);
                this->users_.insert(userID, {});
                this->fetchedAt_.insert(userID,
                                        QDateTime::currentMSecsSinceEpoch());
                return;
            }

            qCWarning(chatterinoApp)
                << "[7Overlay] User badge request failed for Twitch ID:"
                << userID << result.formatError();
            // Not again with every message, only after a while
            std::unique_lock lock(this->mutex_);
            this->fetchedAt_.insert(
                userID, QDateTime::currentMSecsSinceEpoch() - REFRESH_INTERVAL +
                            RETRY_AFTER_ERROR);
        })
        .finally([this, userID] {
            std::unique_lock lock(this->mutex_);
            this->requestsInFlight_.remove(userID);
        })
        .execute();
}

}  // namespace chatterino
