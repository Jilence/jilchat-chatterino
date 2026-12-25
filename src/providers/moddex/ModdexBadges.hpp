// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/websockets/WebSocketPool.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;

/// Badges from moddex.tv: the one badge each person picked there to wear in
/// chat (https://api.moddex.tv/docs).
///
/// The list of who wears what is read once over HTTP; moddex's socket then
/// names every change. Changes made while the socket was down are not named,
/// so the list is read again whenever it is back.
class ModdexBadges final : public QObject
{
public:
    /// Starts loading the badges; called once when the app starts
    void initialize();
    ~ModdexBadges() override;

    std::optional<EmotePtr> getBadge(const QString &userID) const;

    /// Reads the list again.
    ///
    /// @param onDone called once the answer is there, with whether loading
    ///               worked
    void load(const std::function<void(bool)> &onDone = {});

    /// These are called on the GUI thread by the socket's listener.
    void socketMessage(quint64 generation, const QByteArray &data);
    void socketClosed(quint64 generation);

private:
    bool applyPayload(const QByteArray &payload);
    /// `slug` is empty for someone who took their badge off
    void applyChange(const QString &userID, const QString &slug);
    void connectSocket();
    void disconnectSocket();

    mutable std::shared_mutex mutex_;
    /// Slug -> badge
    QHash<QString, EmotePtr> badges_;
    /// Twitch user id -> slug
    QHash<QString, QString> users_;

    /// Lists being read, and the changes named since: such a list may be from
    /// before them, so they are applied again on top of it
    int loading_ = 0;
    QHash<QString, QString> changesWhileLoading_;

    std::unique_ptr<WebSocketPool> sockets_;
    WebSocketHandle socket_;
    quint64 socketGeneration_ = 0;
    int reconnectDelay_ = 0;
    QTimer reconnectTimer_;
    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
