#pragma once

#include "providers/seventv/paints/Paint.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QJsonArray>
#include <QString>

#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <variant>

namespace chatterino {

namespace seventv::eventapi {
struct TwitchUser;
struct KickUser;
using User = std::variant<TwitchUser, KickUser>;
}  // namespace seventv::eventapi

class SeventvPaints
{
public:
    SeventvPaints();

    void addPaint(const QJsonObject &paintJson);
    void assignPaintToUsers(const QString &paintID,
                            std::span<const seventv::eventapi::User> users);
    void clearPaintFromUsers(const QString &paintID,
                             std::span<const seventv::eventapi::User> users);

    /// Returns nullptr for paints the user hid, unless `includeHidden` is set.
    std::shared_ptr<Paint> getPaint(const QString &userName, bool kick,
                                    bool includeHidden = false) const;
    /// A paint added with addPaint, or nullptr.
    std::shared_ptr<Paint> getPaintById(const QString &paintID) const;

    /// Whether the user hid `paint`. Works for JilTV and BetterTTV paints, too.
    bool isPaintHidden(const Paint &paint) const;
    /// Must be called from the GUI thread.
    static void hidePaint(const Paint &paint);
    /// Must be called from the GUI thread.
    static void unhidePaint(const Paint &paint);

private:
    void updateHiddenPaints();
    /// `mutex_` must be locked.
    bool isHidden(const Paint &paint) const;

    mutable std::shared_mutex mutex_;

    std::unordered_map<QString, std::shared_ptr<Paint>> kickPaintMap_;

    std::unordered_map<QString, std::shared_ptr<Paint>> twitchPaintMap_;

    std::unordered_map<QString, std::shared_ptr<Paint>> knownPaints_;

    /// Source -> IDs of its hidden paints
    std::unordered_map<QString, std::unordered_set<QString>> hiddenPaintIDs_;

    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
