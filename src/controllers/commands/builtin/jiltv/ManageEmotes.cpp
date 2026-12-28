// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "controllers/commands/builtin/jiltv/ManageEmotes.hpp"

#include "controllers/commands/CommandContext.hpp"
#include "providers/jiltv/JiltvAuth.hpp"
#include "providers/jiltv/JiltvEmoteSets.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "widgets/dialogs/JiltvEmotesDialog.hpp"

#include <QApplication>

#include <algorithm>

namespace {

using namespace chatterino;

JiltvEmotesDialog::Request makeRequest(const CommandContext &ctx,
                                       JiltvEmotesDialog::Action action)
{
    JiltvEmotesDialog::Request request{
        .action = action,
        .name = ctx.words.value(1),
        .replacement = ctx.words.value(2),
    };
    if (ctx.twitchChannel != nullptr)
    {
        request.channelName = ctx.twitchChannel->getName();
        request.roomId = ctx.twitchChannel->roomId();
    }
    return request;
}

QString openDialog(const CommandContext &ctx, JiltvEmotesDialog::Action action)
{
    JiltvEmotesDialog::open(makeRequest(ctx, action));
    return "";
}

void removeOrOpen(const JiltvEmotesDialog::Request &request,
                  const std::weak_ptr<Channel> &channel)
{
    const auto openMenu = [request] {
        JiltvEmotesDialog::open(request);
    };
    const auto openMenuOnError = [openMenu](const QString &) {
        openMenu();
    };
    jiltvsets::fetchEditable(
        [request, channel, openMenu,
         openMenuOnError](const std::vector<jiltvsets::EditableSet> &sets) {
            const auto set = std::ranges::find(
                sets, request.roomId, &jiltvsets::EditableSet::liveInId);
            if (set == sets.end())
            {
                openMenu();
                return;
            }
            jiltvsets::fetchContents(
                set->id,
                [request, channel, openMenu,
                 setId = set->id](const jiltvsets::Contents &contents) {
                    const auto *entry =
                        jiltvsets::findByName(contents, request.name);
                    if (entry == nullptr)
                    {
                        openMenu();
                        return;
                    }
                    jiltvsets::remove(
                        setId, entry->id, [] {},
                        [channel, name = entry->name](const QString &error) {
                            if (const auto target = channel.lock())
                            {
                                target->addSystemMessage(
                                    QStringLiteral("JilTV didn't remove %1: %2")
                                        .arg(name, error));
                            }
                        });
                },
                openMenuOnError);
        },
        openMenuOnError);
}

}  // namespace

namespace chatterino::commands {

QString jiltvOpenMenu(const CommandContext &ctx)
{
    auto request = makeRequest(ctx, JiltvEmotesDialog::Action::Add);
    request.name.clear();
    request.replacement.clear();
    JiltvEmotesDialog::open(request);
    return "";
}

QString jiltvAddEmote(const CommandContext &ctx)
{
    return openDialog(ctx, JiltvEmotesDialog::Action::Add);
}

QString jiltvRemoveEmote(const CommandContext &ctx)
{
    const auto request = makeRequest(ctx, JiltvEmotesDialog::Action::Remove);
    if (ctx.words.size() != 2 || request.name.isEmpty() ||
        request.roomId.isEmpty())
    {
        JiltvEmotesDialog::open(request);
        return "";
    }
    const std::weak_ptr<Channel> channel = ctx.channel;
    JiltvAuth::instance().load(qApp, [request, channel] {
        if (!JiltvAuth::instance().signedIn())
        {
            JiltvEmotesDialog::open(request);
            return;
        }
        removeOrOpen(request, channel);
    });
    return "";
}

QString jiltvReplaceEmote(const CommandContext &ctx)
{
    return openDialog(ctx, JiltvEmotesDialog::Action::Replace);
}

}  // namespace chatterino::commands
