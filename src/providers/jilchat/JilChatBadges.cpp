// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/jilchat/JilChatBadges.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/Outcome.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "singletons/WindowManager.hpp"

#include <QJsonObject>
#include <QJsonValue>
#include <QSize>
#include <QTimer>
#include <QUrl>

#include <mutex>

namespace chatterino {

namespace {

using namespace Qt::Literals;

constexpr QSize BADGE_BASE_SIZE(18, 18);

// JilChat serves a single high-resolution badge image. We build a proper
// multi-tier ImageSet from that one URL so both inline chat rendering (which on
// HiDPI screens needs 2x/3x pixels to stay crisp) and the hover tooltip
// (getImage(3.0)) are backed by real pixels instead of upscaling the tiny 18px
// bitmap. All tiers share the URL; the per-scale cache key in Image::fromUrl
// keeps them as distinct Image instances.
ImageSet makeJilChatImageSet(const QString &imageUrl)
{
    const Url url{imageUrl};
    return ImageSet{
        Image::fromAutoscaledUrl(url, BADGE_BASE_SIZE.width()),
        Image::fromUrl(url, 0.5, BADGE_BASE_SIZE * 2),
        Image::fromUrl(url, 0.25, BADGE_BASE_SIZE * 4),
    };
}

EmotePtr makeJilChatBadge(const QJsonObject &badgeJson)
{
    const auto id = badgeJson.value("id").toString();
    const auto slug = badgeJson.value("slug").toString();
    const auto name = badgeJson.value("name").toString();
    const auto imageUrl = badgeJson.value("image_url").toString();

    if (id.isEmpty() || name.isEmpty() || imageUrl.isEmpty())
    {
        return nullptr;
    }

    auto emote = Emote{
        .name = EmoteName{u"jilchat:" % (slug.isEmpty() ? name : slug)},
        .images = makeJilChatImageSet(imageUrl),
        .tooltip = Tooltip{name.toHtmlEscaped()},
        .homePage = Url{},
        .id = EmoteId{id},
    };

    return std::make_shared<const Emote>(std::move(emote));
}

}  // namespace

void JilChatBadges::initialize()
{
    this->loadJilChatBadges();

    // Periodically re-fetch so badge changes appear without a manual F5.
    this->refreshTimer_.setInterval(30000);
    QObject::connect(&this->refreshTimer_, &QTimer::timeout, [this] {
        this->loadJilChatBadges();
    });
    this->refreshTimer_.start();
}

void JilChatBadges::loadJilChatBadges(const std::function<void(bool)> &onDone)
{
    static QUrl url("https://api.jil.chat/v1/badges");

    NetworkRequest(url)
        .concurrent()
        .onSuccess([this, onDone](const auto &result) -> Outcome {
            const auto jsonRoot = result.parseJsonValue();
            if (!jsonRoot.isArray())
            {
                if (onDone)
                {
                    onDone(false);
                }
                return Failure;
            }

            this->applyBadgeJson(jsonRoot.toArray());
            if (onDone)
            {
                onDone(true);
            }
            return Success;
        })
        .onError([onDone](const auto & /*result*/) {
            if (onDone)
            {
                onDone(false);
            }
        })
        .execute();
}

std::vector<EmotePtr> JilChatBadges::getBadges(const UserId &id) const
{
    std::shared_lock lock(this->mutex_);

    const auto it = this->badgeMap_.find(id.string);
    if (it != this->badgeMap_.end())
    {
        return it->second;
    }
    return {};
}

void JilChatBadges::applyBadgeJson(const QJsonArray &jsonRoot)
{
    {
        // The periodic refresh usually returns the same list; skip the rebuild
        // and the badgesUpdated notification when nothing changed.
        std::unique_lock lock(this->mutex_);
        if (jsonRoot == this->lastPayload_)
        {
            return;
        }
        this->lastPayload_ = jsonRoot;
    }

    std::unordered_map<QString, std::vector<EmotePtr>> badgeMap;

    for (const auto &jsonBadgeValue : jsonRoot)
    {
        const auto jsonBadge = jsonBadgeValue.toObject();
        auto emote = makeJilChatBadge(jsonBadge);
        if (!emote)
        {
            continue;
        }

        const auto users = jsonBadge.value("users").toArray();
        for (const auto &jsonUserValue : users)
        {
            const auto user = jsonUserValue.toObject();
            const auto userId = user.value("twitch_id").toString();
            if (userId.isEmpty())
            {
                continue;
            }

            badgeMap[userId].push_back(emote);
        }
    }

    std::unique_lock lock(this->mutex_);
    this->badgeMap_ = std::move(badgeMap);
    WindowManager::notifyBadgesUpdated();
}

}  // namespace chatterino
