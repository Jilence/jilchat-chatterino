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
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <shared_mutex>
#include <vector>

namespace chatterino {

struct Emote;

class SevenOverlayBadges final : public QObject
{
public:
    void initialize();

    std::vector<std::shared_ptr<const Emote>> getBadges(
        const UserId &userID) const;

    /// Fetches the list now. `onDone` gets whether that worked, in the GUI
    /// thread.
    void reload(std::function<void(bool)> onDone);

    /// Shows `badge` (an `active_badge` object from 7Overlay, or null) as
    /// the one `userID` wears until the next list arrives.
    void setActiveBadge(const QString &userID, const QJsonObject &badge);

    pajlada::Signals::NoArgSignal badgesUpdated;

private:
    bool applyPayload(const QByteArray &payload);
    void requestBadges();
    void finishCallbacks(bool success);

    mutable std::shared_mutex mutex_;
    /// Badge id -> badge
    boost::unordered_flat_map<QString, std::shared_ptr<const Emote>> badges_;
    /// Twitch user ID -> the badge that user wears
    boost::unordered_flat_map<QString, std::shared_ptr<const Emote>> users_;
    /// Sent back as If-None-Match, so an unchanged list costs a 304
    QByteArray etag_;
    bool requestInFlight_ = false;
    /// Waiting for the request in flight
    std::vector<std::function<void(bool)>> pendingCallbacks_;
    /// Wait before asking again after a 503, doubled each time
    int retryDelay_ = 15 * 1000;
    QTimer refreshTimer_;
    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
