// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/websockets/WebSocketPool.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QByteArray>
#include <QHashFunctions>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <unordered_map>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

/// Badges from Solrino, a Moltorino-based client: the badge each person
/// chose to wear in Solrino, read from Solrino's public badge list.
class SolrinoBadges final : public QObject
{
public:
    /// Starts loading the badges; called once when the app starts
    void initialize();
    ~SolrinoBadges() override;

    std::optional<EmotePtr> getBadge(const QString &userID) const;

    /// Loads the badges, replacing the ones loaded before.
    ///
    /// @param onDone called once the answer is there, with whether loading
    ///               worked
    void load(const std::function<void(bool)> &onDone = {});

    /// Solrino's badge socket says when the list changed. These are called
    /// on the GUI thread by the socket's listener.
    void socketOpened(quint64 generation);
    void socketMessage(quint64 generation, const QByteArray &data);
    void socketClosed(quint64 generation);

private:
    bool applyPayload(const QByteArray &payload);
    void connectSocket();
    void disconnectSocket();
    void fetch(bool bypassCache, const std::function<void(bool)> &onDone);

    mutable std::shared_mutex mutex_;
    std::unordered_map<QString, EmotePtr> users_;
    QByteArray lastPayload_;
    QTimer refreshTimer_;

    /// The list's generation, which the socket names when it changes
    QString generation_;
    std::unique_ptr<WebSocketPool> sockets_;
    WebSocketHandle socket_;
    quint64 socketGeneration_ = 0;
    bool socketWasOpen_ = false;
    int reconnectDelay_ = 0;
    QTimer reconnectTimer_;
    QTimer changeTimer_;
    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
