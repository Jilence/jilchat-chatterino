// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Aliases.hpp"
#include "util/QStringHash.hpp"  // IWYU pragma: keep

#include <boost/unordered/unordered_flat_map.hpp>
#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <shared_mutex>
#include <vector>

namespace chatterino {

struct Emote;

class BadgeHQBadges final : public QObject
{
public:
    void initialize();
    std::vector<std::shared_ptr<const Emote>> getBadges(
        const UserId &userID) const;

    /// Fetches the badges now. `onDone` gets whether that worked, in the
    /// GUI thread.
    void reload(std::function<void(bool)> onDone);

    /// Shows the staff badge `staffId` and the badge `badgeId` (each none if
    /// empty) as the ones `userID` wears until the next list, which BadgeHQ
    /// caches for a few minutes.
    void setWornBadges(const QString &userID, const QString &staffId,
                       const QString &badgeId);

    pajlada::Signals::NoArgSignal badgesUpdated;

private:
    bool applyPayload(const QByteArray &payload);
    void requestBadges();
    void finishCallbacks(bool success);

    mutable std::shared_mutex mutex_;
    boost::unordered_flat_map<QString,
                              std::vector<std::shared_ptr<const Emote>>>
        users_;
    boost::unordered_flat_map<QString, std::shared_ptr<const Emote>> badges_;
    QByteArray lastPayload_;
    QTimer refreshTimer_;
    bool requestInFlight_ = false;
    /// Waiting for the request in flight
    std::vector<std::function<void(bool)>> pendingCallbacks_;
    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
