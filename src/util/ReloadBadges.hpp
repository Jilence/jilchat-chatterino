// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <memory>

class QString;

namespace chatterino {

class Channel;
using ChannelPtr = std::shared_ptr<Channel>;
struct Message;
using MessagePtr = std::shared_ptr<const Message>;

/// Loads the badges of the third-party providers again (Homies, FolhinhaBot,
/// Moltorino, JilChat, Bluzyrino, DankChat, Solrino, BChat, moddex,
/// StreamNook, Chatterino,
/// FrankerFaceZ, FFZ:AP, Chatsen).
///
/// Only the providers whose badges are set to be shown are loaded. Each of
/// them tells `channel` once its answer is there, e.g. "Homies badges
/// reloaded." or "Failed to reload Homies badges.".
///
/// With summarizeBadgeReloads on, `channel` gets one message once every
/// provider answered (or after 30 seconds): how many were reloaded and how
/// many failed, with an arrow that folds the full list out and in.
void reloadBadgeProviders(const ChannelPtr &channel);

/// With summarizeBadgeReloads on: for the next 30 seconds, the badge and
/// emote reload messages `channel` gets ("… emotes reloaded.", "Global
/// Twitch badges loaded.", failures) go into the badge summary and a second
/// summary for the emotes. The emote one is posted 3 seconds after the last
/// of its messages; later ones are added to the posted summaries. Call
/// before reloading. GUI thread.
void summarizeReloads(const ChannelPtr &channel);

/// Folds the list of the reload summary `message` (link value `key`) out or
/// in, by replacing it in `channel`. GUI thread.
void toggleBadgeReloadDetails(const ChannelPtr &channel,
                              const MessagePtr &message, const QString &key);

}  // namespace chatterino
