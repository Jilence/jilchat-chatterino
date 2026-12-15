// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/commands/builtin/jiltv/Developer.hpp"

#include "common/Channel.hpp"
#include "controllers/commands/CommandContext.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "singletons/Settings.hpp"

#include <QPointer>

namespace chatterino::commands {

// Both commands are deliberately undocumented: the developer mode is for the
// JilTV team, so it stays out of /help, the settings and autocompletion until
// someone types /jiltv-dev.

QString jiltvDeveloper(const CommandContext &ctx)
{
    if (ctx.channel == nullptr)
    {
        return "";
    }
    const bool on = !getSettings()->jiltvDeveloper.getValue();
    getSettings()->jiltvDeveloper = on;
    if (!on)
    {
        Jiltv::instance().clearPreviews();
        ctx.channel->addSystemMessage("JilTV developer mode is off.");
        return "";
    }
    ctx.channel->addSystemMessage(
        "JilTV developer mode is on. /jiltv-preview <link> shows a draft "
        "paint, badge or font from the studio on everyone in this chat, "
        "/jiltv-preview off ends "
        "it here, /jiltv-preview all-off everywhere. /jiltv-dev turns the "
        "mode off again.");
    return "";
}

QString jiltvPreview(const CommandContext &ctx)
{
    if (ctx.channel == nullptr)
    {
        return "";
    }
    if (!getSettings()->jiltvDeveloper)
    {
        // Silently nothing: never sent to chat (it may hold a secret link).
        return "";
    }
    const auto arg = ctx.words.value(1).trimmed();
    const auto channelName = ctx.channel->getName();
    if (arg.isEmpty())
    {
        ctx.channel->addSystemMessage(
            "Usage: /jiltv-preview <link from the JilTV studio> | off | "
            "all-off");
        return "";
    }
    if (arg == "off")
    {
        ctx.channel->addSystemMessage(
            Jiltv::instance().clearPreview(channelName)
                ? "JilTV preview in this chat ended."
                : "There was no JilTV preview in this chat.");
        return "";
    }
    if (arg == "all-off")
    {
        Jiltv::instance().clearPreviews();
        ctx.channel->addSystemMessage("All JilTV previews ended.");
        return "";
    }

    std::weak_ptr<Channel> weak = ctx.channel;
    Jiltv::instance().setPreview(
        channelName, arg, [weak](bool ok, const QString &text) {
            auto channel = weak.lock();
            if (!channel)
            {
                return;
            }
            channel->addSystemMessage(
                ok ? QStringLiteral("JilTV preview: everyone in this chat "
                                    "wears \"%1\" until /jiltv-preview off.")
                         .arg(text)
                   : QStringLiteral("JilTV preview failed: %1").arg(text));
        });
    return "";
}

}  // namespace chatterino::commands
