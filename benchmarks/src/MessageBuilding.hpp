// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "controllers/accounts/AccountController.hpp"
#include "controllers/highlights/HighlightController.hpp"
#include "controllers/sound/NullBackend.hpp"
#include "mocks/BaseApplication.hpp"
#include "mocks/EmoteController.hpp"
#include "mocks/LinkResolver.hpp"
#include "mocks/Logging.hpp"
#include "mocks/TwitchIrcServer.hpp"
#include "mocks/UserData.hpp"
#include "providers/bchat/BChatBadges.hpp"
#include "providers/bttv/BttvBadges.hpp"
#include "providers/chatlee/ChatleeBadges.hpp"
#include "providers/chatsen/ChatsenBadges.hpp"
#include "providers/chatterino/ChatterinoBadges.hpp"
#include "providers/dankchat/DankChatBadges.hpp"
#include "providers/enhancer/EnhancerBadges.hpp"
#include "providers/ffzap/FfzApBadges.hpp"
#include "providers/folhinha/FolhinhaBadges.hpp"
#include "providers/homies/HomiesBadges.hpp"
#include "providers/jilchat/JilChatBadges.hpp"
#include "providers/moddex/ModdexBadges.hpp"
#include "providers/sevenoverlay/SevenOverlayBadges.hpp"
#include "providers/seventv/SeventvBadges.hpp"
#include "providers/seventv/SeventvPersonalEmotes.hpp"
#include "providers/solrino/SolrinoBadges.hpp"
#include "providers/streamnook/StreamNookBadges.hpp"
#include "providers/twitch/PubSubManager.hpp"
#include "providers/twitch/TwitchBadges.hpp"
#include "providers/wydios/WydiosBadges.hpp"

#include <benchmark/benchmark.h>

namespace chatterino::bench {

class MockMessageApplication : public mock::BaseApplication
{
public:
    MockMessageApplication();

    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    IUserDataController *getUserData() override
    {
        return &this->userData;
    }

    AccountController *getAccounts() override
    {
        return &this->accounts;
    }

    ITwitchIrcServer *getTwitch() override
    {
        return &this->twitch;
    }

    ChatterinoBadges *getChatterinoBadges() override
    {
        return &this->chatterinoBadges;
    }

    FfzBadges *getFfzBadges() override
    {
        return &this->ffzBadges;
    }

    BttvBadges *getBttvBadges() override
    {
        return &this->bttvBadges;
    }

    SeventvBadges *getSeventvBadges() override
    {
        return &this->seventvBadges;
    }

    HomiesBadges *getHomiesBadges() override
    {
        return &this->homiesBadges;
    }

    FolhinhaBadges *getFolhinhaBadges() override
    {
        return &this->folhinhaBadges;
    }

    JilChatBadges *getJilChatBadges() override
    {
        return &this->jilChatBadges;
    }

    HighlightController *getHighlights() override
    {
        return &this->highlights;
    }

    TwitchBadges *getTwitchBadges() override
    {
        return &this->twitchBadges;
    }

    BttvEmotes *getBttvEmotes() override
    {
        return &this->bttvEmotes;
    }

    FfzEmotes *getFfzEmotes() override
    {
        return &this->ffzEmotes;
    }

    SeventvEmotes *getSeventvEmotes() override
    {
        return &this->seventvEmotes;
    }

    IStreamerMode *getStreamerMode() override
    {
        return &this->streamerMode;
    }

    ILinkResolver *getLinkResolver() override
    {
        return &this->linkResolver;
    }

    ILogging *getChatLogger() override
    {
        return &this->logging;
    }

    SeventvPersonalEmotes *getSeventvPersonalEmotes() override
    {
        return &this->seventvPersonalEmotes;
    }

    // TwitchChannel connects to PubSub signals in its constructor; this
    // instance never connects anywhere.
    PubSub *getTwitchPubSub() override
    {
        return &this->pubSub;
    }

    // Badge providers MessageBuilder asks for on every message. Bluzyrino is
    // left out on purpose: MessageBuilder handles it missing, and its
    // constructor schedules a load that would run after the mock is gone.
    FfzApBadges *getFfzApBadges() override
    {
        return &this->ffzApBadges;
    }

    DankChatBadges *getDankChatBadges() override
    {
        return &this->dankChatBadges;
    }

    ChatsenBadges *getChatsenBadges() override
    {
        return &this->chatsenBadges;
    }

    EnhancerBadges *getEnhancerBadges() override
    {
        return &this->enhancerBadges;
    }

    BChatBadges *getBChatBadges() override
    {
        return &this->bchatBadges;
    }

    ISoundController *getSound() override
    {
        return &this->sound;
    }

    ChatleeBadges *getChatleeBadges() override
    {
        return &this->chatleeBadges;
    }

    SevenOverlayBadges *getSevenOverlayBadges() override
    {
        return &this->sevenOverlayBadges;
    }

    ModdexBadges *getModdexBadges() override
    {
        return &this->moddexBadges;
    }

    SolrinoBadges *getSolrinoBadges() override
    {
        return &this->solrinoBadges;
    }

    StreamNookBadges *getStreamNookBadges() override
    {
        return &this->streamNookBadges;
    }

    WydiosBadges *getWydiosBadges() override
    {
        return &this->wydiosBadges;
    }

    mock::EmptyLogging logging;
    AccountController accounts;
    mock::EmoteController emotes;
    mock::UserDataController userData;
    mock::MockTwitchIrcServer twitch;
    mock::EmptyLinkResolver linkResolver;
    ChatterinoBadges chatterinoBadges;
    FfzBadges ffzBadges;
    BttvBadges bttvBadges;
    SeventvBadges seventvBadges;
    HomiesBadges homiesBadges;
    FolhinhaBadges folhinhaBadges;
    JilChatBadges jilChatBadges;
    HighlightController highlights;
    TwitchBadges twitchBadges;
    BttvEmotes bttvEmotes;
    FfzEmotes ffzEmotes;
    SeventvEmotes seventvEmotes;
    DisabledStreamerMode streamerMode;
    SeventvPersonalEmotes seventvPersonalEmotes;
    PubSub pubSub{QStringLiteral("wss://127.0.0.1:9050")};
    FfzApBadges ffzApBadges;
    DankChatBadges dankChatBadges;
    ChatsenBadges chatsenBadges;
    EnhancerBadges enhancerBadges;
    BChatBadges bchatBadges;
    NullBackend sound;
    ChatleeBadges chatleeBadges;
    SevenOverlayBadges sevenOverlayBadges;
    ModdexBadges moddexBadges;
    SolrinoBadges solrinoBadges;
    StreamNookBadges streamNookBadges;
    WydiosBadges wydiosBadges;
};

class MessageBenchmark
{
public:
    explicit MessageBenchmark(QString name);

    virtual ~MessageBenchmark()
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    MessageBenchmark(const MessageBenchmark &) = delete;
    MessageBenchmark(MessageBenchmark &&) = delete;
    MessageBenchmark &operator=(const MessageBenchmark &) = delete;
    MessageBenchmark &operator=(MessageBenchmark &&) = delete;

    virtual void run(benchmark::State &state) = 0;

protected:
    QString name;
    MockMessageApplication app;
    std::shared_ptr<TwitchChannel> chan;
    QJsonDocument messages;
};

}  // namespace chatterino::bench
