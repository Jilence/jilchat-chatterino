// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/ReloadBadges.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "messages/Link.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "providers/badgehq/BadgeHQBadges.hpp"
#include "providers/bchat/BChatBadges.hpp"
#include "providers/bluzyrino/BluzyrinoBadges.hpp"
#include "providers/chatlee/ChatleeBadges.hpp"
#include "providers/chatsen/ChatsenBadges.hpp"
#include "providers/chatterino/ChatterinoBadges.hpp"
#include "providers/dankchat/DankChatBadges.hpp"
#include "providers/enhancer/EnhancerBadges.hpp"
#include "providers/ffz/FfzBadges.hpp"
#include "providers/ffzap/FfzApBadges.hpp"
#include "providers/folhinha/FolhinhaBadges.hpp"
#include "providers/homies/HomiesBadges.hpp"
#include "providers/jilchat/JilChatBadges.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "providers/limerino/LimerinoBadges.hpp"
#include "providers/moddex/ModdexBadges.hpp"
#include "providers/moltorino/MoltorinoSupporterBadges.hpp"
#include "providers/sevenoverlay/SevenOverlayBadges.hpp"
#include "providers/solrino/SolrinoBadges.hpp"
#include "providers/streamnook/StreamNookBadges.hpp"
#include "providers/wydios/WydiosBadges.hpp"
#include "singletons/Settings.hpp"
#include "util/PostToThread.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QString>
#include <QStringBuilder>
#include <QStringList>
#include <QTime>
#include <QTimer>
#include <QUuid>

#include <functional>
#include <unordered_map>
#include <utility>

namespace {

using namespace chatterino;
using namespace Qt::Literals::StringLiterals;

/// A callback that tells `channel` how reloading `what` went. It may be
/// called from any thread.
std::function<void(bool)> reloadMessage(const ChannelPtr &channel, QString what)
{
    return [weak = std::weak_ptr<Channel>(channel),
            what = std::move(what)](bool success) {
        runInGuiThread([weak, what, success] {
            auto channel = weak.lock();
            if (!channel)
            {
                return;
            }

            if (success)
            {
                channel->addSystemMessage(what % u" reloaded.");
            }
            else
            {
                channel->addSystemMessage(u"Failed to reload " % what % u'.');
            }
        });
    };
}

/// What a posted summary shows, to fold its list out and in
struct SummaryDetails {
    /// What was reloaded, e.g. "badge providers"
    QString what;
    QTime time;
    int reloaded = 0;
    int failed = 0;
    QStringList lines;
    bool expanded = false;
};

/// Posted summaries by key; only the newest are kept.
std::unordered_map<QString, SummaryDetails> &summaryDetails()
{
    static std::unordered_map<QString, SummaryDetails> details;
    return details;
}

QStringList &summaryOrder()
{
    static QStringList order;
    return order;
}

constexpr qsizetype MAX_SUMMARIES = 50;
/// How long a reload collects messages
constexpr int SESSION_MS = 30000;
/// Emotes are summarized this long after the last of their messages
constexpr int QUIET_MS = 3000;

MessagePtr makeSummaryMessage(const QString &key, const SummaryDetails &d)
{
    const auto text = QStringLiteral("%1 %2 reloaded, %3 failed.")
                          .arg(d.reloaded)
                          .arg(d.what)
                          .arg(d.failed);
    MessageBuilder builder(systemMessage, text, d.time);
    builder
        .emplace<TextElement>(d.expanded ? u"▾"_s : u"▸"_s,
                              MessageElementFlag::Text, MessageColor::System)
        ->setLink({Link::ToggleBadgeReloadDetails, key});
    if (d.expanded)
    {
        for (const auto &line : d.lines)
        {
            builder.emplace<LinebreakElement>(MessageElementFlag::Text);
            builder.emplace<TextElement>(line, MessageElementFlag::Text,
                                         MessageColor::System);
        }
    }
    const auto full =
        d.lines.isEmpty() ? text : text % u'\n' % d.lines.join(u'\n');
    builder.message().messageText = full;
    builder.message().searchText = full;
    return builder.release();
}

bool isFailure(const QString &line)
{
    return line.contains(u"fail", Qt::CaseInsensitive) ||
           line.contains(u"error", Qt::CaseInsensitive);
}

/// The badge or emote half of a reload
struct SummaryGroup {
    QString what;
    QStringList lines;
    /// Set once posted
    QString key;
    MessagePtr message;
};

/// One reload (F5) of a channel with summarizeBadgeReloads on: collects the
/// answers of the badge providers and the channel's badge and emote reload
/// messages for SESSION_MS. Each half is posted as one summary; what comes
/// after that is added to the posted summary. GUI thread only.
struct ReloadSession {
    std::weak_ptr<Channel> channel;
    SummaryGroup badges{.what = QStringLiteral("badge providers")};
    SummaryGroup emotes{.what = QStringLiteral("emote providers")};
    /// Badge providers asked and not answered yet
    QStringList waiting;
    /// The badge providers are still being asked or answering
    bool round = false;
    /// Holds the round open until every provider was asked
    bool asking = false;
    QTimer quiet;
    QTimer limit;
    bool ended = false;
};

/// Running sessions by channel
std::unordered_map<const Channel *, std::shared_ptr<ReloadSession>> &sessions()
{
    static std::unordered_map<const Channel *, std::shared_ptr<ReloadSession>>
        map;
    return map;
}

void post(ReloadSession &s, SummaryGroup &g)
{
    auto channel = s.channel.lock();
    if (!channel || g.lines.isEmpty())
    {
        return;
    }
    SummaryDetails d;
    d.what = g.what;
    d.time = QTime::currentTime();
    d.lines = g.lines;
    for (const auto &line : std::as_const(g.lines))
    {
        ++(isFailure(line) ? d.failed : d.reloaded);
    }

    if (g.key.isEmpty())
    {
        g.key = QUuid::createUuid().toString(QUuid::WithoutBraces);
        auto &order = summaryOrder();
        order.push_back(g.key);
        if (order.size() > MAX_SUMMARIES)
        {
            summaryDetails().erase(order.takeFirst());
        }
        summaryDetails()[g.key] = d;
        g.message = makeSummaryMessage(g.key, d);
        channel->addMessage(g.message, MessageContext::Original);
        return;
    }

    // Posted already: show the late line in it, keeping time and folding
    auto &stored = summaryDetails()[g.key];
    d.time = stored.time;
    d.expanded = stored.expanded;
    stored = d;
    auto replacement = makeSummaryMessage(g.key, d);
    channel->replaceMessage(g.message, replacement);
    g.message = std::move(replacement);
}

void addLine(ReloadSession &s, SummaryGroup &g, const QString &line,
             bool postNow)
{
    g.lines.push_back(line);
    if (!g.key.isEmpty() || postNow)
    {
        post(s, g);
    }
}

void endSession(const std::shared_ptr<ReloadSession> &s)
{
    if (s->ended)
    {
        return;
    }
    s->ended = true;
    s->quiet.stop();
    s->limit.stop();
    for (const auto &name : std::as_const(s->waiting))
    {
        s->badges.lines.push_back(u"Failed to reload " % name %
                                  u" (no answer).");
    }
    s->waiting.clear();
    post(*s, s->badges);
    post(*s, s->emotes);

    auto channel = s->channel.lock();
    auto &map = sessions();
    const auto it = map.find(channel.get());
    // A timer of the session may be calling this: let go of it later.
    QTimer::singleShot(
        0, qApp,
        [keep = s,
         interceptor =
             channel ? std::exchange(channel->systemMessageInterceptor, {})
                     : std::function<bool(const QString &)>{}] {});
    if (it != map.end() && it->second == s)
    {
        map.erase(it);
    }
}

/// The running session of `channel`, or a new one
std::shared_ptr<ReloadSession> session(const ChannelPtr &channel)
{
    auto &map = sessions();
    if (const auto it = map.find(channel.get()); it != map.end())
    {
        return it->second;
    }
    auto s = std::make_shared<ReloadSession>();
    s->channel = channel;
    s->quiet.setSingleShot(true);
    s->quiet.setInterval(QUIET_MS);
    s->limit.setSingleShot(true);
    s->limit.setInterval(SESSION_MS);
    const std::weak_ptr<ReloadSession> weak = s;
    QObject::connect(&s->quiet, &QTimer::timeout, [weak] {
        if (auto s = weak.lock())
        {
            post(*s, s->emotes);
            if (!s->round)
            {
                post(*s, s->badges);
            }
        }
    });
    QObject::connect(&s->limit, &QTimer::timeout, [weak] {
        if (auto s = weak.lock())
        {
            endSession(s);
        }
    });
    channel->systemMessageInterceptor = [weak](const QString &text) {
        auto s = weak.lock();
        if (!s || s->ended)
        {
            return false;
        }
        // "… channel emotes reloaded.", "Failed to fetch … emotes …", but
        // not live updates like "added 7TV emote X"
        if (text.contains(u"emotes", Qt::CaseInsensitive))
        {
            addLine(*s, s->emotes, text, false);
            s->quiet.start();
            return true;
        }
        // "FrankerFaceZ channel badges reloaded.", "Global Twitch badges
        // loaded."
        if (text.contains(u"badges", Qt::CaseInsensitive))
        {
            addLine(*s, s->badges, text, false);
            s->quiet.start();
            return true;
        }
        return false;
    };
    s->limit.start();
    map.emplace(channel.get(), s);
    return s;
}

void finishRoundIfDone(ReloadSession &s)
{
    if (s.round && !s.asking && s.waiting.isEmpty())
    {
        s.round = false;
        post(s, s.badges);
    }
}

/// Like reloadMessage(), but records the answer in `s`
std::function<void(bool)> sessionCallback(
    const std::shared_ptr<ReloadSession> &s, const QString &what)
{
    s->waiting.push_back(what);
    return [weak = std::weak_ptr<ReloadSession>(s), what](bool success) {
        runInGuiThread([weak, what, success] {
            auto s = weak.lock();
            if (!s || s->ended || !s->waiting.contains(what))
            {
                return;
            }
            s->waiting.removeOne(what);
            addLine(*s, s->badges,
                    success ? QString(what % u" reloaded.")
                            : QString(u"Failed to reload " % what % u'.'),
                    false);
            finishRoundIfDone(*s);
        });
    };
}

}  // namespace

namespace chatterino {

void summarizeReloads(const ChannelPtr &channel)
{
    if (channel && getSettings()->summarizeBadgeReloads)
    {
        session(channel);
    }
}

void toggleBadgeReloadDetails(const ChannelPtr &channel,
                              const MessagePtr &message, const QString &key)
{
    auto &details = summaryDetails();
    const auto it = details.find(key);
    if (!channel || !message || it == details.end())
    {
        return;
    }
    it->second.expanded = !it->second.expanded;
    auto replacement = makeSummaryMessage(key, it->second);
    channel->replaceMessage(message, replacement);
    // A running session must replace this one when a late line comes
    for (auto &[_, s] : sessions())
    {
        for (auto *g : {&s->badges, &s->emotes})
        {
            if (g->key == key)
            {
                g->message = replacement;
            }
        }
    }
}

void reloadBadgeProviders(const ChannelPtr &channel)
{
    auto *app = getApp();
    auto *settings = getSettings();

    std::shared_ptr<ReloadSession> summary;
    if (settings->summarizeBadgeReloads && channel)
    {
        summary = session(channel);
        summary->round = true;
        summary->asking = true;
    }
    const auto report = [&](const QString &what) {
        return summary ? sessionCallback(summary, what)
                       : reloadMessage(channel, what);
    };

    if (settings->showBadgesHomiesSupporter || settings->showBadgesHomiesCustom)
    {
        app->getHomiesBadges()->loadHomiesBadges(report("Homies badges"));
    }
    if (settings->showBadgesFolhinha)
    {
        app->getFolhinhaBadges()->loadFolhinhaBadges(
            report("FolhinhaBot badges"));
    }
    if (settings->showBadgesMoltorino)
    {
        if (auto *moltorino = app->getMoltorinoSupporterBadges())
        {
            moltorino->refreshNow(report("Moltorino badges"));
        }
    }
    if (settings->showBadgesJilChat)
    {
        app->getJilChatBadges()->loadJilChatBadges(report("JilChat badges"));
    }
    if (settings->showBadgesBluzyrino)
    {
        app->getBluzyrinoBadges()->loadBluzyrinoBadges(
            report("Bluzyrino badges"));
    }
    if (settings->showBadgesBadgeHQ)
    {
        if (auto *badgeHQ = app->getBadgeHQBadges())
        {
            badgeHQ->reload(report("BadgeHQ badges"));
        }
    }
    if (settings->showBadgesLimerino)
    {
        if (auto *limerino = app->getLimerinoBadges())
        {
            limerino->reload(report("Limerino badges"));
        }
    }
    if (settings->showBadgesDankChat)
    {
        app->getDankChatBadges()->load(report("DankChat badges"));
    }
    if (settings->showBadgesChatlee)
    {
        app->getChatleeBadges()->load(report("Chatlee badges"));
    }
    if (settings->showBadgesSolrino)
    {
        app->getSolrinoBadges()->load(report("Solrino badges"));
    }
    if (settings->showBadgesWydios)
    {
        if (auto *wydios = app->getWydiosBadges())
        {
            // Asked per user as they chat, so there is nothing to wait for
            wydios->reload();
            report("Wydios badges")(true);
        }
    }
    if (settings->enableJiltv && settings->showBadgesJiltv)
    {
        Jiltv::instance().reloadCosmetics(report("JilTV badges"));
    }
    if (settings->showBadgesSevenOverlay)
    {
        if (auto *sevenOverlay = app->getSevenOverlayBadges())
        {
            sevenOverlay->reload(report("7Overlay badges"));
        }
    }
    if (settings->showBadgesBChat)
    {
        app->getBChatBadges()->load(report("BChat badges"));
    }
    if (settings->showBadgesModdex)
    {
        app->getModdexBadges()->load(report("moddex badges"));
    }
    if (settings->showBadgesStreamNook)
    {
        app->getStreamNookBadges()->load(report("StreamNook badges"));
    }
    if (settings->showBadgesChatterino)
    {
        app->getChatterinoBadges()->reload(report("Chatterino badges"));
    }
    if (settings->showBadgesFfz)
    {
        app->getFfzBadges()->load(report("FrankerFaceZ badges"));
    }
    if (settings->showBadgesFfzAp)
    {
        app->getFfzApBadges()->load(report("FFZ:AP badges"));
    }
    if (settings->showBadgesChatsen)
    {
        app->getChatsenBadges()->load(report("Chatsen badges"));
    }
    if (settings->showBadgesEnhancer)
    {
        app->getEnhancerBadges()->load(report("Enhancer badges"));
    }

    if (summary)
    {
        // Every provider was asked
        summary->asking = false;
        finishRoundIfDone(*summary);
    }
}

}  // namespace chatterino
