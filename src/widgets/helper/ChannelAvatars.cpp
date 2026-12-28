// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/ChannelAvatars.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "singletons/WindowManager.hpp"

#include <QRegularExpression>
#include <QTimer>

namespace {

constexpr int BATCH_SIZE = 100;
constexpr int BATCH_DELAY_MS = 300;
constexpr qint64 RETRY_SECS = 60;
constexpr int RETRY_DELAY_MS = 4000;
constexpr int MAX_RETRIES = 5;

}  // namespace

namespace chatterino {

ChannelAvatars &ChannelAvatars::instance()
{
    static ChannelAvatars avatars;
    return avatars;
}

ImagePtr ChannelAvatars::get(const QString &login)
{
    if (const auto it = this->images_.constFind(login);
        it != this->images_.constEnd())
    {
        return *it;
    }
    const auto now = QDateTime::currentDateTimeUtc();
    const auto last = this->requested_.value(login);
    static const QRegularExpression validLogin(
        QStringLiteral("^[a-zA-Z0-9_]{1,25}$"));
    if (!validLogin.match(login).hasMatch() ||
        (last.isValid() && last.secsTo(now) < RETRY_SECS))
    {
        return nullptr;
    }
    this->requested_.insert(login, now);
    if (this->pending_.isEmpty())
    {
        QTimer::singleShot(BATCH_DELAY_MS, qApp, [this] {
            this->requestPending();
        });
    }
    this->pending_.append(login);
    return nullptr;
}

void ChannelAvatars::requestPending()
{
    while (!this->pending_.isEmpty())
    {
        const auto batch = this->pending_.mid(0, BATCH_SIZE);
        this->pending_ = this->pending_.mid(batch.size());
        getHelix()->fetchUsers(
            {}, batch,
            [this](const std::vector<HelixUser> &users) {
                for (const auto &user : users)
                {
                    auto url = user.profileImageUrl;
                    url.replace(QStringLiteral("300x300"),
                                QStringLiteral("70x70"));
                    if (!url.isEmpty())
                    {
                        this->images_.insert(user.login,
                                             Image::fromUrl({url}, 1));
                    }
                }
                getApp()->getWindows()->layoutChannelViews();
            },
            [this, batch] {
                if (++this->failures_ > MAX_RETRIES)
                {
                    return;
                }
                QTimer::singleShot(RETRY_DELAY_MS, qApp, [this, batch] {
                    for (const auto &login : batch)
                    {
                        this->requested_.remove(login);
                    }
                    getApp()->getWindows()->layoutChannelViews();
                });
            });
    }
}

}  // namespace chatterino
