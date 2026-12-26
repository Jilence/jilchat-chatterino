// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/settingspages/LeafyrinoPage.hpp"

#include "Application.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/BaseWindow.hpp"
#include "widgets/dialogs/ChatBadgeCycleDialog.hpp"
#include "widgets/dialogs/ChatColorCycleDialog.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/SettingWidget.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace chatterino {

LeafyrinoPage::LeafyrinoPage(GeneralPageView &view)
{
    this->initLayout(view);
}

void LeafyrinoPage::initLayout(GeneralPageView &layout)
{
    auto &s = *getSettings();

    layout.addTitle("JilTV");
    layout.addDescription("Paints, badges and emotes from jiltv.app.");
    SettingWidget::checkbox("Enable JilTV", s.enableJiltv)
        ->addKeywords({"jiltv", "paints", "emotes", "badges"})
        ->setTooltip("Everything from JilTV. Off: no JilTV paints, badges, "
                     "frames or emotes.")
        ->addTo(layout);
    SettingWidget::checkbox("Show JilTV emotes", s.enableJiltvEmotes)
        ->addKeywords({"jiltv", "emotes"})
        ->setTooltip("Global JilTV emotes and the emotes of channels that use "
                     "JilTV.")
        ->addTo(layout);
    SettingWidget::checkbox("Prefer JilTV emotes", s.jiltvPriority)
        ->addKeywords({"jiltv", "priority", "7tv", "emotes"})
        ->setTooltip("A JilTV emote wins over 7TV, BetterTTV and FrankerFaceZ "
                     "emotes of the same name. Off: JilTV emotes come last.")
        ->addTo(layout);
    SettingWidget::checkbox("Show JilTV badges", s.showBadgesJiltv)
        ->addKeywords({"jiltv", "badges"})
        ->setTooltip("The JilTV badge a chatter wears, next to their name.")
        ->addTo(layout);
    SettingWidget::checkbox("Show JilTV frames", s.showJiltvFrames)
        ->addKeywords({"jiltv", "frames", "decorations", "avatar"})
        ->setTooltip("The frames around profile pictures in usercards.")
        ->addTo(layout);
    SettingWidget::checkbox("Show custom fonts", s.showJiltvFonts)
        ->addKeywords({"jiltv", "fonts", "font", "names"})
        ->setTooltip("Names in the JilTV font their owner picked. Off: the "
                     "normal font, paints stay.")
        ->addTo(layout);
    SettingWidget::checkbox("Hide hard-to-read fonts", s.hideHardJiltvFonts)
        ->addKeywords({"jiltv", "fonts", "font", "readable"})
        ->setTooltip("Fonts JilTV marked as hard to read show in the normal "
                     "font.")
        ->addTo(layout);
    SettingWidget::checkbox("Animate JilTV paints", s.jiltvAnimatedPaints)
        ->addKeywords({"jiltv", "paints", "animation"})
        ->setTooltip("Off: paints stand still on their first frame.")
        ->addTo(layout);
    SettingWidget::checkbox("Show JilTV paint shadows and outlines",
                            s.jiltvPaintShadows)
        ->addKeywords({"jiltv", "paints", "shadow", "outline"})
        ->setTooltip("The glow, shadows and outlines some paints have. Off: "
                     "only the paint's colors.")
        ->addTo(layout);
    SettingWidget::checkbox("Show JilTV emotes waiting for review",
                            s.jiltvShowPendingEmotes)
        ->addKeywords({"jiltv", "emotes", "pending", "review"})
        ->setTooltip("Emotes JilTV hasn't approved yet. Off: they show once "
                     "they are approved.")
        ->addTo(layout);
    SettingWidget::lineEdit("JilTV API", s.jiltvApiUrl, "https://api.jiltv.app")
        ->addKeywords({"jiltv", "api", "dev"})
        ->setTooltip("Only change this to try a local JilTV server, e.g. "
                     "http://localhost:8080.")
        ->addTo(layout);
    {
        auto redraw = [] {
            getApp()->getWindows()->invalidateChannelViewBuffers();
        };
        s.jiltvPriority.connect(redraw, false);
        s.jiltvAnimatedPaints.connect(redraw, false);
        s.jiltvPaintShadows.connect(redraw, false);
        // Fonts change the width of names: lay the chat out again.
        auto relayout = [] {
            getApp()->getWindows()->forceLayoutChannelViews();
        };
        s.showJiltvFonts.connect(relayout, false);
        s.hideHardJiltvFonts.connect(relayout, false);
    }

    // Hidden: only after /jiltv-dev (reopen the settings to see it).
    if (s.jiltvDeveloper)
    {
        layout.addTitle("JilTV Developer");
        layout.addDescription(
            "Paint, badge and font drafts from the JilTV studio: "
            "/jiltv-preview <link> in a "
            "chat shows the draft on everyone there and follows every save "
            "live. /jiltv-preview off ends it in that chat.");
        auto *active = layout.addDescription("");
        auto showActive = [active] {
            const auto list = Jiltv::instance().previews();
            if (list.empty())
            {
                active->setText("No active previews.");
                return;
            }
            QStringList lines;
            for (const auto &[channel, name] : list)
            {
                lines << QStringLiteral("#%1: %2").arg(channel, name);
            }
            active->setText(lines.join('\n'));
        };
        showActive();
        layout.addButton("Refresh list", showActive);
        layout.addButton("End all previews", [showActive] {
            Jiltv::instance().clearPreviews();
            showActive();
        });
        layout.addButton("Turn developer mode off", [showActive] {
            Jiltv::instance().clearPreviews();
            getSettings()->jiltvDeveloper = false;
            showActive();
        });
    }

    layout.addTitle("Client");
    SettingWidget::checkbox("Dock onto Twitch chat in a browser",
                            s.dockOverTwitchChat)
        ->addKeywords({"dock", "browser", "twitch", "overlay"})
        ->setTooltip("Drag the main window onto Twitch chat in a browser to "
                     "put it over that chat. It follows the browser and shows "
                     "the same channel. Drag it away to undock. Windows only.")
        ->addTo(layout);
    SettingWidget::checkbox("Smooth animations", s.smoothAnimations)
        ->addKeywords({"animation", "transition", "fade", "glide"})
        ->setTooltip("Glide between tabs and settings pages, fade windows as "
                     "they open and close, and animate splits and menus. Turn "
                     "this off if you prefer everything to switch instantly.")
        ->addTo(layout);
    SettingWidget::checkbox("Show select badge button", s.showSelectBadgeButton)
        ->addKeywords({"badge", "select", "button", "client", "picker"})
        ->setTooltip("Show the badge picker button in the chat input bar.")
        ->addTo(layout);

    layout.addTitle("YouTube");
    SettingWidget::checkbox("Highlight Super Chats",
                            s.highlightYouTubeSuperChats)
        ->addKeywords(
            {"youtube", "superchat", "super chat", "highlight", "donation"})
        ->setTooltip(
            "Show Super Chats as a colored highlighted row (per tier).")
        ->addTo(layout);
    SettingWidget::checkbox("White username in Super Chats",
                            s.youtubeSuperChatWhiteName)
        ->addKeywords(
            {"youtube", "superchat", "super chat", "username", "white", "name"})
        ->setTooltip(
            "Render the author name in white on the colored Super Chat "
            "row for readability.")
        ->addTo(layout);
    SettingWidget::checkbox("Highlight memberships && gifts",
                            s.highlightYouTubeMemberships)
        ->addKeywords(
            {"youtube", "membership", "member", "gift", "highlight", "green"})
        ->setTooltip(
            "Give new memberships, milestones and gifted memberships a "
            "green highlight.")
        ->addTo(layout);
    SettingWidget::checkbox("Color usernames by role",
                            s.colorYouTubeUsernamesByRole)
        ->addKeywords({"youtube", "username", "color", "role", "moderator",
                       "member", "owner"})
        ->setTooltip("Color only moderators, members and the owner; regular "
                     "chatters stay a neutral grey. Off = all names grey.\n"
                     "Deleted messages follow the global \"hide moderated "
                     "messages\" setting.")
        ->addTo(layout);
    SettingWidget::checkbox("Colorize usernames", s.youtubeColorizeUsernames)
        ->addKeywords(
            {"youtube", "username", "colorize", "color", "nickname", "random"})
        ->setTooltip(
            "Give each YouTube chatter a stable color based on their "
            "channel, like the Twitch colorize option. Roles still use "
            "their role color first.")
        ->addTo(layout);
    SettingWidget::checkbox("Remove @ from usernames", s.youtubeStripAtPrefix)
        ->addKeywords({"youtube", "username", "handle", "at", "prefix"})
        ->setTooltip("Hide the leading @ on YouTube handles in chat. Clicks, "
                     "mentions and the user popup still work with the full "
                     "name.")
        ->addTo(layout);
    SettingWidget::checkbox("Show @username in the split header",
                            s.youtubeSplitHeaderUseHandle)
        ->addKeywords(
            {"youtube", "split", "header", "handle", "username", "channel"})
        ->setTooltip("Show the channel @handle in the split header instead of "
                     "the display name. Hovering always shows the handle.")
        ->addTo(layout);

    layout.addTitle("Usercards");
    layout.addDescription("Choose which extra details appear on usercards.");

    SettingWidget::checkbox("Show follower count", s.showUsercardFollowerCount)
        ->addKeywords({"usercard", "follower", "count"})
        ->addTo(layout);
    SettingWidget::checkbox("Show account creation date",
                            s.showUsercardCreatedDate)
        ->addKeywords({"usercard", "created", "account", "date"})
        ->addTo(layout);
    SettingWidget::checkbox("Show last live", s.showUsercardLastLive)
        ->setTooltip("Show when the user was last live. Hover the row to see "
                     "the stream title.")
        ->addKeywords({"usercard", "last", "live", "stream"})
        ->addTo(layout);
    SettingWidget::checkbox("Show live viewer count",
                            s.showUsercardLiveViewerCount)
        ->setTooltip("When enabled, replaces the red live dot next to the "
                     "username with the live viewer count.")
        ->addKeywords({"usercard", "live", "viewer", "count", "indicator"})
        ->addTo(layout);
    SettingWidget::checkbox("Show user color", s.showUsercardColor)
        ->setTooltip("Show the user's Twitch chat color.")
        ->addKeywords({"usercard", "color", "chat"})
        ->addTo(layout);
    SettingWidget::checkbox("Show badges", s.showUsercardBadges)
        ->setTooltip("Show the user's badges below their name on the "
                     "usercard. Which kinds of badges are shown follows the "
                     "visible badges settings in General.")
        ->addKeywords({"usercard", "badges", "badge"})
        ->addTo(layout);
    SettingWidget::checkbox("Show roles button", s.showUsercardRolesButton)
        ->setTooltip("Show a button on usercards that lists where the user "
                     "is moderator, VIP, founder or artist, and who has "
                     "those roles in their channel. Looks the user up on "
                     "roles.tv.")
        ->addKeywords({"usercard", "roles", "roles.tv", "moderator", "vip"})
        ->addTo(layout);
    SettingWidget::checkbox("Show paint", s.showUsercardSevenTVPaint)
        ->setTooltip("Show the user's 7TV paint or BetterTTV username "
                     "effect on the usercard.")
        ->addKeywords({"usercard", "7tv", "seventv", "paint", "cosmetic"})
        ->addTo(layout);
    SettingWidget::checkbox("Show Twitch status", s.showUsercardStatus)
        ->setTooltip(
            "Show whether the user is Staff, Partner, Affiliate, or Regular.")
        ->addKeywords({"usercard", "status", "staff", "partner", "affiliate"})
        ->addTo(layout);
    SettingWidget::checkbox("Show chatter count", s.showUsercardChatterCount)
        ->setTooltip("Show the current chatter count when available.")
        ->addKeywords({"usercard", "chatter", "count"})
        ->addTo(layout);
    SettingWidget::checkbox("Show followage", s.showUsercardFollowage)
        ->setTooltip("Show how long the user has followed this channel. Only "
                     "available when you are the broadcaster or a moderator.")
        ->addKeywords({"usercard", "followage", "follow"})
        ->addTo(layout);
    SettingWidget::checkbox("Show follow button", s.showFollowButtonInUsercard)
        ->setTooltip("Show a follow/unfollow button on usercards. Requires "
                     "JilChat Chatterino login (Settings → JilChat Chatterino "
                     "→ Authentication).")
        ->addKeywords({"usercard", "follow", "button"})
        ->addTo(layout);
    SettingWidget::checkbox("Confirm before unfollowing from usercard",
                            s.confirmUnfollowFromUsercard)
        ->conditionallyEnabledBy(s.showFollowButtonInUsercard)
        ->setTooltip("Ask before the usercard follow button unfollows a user. "
                     "The /unfollow command still runs without a prompt.")
        ->addKeywords({"usercard", "follow", "unfollow", "confirm"})
        ->addTo(layout);
    SettingWidget::checkbox("Show gift sub gifter", s.showUsercardSubGiftGifter)
        ->setTooltip("When the user has an active gifted subscription in a "
                     "channel, show who gifted it on the usercard.")
        ->addKeywords({"usercard", "gift", "gifter", "subscription", "sub"})
        ->addTo(layout);

    layout.addTitle("Messages per second");
    SettingWidget::checkbox("Show messages-per-second (mps) overlay in splits",
                            s.showSplitMps)
        ->setTooltip("Shows a faint overlay label (e.g. \"12 mps\") with the "
                     "average number of messages per second over the "
                     "selected window.")
        ->addTo(layout);

    SettingWidget::dropdown("MPS averaging window", s.splitMpsWindow)
        ->conditionallyEnabledBy(s.showSplitMps)
        ->setTooltip("Longer windows smooth out Twitch burst delivery so the "
                     "counter does not spike and drop to zero between bursts.")
        ->addTo(layout);

    SettingWidget::dropdown("MPS overlay position", s.splitMpsCorner)
        ->conditionallyEnabledBy(s.showSplitMps)
        ->addTo(layout);

    SettingWidget::checkbox("Show 0 mps", s.showSplitMpsWhenZero)
        ->conditionallyEnabledBy(s.showSplitMps)
        ->addTo(layout);

    layout.addTitle("Events");

    SettingWidget::checkbox("Show stream change notifications in chat",
                            s.showStreamChangeMessages)
        ->setTooltip("Show a chat message when the streamer changes the title "
                     "or game, or when their shared chat session changes.")
        ->addKeywords({"title", "game", "category", "shared chat", "events",
                       "stream", "chat"})
        ->addTo(layout);

    layout.addDescription(
        "Follow notifications require JilChat Chatterino login "
        "(Settings → JilChat Chatterino → Authentication), experimental "
        "EventSub "
        "enabled under Settings → General, and an app restart after turning "
        "EventSub on.");

    SettingWidget::checkbox("Show follow notifications in chat",
                            s.showFollowEventsInChat)
        ->setTooltip(
            "Show a chat message when someone follows the channel. Only "
            "available when you are the broadcaster or a moderator.")
        ->addKeywords({"follow", "events", "eventsub", "chat", "moderator"})
        ->addTo(layout);

    layout.addTitle("Commands");
    SettingWidget::checkbox("Show command suggestions while typing",
                            s.showCommandSuggestions)
        ->setTooltip("Show a compact command suggestion strip above the "
                     "message input.")
        ->addTo(layout);

    layout.addSubtitle("Supibot commands");
    SettingWidget::checkbox("Include Supibot commands in suggestions",
                            s.includeSupibotCommands)
        ->addKeywords({"supibot", "supinic", "command", "suggestion"})
        ->setTooltip("Suggest Supibot $ commands after you type $, in "
                     "channels where Supibot is active.")
        ->addTo(layout);
    SettingWidget::checkbox("Show Supibot command aliases",
                            s.showSupibotCommandAliases)
        ->addKeywords({"supibot", "alias", "command", "suggestion"})
        ->setTooltip("Include built-in shortcuts such as $cf. Your own "
                     "aliases are suggested separately after you type $$.")
        ->conditionallyEnabledBy(s.includeSupibotCommands)
        ->addTo(layout);

    layout.addSubtitle("PotatBotat");
    SettingWidget::checkbox("Include Potat commands in suggestions",
                            s.includePotatCommands)
        ->setTooltip(
            "Suggest Potat commands after you type that channel's prefix, "
            "including custom commands that use it, when PotatBotat is "
            "joined.")
        ->addTo(layout);
    SettingWidget::checkbox("Show Potat command aliases",
                            s.showPotatCommandAliases)
        ->setTooltip("Include command shortcuts in Potat suggestions.")
        ->conditionallyEnabledBy(s.includePotatCommands)
        ->addTo(layout);
    SettingWidget::checkbox("Show Potat commands without a prefix",
                            s.showPotatUnprefixedCommands)
        ->setTooltip("Also suggest this channel's custom commands that do "
                     "not start with its prefix.")
        ->addKeywords({"potat", "custom", "prefix", "command"})
        ->conditionallyEnabledBy(s.includePotatCommands)
        ->addTo(layout);

    layout.addTitle("Chat color");
    SettingWidget::checkbox("Change my color after every message",
                            s.cycleChatColor)
        ->setTooltip("After each message you send, change your Twitch chat "
                     "color. Your color is shared by every channel, and it "
                     "changes at most once per second.")
        ->addKeywords({"color", "colour", "rainbow", "cycle", "random"})
        ->addTo(layout);
    SettingWidget::dropdown("Next color", s.chatColorCycleMode)
        ->setTooltip("In order and Random use the colors you choose below. "
                     "Rainbow goes around the color wheel and needs Turbo or "
                     "Prime.")
        ->addKeywords({"color", "colour", "rainbow", "cycle", "random"})
        ->conditionallyEnabledBy(s.cycleChatColor)
        ->addTo(layout);
    layout.addButton("Choose colors...", [this] {
        auto *dialog = new ChatColorCycleDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });

    layout.addTitle("Chat badge");
    layout.addDescription("Requires Moltorino auth "
                          "(Settings → Moltorino → Authentication).");
    SettingWidget::checkbox("Change my badge after every message",
                            s.cycleChatBadge)
        ->setTooltip("After each message you send, change your global Twitch "
                     "badge. It's shared by every channel, except ones where "
                     "you use a custom channel badge, and it changes at most "
                     "once per second.")
        ->addKeywords({"badge", "cycle", "random"})
        ->addTo(layout);
    SettingWidget::dropdown("Next badge", s.chatBadgeCycleMode)
        ->setTooltip("Both use the badges you choose below, or every badge "
                     "you have if you don't choose any.")
        ->addKeywords({"badge", "cycle", "random"})
        ->conditionallyEnabledBy(s.cycleChatBadge)
        ->addTo(layout);
    layout.addButton("Choose badges...", [this] {
        auto *dialog = new ChatBadgeCycleDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });

    layout.addTitle("Miscellaneous");
    SettingWidget::checkbox("Use message colors for tab alerts",
                            s.colorTabHighlightsByMessage)
        ->setTooltip("When a message highlights a tab, use that highlight "
                     "color for the tab alert line.")
        // Also found when searching for the option below it.
        ->addKeywords({"tab", "alert", "highlight", "color",
                       "Show a color for each unseen highlight"})
        ->addTo(layout);
    SettingWidget::checkbox("Show a color for each unseen highlight",
                            s.multiColorTabHighlights)
        ->conditionallyEnabledBy(s.colorTabHighlightsByMessage)
        ->setTooltip("With several unseen highlights in a tab, split the tab "
                     "alert line into their colors, up to five, oldest on the "
                     "left. When disabled, the line shows the newest "
                     "highlight's color.")
        ->addKeywords({"tab", "alert", "highlight", "color", "multiple",
                       "Use message colors for tab alerts"})
        ->addTo(layout);
    SettingWidget::checkbox("Fill the tab with the highlight color",
                            s.fillTabWithHighlightColor)
        ->conditionallyEnabledBy(s.colorTabHighlightsByMessage)
        ->setTooltip("When a message with a highlight color highlights a "
                     "tab, color the whole tab, not only the alert line. "
                     "This wins over the tab's own color until the tab is "
                     "seen. New messages without a highlight don't do this.")
        ->addKeywords({"tab", "alert", "highlight", "color", "fill",
                       "background", "mention"})
        ->addTo(layout);
    SettingWidget::checkbox("Show a band for each matching highlight",
                            s.multipleHighlightBands)
        ->setTooltip("When a message matches more than one highlight, keep "
                     "the first one as the background and show up to two "
                     "more as full-color bands at the left edge. This "
                     "includes highlights like channel point redemptions, "
                     "first messages and subscriptions.")
        ->addKeywords({"highlight", "multiple", "band", "color", "stripe"})
        ->addTo(layout);
    SettingWidget::checkbox("Wrap links at breaks", s.wrapLinksAtBreaks)
        ->setTooltip("Let URLs wrap at /, ?, &, #, and = instead of staying "
                     "on one line.")
        ->addKeywords({"url", "link", "wrap", "break"})
        ->addTo(layout);
    SettingWidget::checkbox("Show full date when hovering timestamps",
                            s.showTimestampDateTooltip)
        ->setTooltip("Show the full message date and time when hovering a "
                     "timestamp. Uses your message timestamp format for the "
                     "time portion.")
        ->addKeywords({"timestamp", "date", "tooltip", "hover"})
        ->addTo(layout);

    layout.addStretch();

    // Invisible element for width
    auto *inv = new BaseWidget(this);
    layout.addWidget(inv);
}

}  // namespace chatterino
