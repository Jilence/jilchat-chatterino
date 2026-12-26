// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QHashFunctions>
#include <QString>

#include <functional>
#include <memory>
#include <shared_mutex>
#include <unordered_map>
#include <vector>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

/// BChat's badges (admin, supporter and personal ones), from its public
/// badge list. The list can only be read: who wears which badge is set
/// on BChat's side.
class BChatBadges final
{
public:
    /// Starts loading the badges; called once when the app starts
    void initialize();

    /// The BChat badges a Twitch user shows in chat, sorted by badge key
    std::vector<EmotePtr> getBadges(const QString &userID) const;

    /// Loads the badges and who shows them, replacing the ones loaded before.
    ///
    /// @param onDone called once it's done, with whether loading worked
    void load(const std::function<void(bool)> &onDone = {});

private:
    mutable std::shared_mutex mutex_;
    std::unordered_map<QString, std::vector<EmotePtr>> badgeMap_;
    bool loading_ = false;
};

}  // namespace chatterino
