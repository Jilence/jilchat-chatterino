// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/bchat/BChatBadges.hpp"

#include "common/Literals.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/ImageSet.hpp"
#include "singletons/WindowManager.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

namespace chatterino {

using namespace chatterino::literals;

namespace {

const QString BADGES_URL = u"https://www.itsbr0dyy.dev/api/badges"_s;
constexpr QSize BADGE_BASE_SIZE(18, 18);

EmotePtr makeBadge(const QString &id, const QJsonObject &badge)
{
    const auto images = badge.value("images").toObject();
    const auto image = [&](const char *size) {
        return images.value(size).toString();
    };
    if (image("1x").isEmpty())
    {
        return nullptr;
    }
    const auto at = [&](const char *size, const char *fallback) {
        const auto url = image(size);
        return url.isEmpty() ? image(fallback) : url;
    };
    auto title = badge.value("title").toString();
    if (title.isEmpty())
    {
        title = id;
    }
    // Most badges have one image for all sizes: given as three tiers all
    // the same, the big hover preview still loads it at its full size
    return std::make_shared<const Emote>(Emote{
        .name = EmoteName{u"bchat:"_s + id},
        .images =
            ImageSet{
                Image::fromUrl(Url{image("1x")}, 1.0, BADGE_BASE_SIZE),
                Image::fromUrl(Url{at("2x", "1x")}, 0.5, BADGE_BASE_SIZE * 2),
                Image::fromUrl(Url{at("4x", "2x")}, 0.25, BADGE_BASE_SIZE * 4),
            },
        .tooltip = Tooltip{u"BChat "_s + title},
        .homePage = Url{},
        .id = EmoteId{id},
    });
}

}  // namespace

void BChatBadges::initialize()
{
    QTimer::singleShot(4000, QCoreApplication::instance(), [this] {
        this->load();
    });
}

std::vector<EmotePtr> BChatBadges::getBadges(const QString &userID) const
{
    std::shared_lock lock(this->mutex_);
    const auto it = this->badgeMap_.find(userID);
    return it != this->badgeMap_.end() ? it->second : std::vector<EmotePtr>{};
}

void BChatBadges::load(const std::function<void(bool)> &onDone)
{
    if (this->loading_)
    {
        if (onDone)
        {
            onDone(false);
        }
        return;
    }
    this->loading_ = true;

    NetworkRequest(BADGES_URL)
        .timeout(15000)
        .onSuccess([this, onDone](const NetworkResult &result) {
            const auto badges = result.parseJson().value("badges").toObject();
            std::unordered_map<QString, std::vector<EmotePtr>> users;
            for (auto it = badges.begin(); it != badges.end(); ++it)
            {
                const auto badge = it.value().toObject();
                auto emote = makeBadge(it.key(), badge);
                if (!emote)
                {
                    continue;
                }
                const auto ids = badge.value("users").toArray();
                for (const auto &id : ids)
                {
                    const auto userID = id.isString()
                                            ? id.toString()
                                            : QString::number(id.toInteger());
                    if (!userID.isEmpty())
                    {
                        users[userID].push_back(emote);
                    }
                }
            }
            const auto count = users.size();
            {
                std::unique_lock lock(this->mutex_);
                this->badgeMap_ = std::move(users);
            }
            this->loading_ = false;
            WindowManager::notifyBadgesUpdated();
            qCDebug(chatterinoApp)
                << "[BChat] Loaded badges for" << count << "users";
            if (onDone)
            {
                onDone(true);
            }
        })
        .onError([this, onDone](const NetworkResult &result) {
            qCWarning(chatterinoApp)
                << "[BChat] Failed to load badges:" << result.formatError();
            this->loading_ = false;
            if (onDone)
            {
                onDone(false);
            }
        })
        .execute();
}

}  // namespace chatterino
