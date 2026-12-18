// SPDX-FileCopyrightText: 2019 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "common/ChannelChatters.hpp"

#include "common/Channel.hpp"
#include "controllers/ignores/IgnoreController.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "messages/Link.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "singletons/Settings.hpp"

#include <QColor>
#include <QStringBuilder>
#include <QTime>
#include <QUuid>

#include <unordered_map>

using namespace Qt::Literals::StringLiterals;

namespace {

using namespace chatterino;

/// A posted "12 users joined." summary, to fold its names out and in
struct UserListSummary {
    /// "joined" or "parted"
    QString verb;
    QStringList users;
    QTime time;
    bool expanded = false;
};

/// Posted summaries by key; only the newest are kept.
std::unordered_map<QString, UserListSummary> &userListSummaries()
{
    static std::unordered_map<QString, UserListSummary> map;
    return map;
}

QStringList &userListOrder()
{
    static QStringList order;
    return order;
}

constexpr qsizetype MAX_USER_LIST_SUMMARIES = 200;

MessagePtr makeUserListSummary(const QString &key, const UserListSummary &s,
                               ChannelChatters *chatters)
{
    const auto text =
        QStringLiteral("%1 %2 %3.")
            .arg(s.users.size())
            .arg(s.users.size() == 1 ? u"user"_s : u"users"_s, s.verb);

    MessageBuilder builder;
    builder.emplace<TimestampElement>(s.time);
    builder.message().flags.set(MessageFlag::System);
    builder.message().flags.set(MessageFlag::DoNotTriggerNotification);
    builder.message().flags.set(MessageFlag::Collapsed);
    builder.emplace<TextElement>(text, MessageElementFlag::Text,
                                 MessageColor::System);
    builder
        .emplace<TextElement>(s.expanded ? u"▾"_s : u"▸"_s,
                              MessageElementFlag::Text, MessageColor::System)
        ->setLink({Link::ToggleUserListDetails, key});

    if (s.expanded)
    {
        // The names as without the summary: in their color, each one opens
        // the usercard.
        builder.emplace<LinebreakElement>(MessageElementFlag::Text);
        bool first = true;
        for (const auto &user : s.users)
        {
            if (!first)
            {
                builder.emplace<TextElement>(u","_s, MessageElementFlag::Text,
                                             MessageColor::System);
            }
            first = false;
            MessageColor color = MessageColor::System;
            if (chatters != nullptr)
            {
                if (auto c = chatters->getUserColor(user); c.isValid())
                {
                    color = MessageColor(c);
                }
            }
            builder
                .emplace<MentionElement>(user, user, MessageColor::System,
                                         color)
                ->setTrailingSpace(false);
        }
    }

    const QString full = text % u' ' % s.users.join(u", ");
    builder.message().messageText = full;
    builder.message().searchText = full;
    return builder.release();
}

/// The message for a batch of joined or parted users
MessagePtr makeUsersMessage(const QString &verb, const QStringList &users,
                            Channel &channel, ChannelChatters *chatters)
{
    if (!getSettings()->summarizeJoinsAndParts)
    {
        return MessageBuilder::makeListOfUsersMessage(u"Users "_s % verb % u':',
                                                      users, &channel,
                                                      {MessageFlag::Collapsed});
    }
    const auto key = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto &order = userListOrder();
    order.push_back(key);
    if (order.size() > MAX_USER_LIST_SUMMARIES)
    {
        userListSummaries().erase(order.takeFirst());
    }
    auto &s = userListSummaries()[key];
    s = {.verb = verb, .users = users, .time = QTime::currentTime()};
    return makeUserListSummary(key, s, chatters);
}

}  // namespace

namespace chatterino {

void ChannelChatters::toggleUserList(
    const std::shared_ptr<Channel> &channel,
    const std::shared_ptr<const Message> &message, const QString &key)
{
    auto &map = userListSummaries();
    const auto it = map.find(key);
    if (!channel || !message || it == map.end())
    {
        return;
    }
    it->second.expanded = !it->second.expanded;
    channel->replaceMessage(
        message,
        makeUserListSummary(key, it->second,
                            dynamic_cast<ChannelChatters *>(channel.get())));
}

ChannelChatters::ChannelChatters(Channel &channel)
    : channel_(channel)
    , chatterColors_(ChannelChatters::maxChatterColorCount)
{
}

SharedAccessGuard<const ChatterSet> ChannelChatters::accessChatters() const
{
    return this->chatters_.accessConst();
}

void ChannelChatters::addRecentChatter(const QString &user)
{
    auto chatters = this->chatters_.access();
    chatters->addRecentChatter(user);
}

void ChannelChatters::addJoinedUser(const QString &user, bool isMod,
                                    bool isBroadcaster)
{
    assertInGuiThread();

    if (isIgnoredMessage(IgnoredMessageParameters{
            .message = {},
            .twitchUserID = {},
            .twitchUserLogin = user,
            .isMod = isMod,
            .isBroadcaster = isBroadcaster,
        }))
    {
        return;
    }

    this->joinedUsers_.access()->append(user);

    if (!this->joinedUsersMergeQueued_)
    {
        this->joinedUsersMergeQueued_ = true;

        QTimer::singleShot(500, &this->lifetimeGuard_, [this] {
            auto joinedUsers = this->joinedUsers_.access();
            joinedUsers->sort();

            this->channel_.addMessage(
                makeUsersMessage(u"joined"_s, *joinedUsers, this->channel_,
                                 this),
                MessageContext::Original);

            joinedUsers->clear();
            this->joinedUsersMergeQueued_ = false;
        });
    }
}

void ChannelChatters::addPartedUser(const QString &user, bool isMod,
                                    bool isBroadcaster)
{
    assertInGuiThread();

    if (isIgnoredMessage(IgnoredMessageParameters{
            .message = {},
            .twitchUserID = {},
            .twitchUserLogin = user,
            .isMod = isMod,
            .isBroadcaster = isBroadcaster,
        }))
    {
        return;
    }

    this->partedUsers_.access()->append(user);

    if (!this->partedUsersMergeQueued_)
    {
        this->partedUsersMergeQueued_ = true;

        QTimer::singleShot(500, &this->lifetimeGuard_, [this] {
            auto partedUsers = this->partedUsers_.access();
            partedUsers->sort();

            this->channel_.addMessage(
                makeUsersMessage(u"parted"_s, *partedUsers, this->channel_,
                                 this),
                MessageContext::Original);

            partedUsers->clear();
            this->partedUsersMergeQueued_ = false;
        });
    }
}

void ChannelChatters::updateOnlineChatters(
    const std::unordered_set<QString> &usernames)
{
    auto chatters = this->chatters_.access();
    chatters->updateOnlineChatters(usernames);
}

size_t ChannelChatters::colorsSize() const
{
    auto size = this->chatterColors_.access()->size();
    return size;
}

void ChannelChatters::setMentionFlag(MessageElementFlag flag)
{
    this->mentionFlags_ = flag;
}

QColor ChannelChatters::getUserColor(const QString &user) const
{
    const auto chatterColors = this->chatterColors_.access();

    auto lowerUser = user.toLower();

    if (!chatterColors->exists(lowerUser))
    {
        return QColor();
    }

    return QColor::fromRgb(chatterColors->get(lowerUser));
}

void ChannelChatters::setUserColor(const QString &user, const QColor &color)
{
    const auto chatterColors = this->chatterColors_.access();
    chatterColors->put(user.toLower(), color.rgb());
}

}  // namespace chatterino
