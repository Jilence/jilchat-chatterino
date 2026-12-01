// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <cstdint>

namespace chatterino {

/// The emote provider whose emote wins in a channel when several providers
/// have an emote of the same name.
enum class PreferredEmoteProvider : std::uint8_t {
    /// The usual order (JilTV first if that is set in the settings)
    Default,
    JilTV,
    SevenTV,
    BetterTTV,
    FrankerFaceZ,
};

/// The provider picked for `channelName`. Safe to call from any thread.
PreferredEmoteProvider preferredEmoteProvider(const QString &channelName);

/// Picks `provider` for `channelName` and saves it.
void setPreferredEmoteProvider(const QString &channelName,
                               PreferredEmoteProvider provider);

}  // namespace chatterino
