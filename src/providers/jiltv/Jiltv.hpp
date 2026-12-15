// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Aliases.hpp"
#include "providers/jiltv/JiltvEmoteIndex.hpp"

#include <QDateTime>
#include <QFont>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;
class EmoteMap;
class Paint;
class Image;
using ImagePtr = std::shared_ptr<Image>;
class JiltvStream;
}  // namespace chatterino

class QNetworkAccessManager;

namespace chatterino {

/// JilTV (jiltv.app): paints and badges of chatters and the emotes of
/// channels, read from the same public API the browser extension uses.
///
/// - the cosmetics catalog (GET /v1/cosmetics/catalog) has every paint and
///   badge; it is loaded at start and every ten minutes
/// - what a chatter wears is looked up by login in batches of up to 100
///   (GET /v1/cosmetics/twitch?logins=&channel=), and kept for five
///   minutes. Answers are per channel: Supporters can wear an outfit in
///   some channels and show other personal emote presets there
/// - emotes: the global sets (GET /v1/sets/global) and each joined
///   channel's set (GET /v1/channels/twitch/{id}/bootstrap)
/// - live updates: an event stream per channel (emote changes, chatters
///   arriving with their cosmetics) and one for cosmetics and personal
///   emote changes
class Jiltv
{
public:
    static Jiltv &instance();

    /// The paint `login` wears in `channel` (its login; empty for no
    /// particular channel), or nullptr. Unknown chatters are looked up; the
    /// chat is redrawn when the answer arrives.
    std::shared_ptr<Paint> paint(const QString &login,
                                 const QString &channel = {});
    /// The badge `login` wears in `channel`, or nullptr (looked up like
    /// paint()).
    EmotePtr badge(const QString &login, const QString &channel = {});
    /// The frame (avatar decoration) `login` wears around their profile
    /// picture in `channel`, or nullptr (looked up like paint()).
    ImagePtr frame(const QString &login, const QString &channel = {});
    /// URL of the profile banner of `login` for usercards (5:2, 600×240,
    /// animated WebP), or empty (looked up like paint()). Only Supporters
    /// have one, and only once a moderator approved it. A URL rather than an
    /// Image: banners have more frames than Image keeps in memory.
    QString bannerUrl(const QString &login);
    /// URL of the own profile picture of `login` for usercards (square,
    /// 300 px, may be an animated WebP), or empty (looked up like paint()).
    /// Only Supporters have one, and only once a moderator approved it.
    QString avatarUrl(const QString &login);
    /// A name font: `base` in the font, at the size staff set for it.
    struct NameFont {
        QFont font;
        /// How far the letters move down, in pixels (negative: up), as
        /// staff set it so the font lines up with other names
        qreal shift = 0;
    };
    /// The name font `login` wears in `channel`, or nothing (no font, fonts
    /// off, a hidden hard-to-read one, or its file is still loading: the chat
    /// is laid out again once it is there). Looked up like paint(). GUI
    /// thread.
    std::optional<NameFont> nameFont(const QString &login,
                                     const QString &channel, const QFont &base);
    /// The name font `id` from the catalog, at the size staff set for it.
    /// Nothing while its file loads (asked for here) or for an unknown one.
    /// Hard-to-read fonts are not hidden. GUI thread.
    std::optional<NameFont> fontById(const QString &id, const QFont &base);
    /// A paint from the catalog, or nullptr
    std::shared_ptr<Paint> paintById(const QString &id) const;
    /// A frame from the catalog, or nullptr
    ImagePtr frameById(const QString &id) const;

    /// A frame image, decoded at 160 px: frames are shown at most about 100
    /// px, and 120 frames at 256 px would be over the decoded image limit
    static ImagePtr frameImage(const QString &url);
    /// Remembers what `login` wears and redraws when it changed. Without
    /// `frame` (or `banner`, `avatar`) it stays as it was.
    void setWorn(const QString &login, const QString &paint,
                 const QString &badge,
                 const std::optional<QString> &frame = std::nullopt,
                 const std::optional<QString> &banner = std::nullopt,
                 const std::optional<QString> &avatar = std::nullopt,
                 const std::optional<QString> &font = std::nullopt);
    /// Asks for what `login` wears in `channel` ahead of drawing it, e.g.
    /// when their message arrives.
    void prefetch(const QString &login, const QString &channel = {});

    std::optional<EmotePtr> channelEmote(const QString &roomId,
                                         EmoteNameView name) const;
    std::optional<EmotePtr> globalEmote(EmoteNameView name) const;
    /// A personal emote of `login` in `channel` (a preset can be assigned to
    /// it). Unknown chatters are looked up, so their personal emotes show
    /// from their next message on.
    std::optional<EmotePtr> personalEmote(const QString &login,
                                          EmoteNameView name,
                                          const QString &channel = {});
    /// The emotes a message of `login` can use, resolved once for the whole
    /// message (looks unknown chatters up like personalEmote()).
    JiltvEmoteScope emoteScope(const QString &login, const QString &roomId,
                               const QString &channel);
    std::shared_ptr<const EmoteMap> channelEmotes(const QString &roomId) const;
    std::shared_ptr<const EmoteMap> globalEmotes() const;
    /// The name of a channel's active JilTV emote set, empty when unknown
    QString channelSetName(const QString &roomId) const;

    /// Loads a joined channel's JilTV emotes (nothing if it doesn't use
    /// JilTV). `done` gets the number of emotes, from the GUI thread.
    /// A closed chat: drops its event stream and emotes (GUI thread).
    void unfollow(const QString &roomId);
    /// What `loadChannelEmotes` passes to `done` instead of a count
    static constexpr int NO_JILTV_EMOTES = -2;
    static constexpr int JILTV_EMOTES_FAILED = -1;
    /// Loads the emotes of the channel `roomId`. `done` gets how many there
    /// are, NO_JILTV_EMOTES if the channel doesn't use JilTV (or it is off),
    /// or JILTV_EMOTES_FAILED.
    void loadChannelEmotes(const QString &roomId,
                           std::function<void(int)> done = {});
    void loadGlobalEmotes();

    /// The personal emotes of `login` in `channel`, or nullptr when they
    /// weren't loaded
    std::shared_ptr<const EmoteMap> personalEmotes(
        const QString &login, const QString &channel = {}) const;
    /// Loads the personal emotes of `login` in `channel`. `done` runs in the
    /// GUI thread once they are there.
    void loadPersonalEmotes(const QString &login,
                            std::function<void()> done = {},
                            const QString &channel = {});
    /// Loads the cosmetics catalog. `done` gets whether that worked, in the
    /// GUI thread.
    void loadCatalog(const std::function<void(bool)> &done = {});
    /// Loads the catalog again and asks again what every cached chatter
    /// wears, once they are seen next (F5).
    void reloadCosmetics(const std::function<void(bool)> &done);

    /// Tells JilTV which JilTV channels the signed-in user is in, so other
    /// clients show their personal emotes and cosmetics there from their
    /// first message. Runs every few minutes; call it after signing in.
    void updatePresence();

    QString apiUrl() const;

    /// Developer mode (hidden): everyone in `channel` (a login) wears the
    /// draft behind a secret preview link from the JilTV studio, until it is
    /// cleared. `done` gets the draft's name, or an error, in the GUI thread.
    void setPreview(const QString &channel, const QString &link,
                    std::function<void(bool ok, const QString &text)> done);
    /// Ends the preview in `channel` (a login); false when there was none.
    bool clearPreview(const QString &channel);
    /// Ends every preview.
    void clearPreviews();
    /// Active previews: channel login and the draft's name.
    std::vector<std::pair<QString, QString>> previews() const;

private:
    /// personal emote map of `login` in `channel`; schedules a lookup when stale
    std::shared_ptr<const EmoteMap> usePersonalEmotes(const QString &login,
                                                      const QString &channel);
    Jiltv();
    ~Jiltv();

    /// Follows a channel's events (once per channel and API).
    void follow(const QString &roomId);
    void followCosmetics();
    void onChannelEvent(const QString &roomId, const QString &type,
                        const QJsonObject &data);

    struct Worn {
        QString paint;
        QString badge;
        QDateTime fetched;
        QString frame;
        /// Profile banner ID: {cdn}/banners/{id}/card.webp
        QString banner;
        /// Own profile picture ID: {cdn}/avatars/{id}/full.webp
        QString avatar;
        /// Name font ID (catalog "fonts")
        QString font;
        /// The same look in every channel (no outfits): the answer serves
        /// lookups in other channels too.
        bool uniform = false;
    };

    /// Returns the cached answer for `login` in `channel`, and queues a
    /// lookup when there is none or it is old.
    std::optional<Worn> worn(const QString &login, const QString &channel);
    void flushLookups();
    /// Stores what `login` wears under the cache key `key`; true when it
    /// changed. Guarded by mutex_ (held by the caller).
    bool storeWorn(const QString &key, const QString &paint,
                   const QString &badge, const std::optional<QString> &frame,
                   const std::optional<QString> &banner,
                   const std::optional<QString> &avatar,
                   const std::optional<QString> &font, bool &badgeChanged);
    /// Loads a font's TTF and adds it to the application's fonts.
    void loadFont(const QString &id, const QString &url);
    /// The login has outfits or presets in some channels: every channel it
    /// is cached for is asked again, past the API's cache. GUI thread.
    void refreshWorn(const QString &login);
    /// Stores an answer of /v1/chat/twitch (looks and personal emotes) for
    /// the cache keys `keys`; drops them from both pending sets.
    void storeCombined(const QStringList &keys, const QJsonObject &root,
                       bool fresh);
    void refreshPersonal(const QString &login);
    void applyCatalog(const QJsonObject &root);
    /// Points paints with day phases at the look for now; repaints the chat
    /// when one changed.
    void updatePhases();

    mutable std::mutex mutex_;
    /// Guarded by mutex_.
    std::unordered_map<QString, std::shared_ptr<Paint>> paints_;
    std::unordered_map<QString, EmotePtr> badges_;
    std::unordered_map<QString, ImagePtr> frames_;
    struct NameFontEntry {
        /// TTF file at {cdn}/fonts/{ttf}
        QString ttf;
        int weight = 400;
        bool italic = false;
        bool hard = false;
        /// Size relative to the chat font and shift in em (staff set them)
        double scale = 1;
        double offset = 0;
        /// Family the file was added as; empty until it is loaded
        QString family;
        bool loading = false;
        bool failed = false;
    };
    static NameFont makeNameFont(const NameFontEntry &entry, const QFont &base);
    void loadPreviewFont(const QString &channel,
                         const std::shared_ptr<NameFontEntry> &font,
                         const QString &url);
    std::unordered_map<QString, NameFontEntry> fonts_;
    /// A relayout for changed fonts is queued (GUI thread).
    std::atomic<bool> fontLayoutQueued_{false};
    /// Where catalog files live (from the catalog)
    QString cdn_;
    /// By "login#channel" (channel empty for none).
    std::unordered_map<QString, Worn> worn_;
    QSet<QString> pending_;
    QSet<QString> inFlight_;
    /// Pending keys to ask for past the API's cache (after a change).
    QSet<QString> fresh_;
    /// Login to a cache key whose answer is the same in every channel.
    std::unordered_map<QString, QString> wornUniform_;
    std::unordered_map<QString, QString> personalUniform_;
    /// The API answered 404 for /v1/chat/twitch (an older server): ask the
    /// separate endpoints instead.
    std::atomic<bool> combinedUnsupported_{false};
    bool flushScheduled_ = false;
    std::unordered_map<QString, std::shared_ptr<const EmoteMap>> channels_;
    std::shared_ptr<const EmoteMap> global_;
    /// The name of each channel's active set, by room ID
    std::unordered_map<QString, QString> channelSetNames_;
    struct Personal {
        std::shared_ptr<const EmoteMap> emotes;
        QDateTime fetched;
        /// The same emotes in every channel (no presets).
        bool uniform = false;
    };
    /// By "login#channel" like worn_. Guarded by mutex_.
    std::unordered_map<QString, Personal> personal_;
    QSet<QString> personalPending_;
    QSet<QString> personalInFlight_;
    QSet<QString> personalFresh_;
    bool personalFlushScheduled_ = false;
    void flushPersonalLookups();
    /// Stores personal emotes under the cache keys `keys` ("login#channel"),
    /// from a response of /v1/personal-emotes/twitch (users by login). Keys
    /// whose login is missing in it have none.
    void storePersonalEmotes(const QStringList &keys, const QJsonObject &root);

    QTimer catalogTimer_;
    QTimer presenceTimer_;
    /// Switches paints with looks by time of day (updatePhases).
    QTimer phaseTimer_;
    /// Reports being in one channel, when signed in with JilTV.
    void reportPresence(const QString &roomId);
    /// The JilTV channel ID of each channel using JilTV, by room ID.
    /// Guarded by mutex_.
    std::unordered_map<QString, QString> channelIds_;

    /// Live updates; GUI thread only. Torn down when the app quits, before
    /// the static instance itself goes away.
    QNetworkAccessManager *network_ = nullptr;
    std::unordered_map<QString, std::unique_ptr<JiltvStream>> channelStreams_;
    std::unique_ptr<JiltvStream> cosmeticsStream_;

    /// Developer previews by channel login. Guarded by mutex_. A channel
    /// can show a paint, a badge and a font at once (one link each).
    struct Preview {
        QString name;
        std::shared_ptr<Paint> paint;
        EmotePtr badge;
        std::shared_ptr<NameFontEntry> font;
        QString fontLink;
        QString fontURL;
        QByteArray fontHash;
        QSet<QString> refreshing;
        QString paintLink;
        QString badgeLink;
        /// Hash of the last answer per link: a changed draft is rebuilt.
        QByteArray paintHash;
        QByteArray badgeHash;
    };
    std::unordered_map<QString, Preview> previews_;
    // Invalidate pending replies on replacement/off, even before a preview exists.
    std::unordered_map<QString, quint64> previewGenerations_;
    quint64 nextPreviewGeneration_ = 0;
    /// True while any preview exists: paint() and badge() check it before
    /// taking the lock, so without previews they cost nothing extra.
    std::atomic<bool> previewsActive_{false};
    /// Ends the refresh timer and the flag once no preview is left. Guarded
    /// by the caller holding no lock; GUI thread.
    void previewsChanged();
    /// Asks every preview link again while previews are active, so saving
    /// in the studio shows up in chat within seconds (GUI thread).
    QTimer previewTimer_;
    /// The timer's slot is connected once (lambdas can't be unique connections).
    bool previewTimerWired_ = false;
    void fetchPreview(const QString &key, const QString &link,
                      quint64 generation,
                      std::function<void(bool, const QString &)> done);
    void refreshPreviews();
};

/// Whether JilTV emotes come first among the emote providers (setting).
bool jiltvFirst();

}  // namespace chatterino
