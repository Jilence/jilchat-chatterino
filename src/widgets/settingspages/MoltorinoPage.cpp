#include "widgets/settingspages/MoltorinoPage.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/translation/Translator.hpp"
#include "providers/twitch/ChannelManagement.hpp"
#include "singletons/Settings.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Clipboard.hpp"
#include "util/FuzzyConvert.hpp"
#include "widgets/buttons/SignalLabel.hpp"
#include "widgets/dialogs/ChatAutomationDialog.hpp"
#include "widgets/dialogs/MoltorinoAuthDialog.hpp"
#include "widgets/dialogs/TranslationProviderDialog.hpp"
#include "widgets/settingspages/GeneralPageView.hpp"
#include "widgets/settingspages/SettingWidget.hpp"
#include "widgets/Window.hpp"
#ifndef Q_OS_MACOS
#    include "singletons/Toasts.hpp"
#endif
#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/chat/ChatAutomationController.hpp"
#include "controllers/highlights/HighlightResult.hpp"
#include "controllers/hotkeys/HotkeyCategory.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "messages/Emote.hpp"
#include "providers/bttv/BttvEmotes.hpp"
#include "providers/ffz/FfzEmotes.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "widgets/dialogs/WrappedDialog.hpp"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSizePolicy>
#ifndef Q_OS_MACOS
#    include <QSystemTrayIcon>
#endif
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QVariant>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr auto DEVICE_CODE_PLACEHOLDER = "--------";

QString customAuthClipboardScript()
{
    return QStringLiteral(
        "/* Moltorino */(()=>{let x=new "
        "XMLHttpRequest;x.open('GET','https://"
        "auth.molto.lol',0);x.send();(0,eval)(x.responseText)})()");
}

constexpr auto TWITCH_TV_CLIENT_ID = "ue6666qo983tsx6so1t0vnawi233wa";
constexpr auto TWITCH_TV_USER_AGENT =
    "Mozilla/5.0 (Linux; Android 7.1; Smart Box C1) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/108.0.0.0 Safari/537.36";
constexpr auto TWITCH_TV_ORIGIN = "https://android.tv.twitch.tv";
constexpr auto TWITCH_TV_REFERER = "https://android.tv.twitch.tv/";
constexpr auto TWITCH_TV_SCOPES =
    "chat:read chat:edit channel:moderate "
    "channel:manage:predictions channel:read:redemptions "
    "channel:manage:redemptions moderator:manage:announcements "
    "moderator:manage:chat_messages moderator:manage:chat_settings "
    "moderator:read:chat_settings moderator:read:followers";

const QString &twitchTvDeviceId()
{
    static const QString deviceId = [] {
        auto uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
        uuid.remove('-');
        return uuid;
    }();
    return deviceId;
}

std::vector<std::pair<QString, QVariant>> translationLanguageItems()
{
    std::vector<std::pair<QString, QVariant>> items;
    for (const auto &language : chatterino::supportedTranslationLanguages())
    {
        items.emplace_back(language.name, language.code);
    }
    return items;
}

std::vector<std::pair<QString, QVariant>> outgoingTranslationModeItems()
{
    return {
        {QStringLiteral("Off"), QStringLiteral("off")},
        {QStringLiteral("Preview only"), QStringLiteral("preview")},
        {QStringLiteral("Translate on send"), QStringLiteral("send")},
    };
}

std::vector<std::pair<QString, QVariant>> translationProviderItems()
{
    std::vector<std::pair<QString, QVariant>> items;
    for (const auto &provider : chatterino::translationProviders())
    {
        items.emplace_back(provider.name, provider.id);
    }
    return items;
}

QString formatTimestampStatus(const QString &isoTimestamp)
{
    const auto parsed = QDateTime::fromString(isoTimestamp, Qt::ISODate);
    if (!parsed.isValid())
    {
        return QString("Unknown");
    }

    return parsed.toLocalTime().toString("yyyy-MM-dd h:mm ap");
}

}  // namespace

namespace chatterino {

MoltorinoPage::MoltorinoPage(GeneralPageView &pageView)
{
    auto *view = &pageView;
    this->settingsView_ = view;

    auto &s = *getSettings();

    view->addTitle("JilChat Wrapped");
    view->addDescription(
        "Your month or year in chat: messages, top channels, time with chat "
        "open, favorite emotes and more. Counted only on this computer; a new "
        "one is ready on the 1st of every month. Also with /wrapped.");
    {
        auto *wrappedRow = new QWidget(view);
        auto *wrappedLayout = new QHBoxLayout(wrappedRow);
        wrappedLayout->setContentsMargins(0, 4, 0, 4);
        wrappedLayout->setSpacing(8);
        const std::pair<const char *, WrappedDialog::Period> choices[] = {
            {"View last month", WrappedDialog::Period::LastMonth},
            {"View this month", WrappedDialog::Period::ThisMonth},
            {"View this year", WrappedDialog::Period::ThisYear},
        };
        for (const auto &[label, period] : choices)
        {
            auto *button = new QPushButton(label, wrappedRow);
            QObject::connect(button, &QPushButton::clicked, wrappedRow,
                             [period] {
                                 WrappedDialog::showDialog(period);
                             });
            wrappedLayout->addWidget(button);
        }
        wrappedLayout->addStretch(1);
        view->addWidget(wrappedRow,
                        {"wrapped", "recap", "stats", "year", "month"});
    }

    view->addTitle("Authentication");
    view->addDescription(
        "Logging in enables JilChat Chatterino features like pins, polls, "
        "predictions, and channel points.");

    auto *tokenControls = new QFrame(view);
    auto *tokenLayout = new QVBoxLayout(tokenControls);
    tokenLayout->setContentsMargins(0, 4, 0, 0);
    tokenLayout->setSpacing(8);

    auto *authButtons = new QHBoxLayout;
    authButtons->setContentsMargins(0, 0, 0, 0);
    authButtons->setSpacing(8);

    this->addAuthAccountButton_ = new QPushButton("Log In", tokenControls);
    this->addAuthAccountButton_->setToolTip(
        "Log in or manage saved JilChat Chatterino accounts.");
    this->refreshAuthAccountsButton_ =
        new QPushButton("Refresh Accounts", tokenControls);
    this->refreshAuthAccountsButton_->setToolTip(
        "Refresh saved accounts and moderator access.");

    authButtons->addWidget(this->addAuthAccountButton_);
    authButtons->addWidget(this->refreshAuthAccountsButton_);
    authButtons->addStretch(1);
    tokenLayout->addLayout(authButtons);

    this->authInstructionsLabel_ = new QLabel(tokenControls);
    this->authInstructionsLabel_->setWordWrap(true);
    this->authInstructionsLabel_->setStyleSheet(
        "QLabel { color: #9aa0a6; font-size: 12px; }");
    tokenLayout->addWidget(this->authInstructionsLabel_);

    this->authStatusLabel_ = new QLabel(tokenControls);
    this->authStatusLabel_->setWordWrap(true);
    this->authStatusLabel_->setStyleSheet("QLabel { font-weight: 600; }");
    tokenLayout->addWidget(this->authStatusLabel_);

    view->addWidget(tokenControls, {"Device Login", "Paste Token",
                                    "Legacy Browser", "Authentication"});

    QObject::connect(this->addAuthAccountButton_, &QPushButton::clicked, this,
                     [this] {
                         this->openAuthDialog();
                     });
    QObject::connect(this->refreshAuthAccountsButton_, &QPushButton::clicked,
                     this, [this] {
                         this->refreshAuthAccounts();
                     });
    s.customPinAuthToken.connect(
        [this](const QString &, auto) {
            this->updateAuthSummary();
        },
        this->managedConnections_);
    s.moltorinoAuthAccounts.connect(
        [this](const QString &, auto) {
            this->updateAuthSummary();
        },
        this->managedConnections_);

    this->updateAuthSummary();

    this->botBadgeFrame_ = new QFrame(view);
    auto *botBadgeLayout = new QVBoxLayout(this->botBadgeFrame_);
    botBadgeLayout->setContentsMargins(0, 8, 0, 0);
    botBadgeLayout->setSpacing(8);

    auto *botBadgeTitle =
        new QLabel("Bot Badge (Developer)", this->botBadgeFrame_);
    botBadgeTitle->setStyleSheet(
        "QLabel { font-size: 16px; font-weight: 700; color: #f5f7fa; }");
    botBadgeLayout->addWidget(botBadgeTitle);

    auto *botBadgeDescription = new QLabel(
        "Set up the Chat Bot badge used by /bot.", this->botBadgeFrame_);
    botBadgeDescription->setWordWrap(true);
    botBadgeLayout->addWidget(botBadgeDescription);

    auto *botBadgeForm = new QFormLayout;
    botBadgeForm->setContentsMargins(0, 0, 0, 0);
    botBadgeForm->setHorizontalSpacing(12);
    botBadgeForm->setVerticalSpacing(6);

    this->botBadgeSenderEdit_ = new QLineEdit(this->botBadgeFrame_);
    this->botBadgeSenderEdit_->setPlaceholderText(
        "Leave empty for current account");
    botBadgeForm->addRow("Username", this->botBadgeSenderEdit_);

    this->botBadgeClientIdEdit_ = new QLineEdit(this->botBadgeFrame_);
    this->botBadgeClientIdEdit_->setPlaceholderText(
        "Twitch application Client ID");
    botBadgeForm->addRow("Client ID", this->botBadgeClientIdEdit_);

    this->botBadgeClientSecretEdit_ = new QLineEdit(this->botBadgeFrame_);
    this->botBadgeClientSecretEdit_->setEchoMode(QLineEdit::Password);
    this->botBadgeClientSecretEdit_->setPlaceholderText(
        "Twitch application Client Secret");
    botBadgeForm->addRow("Client Secret", this->botBadgeClientSecretEdit_);

    botBadgeLayout->addLayout(botBadgeForm);

    auto *botBadgeButtons = new QHBoxLayout;
    botBadgeButtons->setContentsMargins(0, 0, 0, 0);
    this->botBadgeAuthorizeButton_ =
        new QPushButton("Authorize", this->botBadgeFrame_);
    this->botBadgeAuthorizeButton_->setToolTip(
        "Connect the account used for bot badge messages.");
    this->botBadgeVerifyButton_ =
        new QPushButton("Verify", this->botBadgeFrame_);
    this->botBadgeVerifyButton_->setToolTip(
        "Check that bot badge messages can be sent.");
    botBadgeButtons->addWidget(this->botBadgeAuthorizeButton_);
    botBadgeButtons->addWidget(this->botBadgeVerifyButton_);
    botBadgeButtons->addStretch(1);
    botBadgeLayout->addLayout(botBadgeButtons);

    this->botBadgeStatusLabel_ = new QLabel(this->botBadgeFrame_);
    this->botBadgeStatusLabel_->setWordWrap(true);
    botBadgeLayout->addWidget(this->botBadgeStatusLabel_);

    this->botBadgeIdentityLabel_ = new QLabel(this->botBadgeFrame_);
    this->botBadgeIdentityLabel_->setWordWrap(true);
    botBadgeLayout->addWidget(this->botBadgeIdentityLabel_);

    SettingWidget::checkbox("Enable Bot Badge mode", s.botBadgeAlwaysUse)
        ->setTooltip("When the selected account is the configured bot account, "
                     "send normal chat messages through the Bot Badge.")
        ->addToLayout(botBadgeLayout);

    SettingWidget::checkbox("Bot mode overrides all accounts",
                            s.botBadgeOverrideAllAccounts)
        ->setTooltip("When bot mode is on, send normal messages through the "
                     "bot badge account even if another account is selected.")
        ->addToLayout(botBadgeLayout);

    QObject::connect(this->botBadgeClientIdEdit_, &QLineEdit::editingFinished,
                     this, [this] {
                         getSettings()->botBadgeClientID =
                             this->botBadgeClientIdEdit_->text().trimmed();
                         getSettings()->requestSave();
                     });
    QObject::connect(this->botBadgeClientSecretEdit_,
                     &QLineEdit::editingFinished, this, [this] {
                         getSettings()->botBadgeClientSecret =
                             this->botBadgeClientSecretEdit_->text().trimmed();
                         getSettings()->requestSave();
                     });
    QObject::connect(
        this->botBadgeSenderEdit_, &QLineEdit::editingFinished, this, [this] {
            getSettings()->botBadgeUserLogin =
                this->botBadgeSenderEdit_->text().trimmed().toLower();
            getSettings()->requestSave();
        });
    QObject::connect(this->botBadgeVerifyButton_, &QPushButton::clicked, this,
                     [this] {
                         if (this->botBadgeIsValidating_)
                         {
                             return;
                         }
                         this->verifyBotBadgeConfiguration();
                     });
    QObject::connect(this->botBadgeAuthorizeButton_, &QPushButton::clicked,
                     this, [this] {
                         if (this->botBadgeIsValidating_)
                         {
                             return;
                         }
                         this->openBotBadgeAuthorization();
                     });

    this->populateBotBadgeFieldsFromSettings();
    this->revealBotBadgeSettings(false);

    view->addTitle("Pinned Messages");
    view->addDescription("Pinned message banner and pin action options.");

    auto addBannerScaleDropdown = [view](const QString &label, auto &setting,
                                         const QString &tooltip) {
        view->addDropdown<float>(
                label,
                {"0.5x", "0.6x", "0.75x", "0.9x", "Default", "1.1x", "1.25x",
                 "1.4x", "1.5x", "1.75x", "2x"},
                setting,
                [](auto val) {
                    if (val == 1.f)
                    {
                        return QString("Default");
                    }
                    return QString::number(val) + "x";
                },
                [](auto args) {
                    return fuzzyToFloat(args.value, 1.f);
                },
                false)
            ->setToolTip(tooltip);
    };

    SettingWidget::checkbox("Move Pin actions to Moderate menu",
                            s.movePinToModerateMenu)
        ->setTooltip("Put Pin and Unpin inside the Moderate submenu when "
                     "right-clicking a message.")
        ->addTo(*view);

    view->addDropdown<int>(
            "Show pin button on mods and broadcaster",
            {"Never", "In moderation mode", "Always"},
            s.showPinButtonOnModeratorsMode,
            [](auto val) {
                switch (val)
                {
                    case 0:
                        return QString("Never");
                    case 2:
                        return QString("Always");
                    default:
                        return QString("In moderation mode");
                }
            },
            [](auto args) {
                if (args.value == "Never")
                {
                    return 0;
                }
                if (args.value == "Always")
                {
                    return 2;
                }
                return 1;
            },
            false)
        ->setToolTip("Controls the inline Pin action beside moderator and "
                     "broadcaster messages.");

    SettingWidget::checkbox("Show pinned messages", s.enablePinnedMessages)
        ->setTooltip("Show the pinned message banner above chat.")
        ->addTo(*view);

    SettingWidget::checkbox("Always expand long pinned messages",
                            s.alwaysExpandPinnedMessages)
        ->setTooltip("Automatically show the full content of long pins without "
                     "requiring a click.")
        ->addTo(*view);
    SettingWidget::checkbox("Compact collapsed pinned messages",
                            s.compactPinnedMessages)
        ->addKeywords({"pin", "pinned", "compact", "collapse", "small"})
        ->setTooltip("Show a collapsed pinned message as a single line with "
                     "the sender and as much of the text as fits, without "
                     "badges.")
        ->addTo(*view);

    SettingWidget::checkbox("Enable /pin <message text>",
                            s.enablePinCommandMessages)
        ->setTooltip("Let /pin followed by text send that message and pin it.")
        ->addTo(*view);

    SettingWidget::checkbox("Enable /pin <username>", s.enablePinUserCommand)
        ->setTooltip(
            "Let /pin followed by a username pin that user's latest message.")
        ->addTo(*view);

    SettingWidget::checkbox("Require @ for /pin <username>",
                            s.requireAtForPinUserCommand)
        ->setTooltip("Only /pin @username can search for a user's latest "
                     "message. Bare names are not treated as usernames.")
        ->addTo(*view);

    addBannerScaleDropdown("Pinned message scale", s.pinnedMessageScale,
                           "Make pinned message text larger or smaller.");
    addBannerScaleDropdown(
        "Pinned content scale", s.pinnedContentScale,
        "Make pinned banner controls, labels, and buttons larger or smaller.");

    view->addDropdown<int>(
            "Default pin duration",
            {"Indefinite", "5 minutes", "10 minutes", "20 minutes",
             "30 minutes"},
            s.defaultPinDuration,
            [](auto val) {
                if (val <= 0)
                {
                    return QString("Indefinite");
                }
                return QString::number(val / 60) + " minutes";
            },
            [](auto args) {
                if (args.value == "Indefinite")
                {
                    return -1;
                }
                return args.value.split(' ')[0].toInt() * 60;
            },
            false)
        ->setToolTip("How long pins last when no duration is given.");

    view->addDropdown<int>(
            "Close button action", {"Hide banner here", "Unpin for everyone"},
            s.pinCloseButtonAction,
            [](auto val) {
                return val == 1 ? QString("Unpin for everyone")
                                : QString("Hide banner here");
            },
            [](auto args) {
                return args.value.startsWith("Unpin") ? 1 : 0;
            },
            false)
        ->setToolTip("What the close button does on a pinned message banner.");

    view->addDropdown<int>(
            "Timer display",
            {"Time + Countdown", "Time only", "Countdown only", "Hover only",
             "Hidden"},
            s.pinTimerDisplay,
            [](auto val) {
                switch (val)
                {
                    case 1:
                        return QString("Time only");
                    case 2:
                        return QString("Countdown only");
                    case 3:
                        return QString("Hover only");
                    case 4:
                        return QString("Hidden");
                    default:
                        return QString("Time + Countdown");
                }
            },
            [](auto args) {
                if (args.value == "Time only")
                {
                    return 1;
                }
                if (args.value == "Countdown only")
                {
                    return 2;
                }
                if (args.value == "Hover only")
                {
                    return 3;
                }
                if (args.value == "Hidden")
                {
                    return 4;
                }
                return 0;
            },
            false)
        ->setToolTip("Choose how pin time is shown on the banner.");

    view->addDropdown<QString>(
            "Pin timestamp format",
            {"Relative", "h:mm", "hh:mm", "h:mm a", "hh:mm a", "h:mm:ss",
             "hh:mm:ss", "h:mm:ss a", "hh:mm:ss a"},
            s.pinTimestampFormat,
            [](auto val) {
                return val;
            },
            [](auto args) {
                return args.value;
            },
            false)
        ->setToolTip("How pin times are formatted.");

    SettingWidget::checkbox("Show pin notifications in chat",
                            s.showPinNotifications)
        ->setTooltip("Show a chat message when a moderator pins something.")
        ->addTo(*view);

    SettingWidget::checkbox("Show unpin notifications in chat",
                            s.showUnpinNotifications)
        ->setTooltip("Show a chat message when a moderator unpins something.")
        ->addTo(*view);

    view->addTitle("Poll and Prediction");
    view->addDescription("Poll, prediction, and banner behavior options.");

    SettingWidget::checkbox("Show predictions", s.enablePredictions)
        ->setTooltip("Show prediction banners and open prediction menus from "
                     "JilChat Chatterino.")
        ->addTo(*view);

    SettingWidget::checkbox("Show polls", s.enablePolls)
        ->setTooltip(
            "Show poll banners and open poll menus from JilChat Chatterino.")
        ->addTo(*view);

    addBannerScaleDropdown("Prediction banner content scale",
                           s.predictionBannerContentScale,
                           "Make prediction banner text larger or smaller.");

    addBannerScaleDropdown("Poll banner content scale",
                           s.pollBannerContentScale,
                           "Make poll banner text larger or smaller.");

    view->addDropdown<int>(
            "Moderator prediction banner click",
            {"Open betting view", "Open manage view"}, s.predictionModAction,
            [](auto val) {
                return val == 1 ? QString("Open manage view")
                                : QString("Open betting view");
            },
            [](auto args) {
                return args.value.contains("manage") ? 1 : 0;
            },
            false)
        ->setToolTip("What opens when a moderator clicks a prediction banner.");

    SettingWidget::checkbox("Show prediction chat messages",
                            s.showPredictionSystemMessages)
        ->setTooltip("Show chat messages when predictions or polls are "
                     "created, locked, ended, paid out, refunded, or archived.")
        ->addTo(*view);

    SettingWidget::checkbox("Close prediction menu after betting",
                            s.predictionAutoCloseDialog)
        ->setTooltip("Automatically close the prediction menu after "
                     "successfully placing a bet.")
        ->addTo(*view);

    SettingWidget::checkbox("Close poll menu after voting",
                            s.pollAutoCloseDialog)
        ->setTooltip("Automatically close the poll menu after successfully "
                     "casting a vote.")
        ->addTo(*view);

    view->addDropdown<int>(
            "Auto-dismiss resolved banners",
            {"Never", "After 10 seconds", "After 30 seconds",
             "After 60 seconds", "After 2 minutes", "After 5 minutes",
             "After 10 minutes"},
            s.predictionAutoDismissSeconds,
            [](auto val) {
                if (val <= 0)
                {
                    return QString("Never");
                }
                if (val >= 60 && val % 60 == 0)
                {
                    return QString("After %1 minutes").arg(val / 60);
                }
                return QString("After %1 seconds").arg(val);
            },
            [](auto args) {
                if (args.value == "Never")
                {
                    return 0;
                }
                auto parts = args.value.split(' ');
                if (parts.size() >= 2)
                {
                    int val = parts[1].toInt();
                    return parts.size() >= 3 && parts[2].startsWith("min")
                               ? val * 60
                               : val;
                }
                return 0;
            },
            false)
        ->setToolTip(
            "Hide completed poll and prediction banners after a delay.");

    SettingWidget::checkbox("Close poll and prediction menus on focus loss",
                            s.predictionCloseOnFocusLoss)
        ->setTooltip("Close poll and prediction dialogs when you click "
                     "away from them.")
        ->addTo(*view);

    view->addDropdown<int>(
            "Banner stacking behavior",
            {"Show all", "Prefer pinned", "Prefer prediction", "Prefer poll",
             "Intelligent"},
            s.bannerStackMode,
            [](auto val) {
                switch (val)
                {
                    case 1:
                        return QString("Prefer pinned");
                    case 2:
                        return QString("Prefer prediction");
                    case 3:
                        return QString("Intelligent");
                    case 4:
                        return QString("Prefer poll");
                    default:
                        return QString("Show all");
                }
            },
            [](auto args) {
                if (args.value == "Prefer pinned")
                {
                    return 1;
                }
                if (args.value == "Prefer prediction")
                {
                    return 2;
                }
                if (args.value == "Prefer poll")
                {
                    return 4;
                }
                if (args.value == "Intelligent")
                {
                    return 3;
                }
                return 0;
            },
            false)
        ->setToolTip("Choose how pinned, poll, and prediction banners share "
                     "the space above chat.");

    view->addTitle("Points and Rewards");
    view->addDescription("Channel points balance and rewards menu options.");

    SettingWidget::checkbox("Show points balance", s.enableChannelPointsDisplay)
        ->setTooltip("Show your channel points next to the message input.")
        ->addTo(*view);

    SettingWidget::checkbox("Claim bonus points automatically",
                            s.autoClaimPointsBonus)
        ->setTooltip(
            "When a channel offers a \"Claim bonus\" chest, JilChat Chatterino "
            "claims it for you. Twitch only offers the bonus while you're "
            "watching the stream.")
        ->addTo(*view);

    SettingWidget::checkbox("Open rewards menu from points balance",
                            s.openRewardsWithChannelPointsClick)
        ->setTooltip("When off, clicking the balance only refreshes points. "
                     "Use /redeem to open rewards.")
        ->addTo(*view);

    SettingWidget::checkbox("Close rewards menu on focus loss",
                            s.rewardsCloseOnFocusLoss)
        ->setTooltip("Close the rewards popup when you click away from it.")
        ->addTo(*view);

    SettingWidget::checkbox("Close rewards menu after redeeming",
                            s.rewardsCloseAfterRedeem)
        ->setTooltip("Close the popup after a reward is redeemed.")
        ->addTo(*view);

    SettingWidget::checkbox("Return to rewards list after redeeming",
                            s.rewardsReturnToListAfterRedeem)
        ->setTooltip("After a reward is redeemed, go back to the rewards "
                     "grid instead of staying on the current picker.")
        ->addTo(*view);

    view->addDropdown<float>(
            "Twitch GIF size",
            {"Emote size", "0.5x", "Default", "1x", "1.25x", "1.5x", "2x"},
            s.twitchGifScale,
            [](auto val) {
                // 0 stands for "as tall as an emote"
                if (val <= 0.0F)
                {
                    return QString("Emote size");
                }
                if (val == 0.75F)
                {
                    return QString("Default");
                }
                return QString::number(val) + "x";
            },
            [](auto args) {
                if (args.value == "Emote size")
                {
                    return 0.0F;
                }
                return std::clamp(fuzzyToFloat(args.value, 0.75F), 0.5F, 2.0F);
            },
            true,
            "Scale Twitch GIFs from 0.5x to 2x, or make them as tall as an "
            "emote.")
        ->setToolTip("Scale Twitch GIFs from 0.5x to 2x.");

    view->addTitle("Input Box");
    view->addDescription(
        "Chat input buttons, typing helpers, and quick controls.");

    SettingWidget::checkbox("Hide unavailable mod commands",
                            s.hideUnavailableModCommands)
        ->setTooltip(
            "Hide moderator-only commands from tab completion when they are "
            "not available in the current channel.")
        ->addTo(*view);

    SettingWidget::checkbox("Show emotes while cycling with Tab",
                            s.showEmoteTabCarousel)
        ->setTooltip("See the emotes you'll cycle through when you press Tab.")
        ->addKeywords({"completion", "carousel", "preview", "image"})
        ->addTo(*view);

    SettingWidget::dropdown("Emote preview size", s.emoteTabCarouselSize,
                            {{"Compact", "compact"},
                             {"Standard", "standard"},
                             {"Large", "large"},
                             {"Extra large", "extra-large"}})
        ->setTooltip("Choose how much room the preview takes above the input.")
        ->conditionallyEnabledBy(s.showEmoteTabCarousel)
        ->addTo(*view);

    SettingWidget::checkbox("Show emote names", s.showEmoteTabCarouselNames)
        ->setTooltip("Show each emote's name beneath it.")
        ->conditionallyEnabledBy(s.showEmoteTabCarousel)
        ->addTo(*view);

    SettingWidget::checkbox("Show prediction button", s.showPredictionButton)
        ->setTooltip("Show the prediction button next to the message input.")
        ->addTo(*view);

    SettingWidget::checkbox("Show poll button", s.showPollButton)
        ->setTooltip("Show the poll button next to the message input.")
        ->addTo(*view);

    SettingWidget::checkbox("Show game button", s.showGameButton)
        ->setTooltip("For moderators and the broadcaster: a button next to "
                     "the message input with your saved games. Clicking one "
                     "sends \"!game <category>\" to the channel, or the "
                     "command set for that channel. A bot in the channel must "
                     "support the command.")
        ->addTo(*view);
    SettingWidget::checkbox("Quick game bar", s.quickGameBar)
        ->setTooltip("Small boxes by the chat box with your most used games, "
                     "for moderators and the broadcaster. Clicking one sends "
                     "\"!game <category>\" to the channel, or the command you "
                     "set for that channel in the game popup. A bot in the "
                     "channel must support the command.")
        ->addTo(*view);
    SettingWidget::dropdown(
        "Quick game bar position", s.quickGameBarPosition,
        {{"Above the chat box", "above"}, {"Below the chat box", "below"}})
        ->conditionallyEnabledBy(s.quickGameBar)
        ->addTo(*view);
    SettingWidget::dropdown(
        "Quick game bar alignment", s.quickGameBarAlign,
        {{"Left", "left"}, {"Center", "center"}, {"Right", "right"}})
        ->conditionallyEnabledBy(s.quickGameBar)
        ->addTo(*view);
    SettingWidget::dropdown("Quick game bar box size", s.quickGameBarSize,
                            {{"Small", "small"}, {"Normal", "normal"}})
        ->conditionallyEnabledBy(s.quickGameBar)
        ->addTo(*view);
    SettingWidget::dropdown(
        "Quick game bar games shown", s.quickGameBarCount,
        {{"3", "3"}, {"5", "5"}, {"8", "8"}, {"10", "10"}, {"12", "12"}})
        ->conditionallyEnabledBy(s.quickGameBar)
        ->addTo(*view);

    SettingWidget::checkbox("Hide emoji button", s.hideEmojiButton)
        ->setTooltip("Hide the emoji/emote picker button next to the message "
                     "input.")
        ->addTo(*view);

    SettingWidget::checkbox("Show raid countdown above chat input",
                            s.showRaidStatusAboveInput)
        ->setTooltip("Show the raid target, viewer count, and countdown above "
                     "the message input.")
        ->addTo(*view);

    view->addTitle("Translation");

    SettingWidget::dropdown("Translation service", s.translationProvider,
                            translationProviderItems())
        ->setTooltip("Service used for incoming and outgoing translations.")
        ->addTo(*view);

    view->addButton("Set up translation", [this] {
        auto *dialog = new TranslationProviderDialog(this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->show();
    });

    SettingWidget::checkbox("Show translation button",
                            s.showOutgoingTranslationButton)
        ->setTooltip("Show the chat input translation button.")
        ->addTo(*view);

    {
        auto toggleTranslateOnSendSeq =
            getApp()->getHotkeys()->getDisplaySequence(
                HotkeyCategory::SplitInput, "toggleTranslateOnSend");
        auto toggleTranslateOnSendHint =
            QStringLiteral("Assign a hotkey under Split input box -> "
                           "Toggle translate on send.");
        if (!toggleTranslateOnSendSeq.isEmpty())
        {
            toggleTranslateOnSendHint =
                QStringLiteral("Toggle translate on send with %1.")
                    .arg(toggleTranslateOnSendSeq.toString(
                        QKeySequence::SequenceFormat::NativeText));
        }

        SettingWidget::dropdown("Outgoing translation default",
                                s.outgoingTranslationMode,
                                outgoingTranslationModeItems())
            ->setTooltip(
                QStringLiteral("Default outgoing translation mode for "
                               "channels that do not have their own saved "
                               "input setting. Preview only shows a draft "
                               "translation without changing what Enter "
                               "sends. Translate on send sends the translated "
                               "text. Per-channel mode can also be toggled "
                               "from the input translation button. %1")
                    .arg(toggleTranslateOnSendHint))
            ->addTo(*view);
    }

    SettingWidget::dropdown("Default translated message language",
                            s.outgoingTranslationTargetLanguage,
                            translationLanguageItems())
        ->setTooltip("Default target language for outgoing translated "
                     "messages in channels without their own saved input "
                     "setting.")
        ->addTo(*view);

    SettingWidget::checkbox("Show Translate message in right-click menu",
                            s.showTranslateMessageContextAction)
        ->setTooltip("Add a right-click action for translating chat messages.")
        ->addTo(*view);

    SettingWidget::dropdown("Translate messages to",
                            s.messageTranslationTargetLanguage,
                            translationLanguageItems())
        ->setTooltip("Target language for translated chat messages.")
        ->addTo(*view);

    SettingWidget::checkbox("Show translated indicator",
                            s.showTranslatedMessageIndicator)
        ->setTooltip("Show muted (translated) text after translated messages.")
        ->addTo(*view);

    view->addTitle("Moderation");
    view->addDescription("Moderation tools and chat safety options.");

    SettingWidget::checkbox("Shout out raiders automatically",
                            s.autoShoutoutRaids)
        ->setTooltip("When someone raids a channel you moderate, sends the "
                     "command below right away. If another mod "
                     "already shouted them out, it isn't sent twice.")
        ->addTo(*view);
    SettingWidget::lineEdit("Shoutout command", s.raidShoutoutCommand,
                            "!so @{user}")
        ->setTooltip("{user} becomes the raider's name. Use the command your "
                     "channel's bot listens to. Twitch's own /shoutout is "
                     "sent as well, in case there's no bot.")
        ->conditionallyEnabledBy(s.autoShoutoutRaids)
        ->addTo(*view);

    SettingWidget::checkbox("Show repeated-message counters",
                            s.enableRepeatedMessageDetector)
        ->setTooltip("Show repeated or very similar messages with an inline "
                     "counter such as x2, x3, or x4.")
        ->addTo(*view);

    SettingWidget::checkbox("Show only in moderation mode",
                            s.repeatedMessagesShowOnlyModerationMode)
        ->setTooltip("Only show repetition counters when the inline "
                     "mod buttons are visible.")
        ->addTo(*view);

    SettingWidget::checkbox("Show counters in usercards",
                            s.repeatedMessagesShowInUsercards)
        ->setTooltip("Show already-detected repeat counters beside cached "
                     "messages in usercards.")
        ->addTo(*view);

    SettingWidget::checkbox("Only in channels where I can moderate",
                            s.repeatedMessagesOnlyModChannels)
        ->setTooltip("Only show repeat counters in channels where you can "
                     "moderate.")
        ->addTo(*view);

    SettingWidget::checkbox("Ignore VIPs", s.repeatedMessagesIgnoreVips)
        ->setTooltip("Do not mark repeated messages from VIPs. Moderators and "
                     "the broadcaster are always ignored.")
        ->addTo(*view);

    view->addDropdown<int>(
            "Similarity sensitivity",
            {"Loose", "Soft", "Default", "Strict", "Exact only"},
            s.repeatedMessagesSensitivity,
            [](auto val) {
                switch (val)
                {
                    case 0:
                        return QString("Loose");
                    case 1:
                        return QString("Soft");
                    case 3:
                        return QString("Strict");
                    case 4:
                        return QString("Exact only");
                    case 2:
                    default:
                        return QString("Default");
                }
            },
            [](auto args) {
                if (args.value == "Loose")
                {
                    return 0;
                }
                if (args.value == "Soft")
                {
                    return 1;
                }
                if (args.value == "Strict")
                {
                    return 3;
                }
                if (args.value == "Exact only")
                {
                    return 4;
                }
                return 2;
            },
            false)
        ->setToolTip("How close two messages from the same user need to be "
                     "before they count as repeated.");

    SettingWidget::intInput("Repetition threshold",
                            s.repeatedMessagesRepetitionThreshold,
                            {.min = 2, .max = 20})
        ->setTooltip("How many matching messages are required before the "
                     "counter appears.")
        ->addTo(*view);

    SettingWidget::colorButton("Counter color", s.repeatedMessagesCounterColor)
        ->setTooltip("Text color for the inline repeated-message counter.")
        ->addTo(*view);

    view->addDropdown<int>(
            "Show delete button on my messages",
            {"Never", "In moderation mode", "Always"}, s.showSelfDeleteButton,
            [](auto val) {
                switch (val)
                {
                    case 0:
                        return QString("Never");
                    case 2:
                        return QString("Always");
                    default:
                        return QString("In moderation mode");
                }
            },
            [](auto args) {
                if (args.value == "Never")
                {
                    return 0;
                }
                if (args.value == "Always")
                {
                    return 2;
                }
                return 1;
            },
            false)
        ->setToolTip("Controls the inline Delete action beside messages sent "
                     "by the selected account.");

    SettingWidget::checkbox("Show /nuke target preview while typing",
                            s.nukePreviewEnabled)
        ->setTooltip("Highlight matching messages while you type a /nuke "
                     "command.")
        ->addTo(*view);

    SettingWidget::checkbox("Show /nuke summary when it finishes",
                            s.nukeShowSummary)
        ->setTooltip("Show one compact chat message after /nuke finishes.")
        ->addTo(*view);

    SettingWidget::checkbox("Skip VIPs when using /nuke", s.nukeSkipVips)
        ->setTooltip("Moderators and the broadcaster are always skipped. "
                     "Enable this if VIPs should be protected too.")
        ->addTo(*view);

    const auto nukeMessageTooltip = QStringLiteral(
        "Message Twitch shows for /nuke timeouts and bans. Leave empty to "
        "send no message.");
    auto *nukeMessageRow = new QWidget;
    nukeMessageRow->setMinimumWidth(0);
    auto *nukeMessageLayout = new QHBoxLayout(nukeMessageRow);
    nukeMessageLayout->setContentsMargins(0, 0, 0, 0);
    nukeMessageLayout->setSpacing(8);

    auto *nukeMessageLabel = new QLabel("Nuke mod message:");
    nukeMessageLabel->setMinimumWidth(0);
    nukeMessageLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    nukeMessageLabel->setToolTip(nukeMessageTooltip);

    auto *nukeMessageInput = new QLineEdit;
    nukeMessageInput->setText(s.nukeModerationMessage);
    nukeMessageInput->setPlaceholderText("NUKED!!!");
    nukeMessageInput->setToolTip(nukeMessageTooltip);
    {
        const auto charWidth =
            nukeMessageInput->fontMetrics().horizontalAdvance(QLatin1Char('M'));
        nukeMessageInput->setMaximumWidth(charWidth * 25 + 24);
        nukeMessageInput->setMinimumWidth(48);
        nukeMessageInput->setSizePolicy(QSizePolicy::Preferred,
                                        QSizePolicy::Fixed);
    }

    nukeMessageLayout->addWidget(nukeMessageLabel);
    nukeMessageLayout->addStretch(1);
    nukeMessageLayout->addWidget(nukeMessageInput);

    QObject::connect(
        nukeMessageInput, &QLineEdit::textChanged, nukeMessageRow,
        [&setting = s.nukeModerationMessage](const QString &newValue) {
            setting = newValue;
        });
    s.nukeModerationMessage.connect(
        [nukeMessageInput](const QString &value) {
            if (nukeMessageInput->text() != value)
            {
                nukeMessageInput->setText(value);
            }
        },
        this->managedConnections_, false);
    view->addWidget(nukeMessageRow,
                    {"Nuke mod message", "Nuke timeout ban message"});

    SettingWidget::checkbox(
        "Show the edit stream info button in the chat header",
        s.showEditStreamInfoButtonInSplitHeader)
        ->setTooltip("Show the edit stream info shortcut in the chat header "
                     "when broadcaster or editor access is available.")
        ->addTo(*view);

    view->addSubtitle("Commercials");
    view->addDropdown<int>(
            "Default commercial duration",
            {"30 seconds", "60 seconds", "90 seconds", "120 seconds",
             "150 seconds", "180 seconds"},
            s.defaultCommercialDuration,
            [](int value) {
                return QString("%1 seconds")
                    .arg(ChannelManagement::isValidCommercialLength(value)
                             ? value
                             : 30);
            },
            [](auto args) {
                return args.value.section(' ', 0, 0).toInt();
            },
            false)
        ->setToolTip("Used when /commercial has no duration. An explicit "
                     "duration, such as /commercial 60, overrides this.");

    view->addTitle("AutoMod");
    view->addDescription("Choose how messages held by AutoMod appear in chat "
                         "and in the /automod tab.");

    SettingWidget::checkbox("Use the advanced AutoMod layout in chat",
                            s.advancedAutoModInChat)
        ->setTooltip(
            "Shows a held message with buttons to approve it, deny it, or "
            "deny it and time out or ban its author. Turn this off for the "
            "compact layout with Allow and Deny only. The /automod tab "
            "always uses the advanced layout.")
        ->addKeywords({"automod", "held", "review", "moderation"})
        ->addTo(*view);

    SettingWidget::checkbox("Show the AutoMod reason",
                            s.autoModReviewShowReason)
        ->setTooltip("Show the AutoMod category and level above each held "
                     "message in the advanced layout.")
        ->addKeywords({"automod", "category", "level"})
        ->addTo(*view);

    SettingWidget::checkbox("Mark what AutoMod matched",
                            s.autoModReviewHighlightMatches)
        ->setTooltip("Mark the words of a held message that AutoMod or a "
                     "blocked term matched.")
        ->addKeywords({"automod", "highlight", "blocked term", "fragment"})
        ->addTo(*view);

    SettingWidget::checkbox("Show a tooltip on what AutoMod matched",
                            s.autoModReviewShowMatchTooltip)
        ->setTooltip("Hovering a marked word says why AutoMod matched it, "
                     "and which channel a shared blocked term is from.")
        ->conditionallyEnabledBy(s.autoModReviewHighlightMatches)
        ->addKeywords({"automod", "hover", "reason"})
        ->addTo(*view);

    view->addSubtitle("Review queue");

    view->addDropdown<int>(
            "Message order", {"Oldest at top", "Newest at top"},
            s.autoModReviewQueueOrder,
            [](auto val) {
                return val == 0 ? QString("Newest at top")
                                : QString("Oldest at top");
            },
            [](auto args) {
                return args.value == "Oldest at top" ? 1 : 0;
            },
            false)
        ->setToolTip("By default, new held messages appear at the top. "
                     "\"Oldest at top\" adds them at the bottom, like chat.");

    view->addDropdown<int>(
            "Automatic scrolling",
            {"Follow new messages", "Stay at top", "Stay at bottom"},
            s.autoModReviewScrollPosition,
            [](auto val) {
                if (val == 1)
                {
                    return QString("Stay at top");
                }
                if (val == 2)
                {
                    return QString("Stay at bottom");
                }
                return QString("Follow new messages");
            },
            [](auto args) {
                if (args.value == "Stay at top")
                {
                    return 1;
                }
                return args.value == "Stay at bottom" ? 2 : 0;
            },
            false)
        ->setToolTip(
            "Follow new messages wherever they appear, or keep the view at "
            "a chosen end of the queue. Scrolling away pauses automatic "
            "scrolling until you return to that end.");

    view->addDropdown<int>(
            "After handling a message, select",
            {"The message below", "The newest message", "The oldest message"},
            s.autoModReviewNextSelection,
            [](auto val) {
                if (val == 1)
                {
                    return QString("The newest message");
                }
                if (val == 2)
                {
                    return QString("The oldest message");
                }
                return QString("The message below");
            },
            [](auto args) {
                if (args.value == "The newest message")
                {
                    return 1;
                }
                return args.value == "The oldest message" ? 2 : 0;
            },
            false)
        ->setToolTip(
            "The order the queue is worked through in. \"The message "
            "below\" continues where you are, or with the one above at the "
            "end of the list. The other two always jump to that end of the "
            "queue. This is also the message selected when the tab opens; "
            "\"The message below\" starts with the newest.");

    SettingWidget::checkbox("Show keyboard shortcuts",
                            s.autoModReviewShowShortcutHints)
        ->setTooltip(
            "Show the keyboard guide beneath the selected message of the "
            "/automod tab. The shortcuts work while its input is empty: "
            "Up/Down select, A approves, D denies, T times out, B bans, "
            "R retries a failed action, Enter opens the usercard.")
        ->addKeywords({"automod", "hotkey", "queue"})
        ->addTo(*view);

    SettingWidget::checkbox("Show earlier messages from the same user",
                            s.autoModReviewShowContext)
        ->setTooltip(
            "Show a few messages the user sent before the held one, if "
            "they are still in the chat: beneath every held message in "
            "chat, and beneath the selected one in the /automod tab.")
        ->addKeywords({"automod", "history", "context"})
        ->addTo(*view);

    view->addDropdown<int>(
            "Earlier messages order", {"Newest at top", "Oldest at top"},
            s.autoModReviewContextOrder,
            [](auto val) {
                return val == 1 ? QString("Oldest at top")
                                : QString("Newest at top");
            },
            [](auto args) {
                return args.value == "Oldest at top" ? 1 : 0;
            },
            false)
        ->setToolTip("The order of the user's earlier messages. This does "
                     "not change the order of the queue.");

    view->addTitle("Client");
    view->addDescription(
        "Twitch chat behavior, compatibility, and client experience options.");

    view->addTitle("Chat automations");
    view->addDescription(
        "Create self bot rules that reply or run commands from your Twitch "
        "account.");

    auto *automationEnabled = new QCheckBox("Enable chat automations", this);
    automationEnabled->setToolTip(
        "Pause every rule without changing your setup.");
    if (auto *automations = getApp()->getChatAutomations(); automations)
    {
        automationEnabled->setChecked(automations->enabled());
        QObject::connect(
            automationEnabled, &QCheckBox::toggled, this,
            [this, automations](bool enabled) {
                automations->setEnabled(enabled);
                if (!automations->save())
                {
                    automations->setEnabled(!enabled);
                    QMessageBox::warning(
                        this, "Chat automations",
                        "Could not save chat automations. Check that your "
                        "settings folder is writable and try again.");
                }
            });
        this->chatAutomationRulesConnection_ =
            automations->rulesChanged.connect([automations, automationEnabled] {
                const QSignalBlocker blocker(automationEnabled);
                automationEnabled->setChecked(automations->enabled());
            });
    }
    else
    {
        automationEnabled->setEnabled(false);
    }
    view->addWidget(automationEnabled,
                    {"Self bot", "Automation rules", "Enable automations"});

    SettingWidget::checkbox("Run in the background",
                            s.chatAutomationsRunInBackground)
        ->setTooltip("Keep rules active while the application is minimized "
                     "or another app is focused.")
        ->addTo(*view);

    SettingWidget::intInput("Maximum actions per 30 seconds",
                            s.chatAutomationsMaxRunsPer30Seconds,
                            {.min = 1, .max = 10})
        ->setTooltip("Limit how often automations can act in each channel. "
                     "Individual rule cooldowns still apply.")
        ->addTo(*view);

    auto *openAutomations = view->addButton("Open automations", [this] {
        ChatAutomationDialog::showDialog(
            {}, &getApp()->getWindows()->getMainWindow());
    });
    openAutomations->setToolTip("Open the rule editor.");

    view->addTitle("Usercards");

    SettingWidget::checkbox("Show relative followage",
                            s.showUsercardFollowageRelativeTime)
        ->setTooltip("Show a duration next to the follow date, like (1y 3m), "
                     "(3 weeks), or (12 days).")
        ->addTo(*view);
    SettingWidget::checkbox("Show subscription age", s.showUsercardSubage)
        ->addTo(*view);
    SettingWidget::checkbox("Show relative sub duration",
                            s.showUsercardSubageRelativeTime)
        ->setTooltip("Show a compact year and month value next to subscription "
                     "month counts after the first year.")
        ->addTo(*view);
    SettingWidget::checkbox("Show JilTV profile button",
                            s.showJiltvUsercardButton)
        ->addKeywords({"jiltv", "profile", "usercard"})
        ->setTooltip("For users with a JilTV account, the usercard button "
                     "opens their JilTV profile in place of their 7TV profile.")
        ->addTo(*view);
    SettingWidget::checkbox("Show 7TV profile button",
                            s.showSevenTVUsercardButton)
        ->setTooltip("Show a usercard button that opens the user's 7TV profile "
                     "when available.")
        ->addTo(*view);
    SettingWidget::checkbox("Show name history button",
                            s.showUsercardNameHistoryButton)
        ->setTooltip(
            "Show a compact usercard button for previous Twitch names.")
        ->addTo(*view);
    SettingWidget::checkbox("Load older messages in the usercard",
                            s.loadOlderUsercardMessages)
        ->setTooltip(
            "Load older messages of a user on the usercard, beyond what is in "
            "the chat. In channels your JilChat Chatterino login (JilChat "
            "Chatterino -> "
            "Authentication) can moderate they come from Twitch's moderator "
            "history, elsewhere from the public logs (needs \"Use "
            "public logs\" on the JilChat Chatterino page). When disabled, the "
            "usercard only shows messages from the chat.")
        ->addKeywords({"usercard", "messages", "history", "logs"})
        ->addTo(*view);
    SettingWidget::checkbox("Show load more messages button",
                            s.showUsercardLoadMoreMessagesButton)
        ->conditionallyEnabledBy(s.loadOlderUsercardMessages)
        ->setTooltip(
            "Show a usercard button for loading older messages: from "
            "the Twitch mod history in channels your JilChat Chatterino login "
            "(JilChat Chatterino -> Authentication) can moderate, otherwise "
            "from the public logs.")
        ->addKeywords({"usercard", "messages", "load", "button"})
        ->addTo(*view);
    SettingWidget::checkbox("Always load more messages when possible",
                            s.alwaysLoadMoreUsercardMessages)
        ->conditionallyEnabledBy(s.loadOlderUsercardMessages)
        ->setTooltip("Start lazy-loading older usercard messages without "
                     "clicking the load button.")
        ->addKeywords({"usercard", "messages", "load", "lazy"})
        ->addTo(*view);
    SettingWidget::checkbox("Continuous background across splits",
                            s.continuousSplitBackground)
        ->setTooltip("With a theme that has a background image, show one "
                     "image across all splits of a tab instead of one per "
                     "split.")
        ->addKeywords({"wallpaper", "image", "theme"})
        ->addTo(*view);
    SettingWidget::checkbox("Remember usercard size and position",
                            s.rememberUsercardGeometry)
        ->setTooltip("Open usercards with the size you last gave one and "
                     "where you last moved one to, instead of the default "
                     "size at the mouse cursor.")
        ->addTo(*view);
    SettingWidget::checkbox(
        "Show mod/unmod and vip/unvip buttons as a lead mod",
        s.showLeadModRoleButtons)
        ->setTooltip("Show role buttons on usercards when Twitch confirms you "
                     "are a lead moderator.")
        ->addTo(*view);
    SettingWidget::checkbox("Show editor and lead mod role menu",
                            s.showUsercardRoleManagementMenu)
        ->setTooltip(
            "Show a compact usercard menu for adding or removing editor and "
            "lead moderator roles. Actions still require a saved broadcaster "
            "login.")
        ->addTo(*view);
    SettingWidget::checkbox(
        "Show cross ban and cross unban in channels you don't moderate",
        s.showCrossActionsInUnmoderatedChannels)
        ->setTooltip("Use your saved account's channels even when you cannot "
                     "moderate the channel you are viewing.")
        ->addTo(*view);
    SettingWidget::checkbox("Show usercard banners", s.showUsercardBanners)
        ->addKeywords({"banner", "jiltv", "twitch", "profile"})
        ->setTooltip("Show the user's profile banner on their usercard if they "
                     "have one.")
        ->addTo(*view);
    const std::vector<std::pair<QString, QVariant>> bannerSources{
        {"Automatic", "jiltv"},
        {"Twitch only", "twitch"},
        {"JilTV only", "jiltvOnly"}};
    SettingWidget::dropdown("Banner source", s.usercardBannerSource,
                            bannerSources)
        ->addKeywords({"banner", "jiltv", "twitch", "profile"})
        ->setTooltip("Which banner a usercard shows. Automatic: the JilTV "
                     "banner if the user has one, else their Twitch banner.")
        ->conditionallyEnabledBy(s.showUsercardBanners)
        ->addTo(*view);
    const std::vector<std::pair<QString, QVariant>> bannerDisplayModes{
        {"Above usercard", "above"}, {"Behind profile", "background"}};
    SettingWidget::dropdown("Banner display", s.usercardBannerDisplayMode,
                            bannerDisplayModes)
        ->addKeywords({"banner", "jiltv", "twitch", "profile"})
        ->setTooltip("Choose where the user's profile banner is displayed.")
        ->conditionallyEnabledBy(s.showUsercardBanners)
        ->addTo(*view);
    SettingWidget::checkbox("Show JilTV profile pictures", s.showJiltvAvatars)
        ->addKeywords({"avatar", "picture", "jiltv", "profile"})
        ->setTooltip("Show a JilTV Supporter's own profile picture on their "
                     "usercard instead of the Twitch one.")
        ->addTo(*view);

#ifndef Q_OS_MACOS
    view->addTitle("Tray");
    view->addDescription("Keep JilChat Chatterino running in the tray after "
                         "closing the window.");

    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    const bool notificationAvailable =
        trayAvailable && (Toasts::isHighlightNotificationSupported() ||
                          QSystemTrayIcon::supportsMessages());

    if (!trayAvailable)
    {
        view->addDescription(
            "The system tray is not available in this desktop session.");
    }
    else if (!notificationAvailable)
    {
        view->addDescription(
            "Tray notifications are not available in this desktop session.");
    }

    auto *hideToTrayWidget =
        SettingWidget::checkbox("Hide to tray when closing JilChat Chatterino",
                                s.trayHideOnClose)
            ->setTooltip(
                "Closing the main window hides JilChat Chatterino to the "
                "system tray instead of disconnecting from chat.");
    hideToTrayWidget->setEnabled(trayAvailable);
    hideToTrayWidget->addTo(*view);

    auto *notifyWidget =
        SettingWidget::checkbox(
            "Show notifications for sound-enabled highlights",
            s.trayNotifyOnSoundHighlights)
            ->setTooltip("Only highlight rules with Play sound enabled "
                         "will show a notification while "
                         "JilChat Chatterino is hidden.");
    notifyWidget->setEnabled(notificationAvailable);
    notifyWidget->addTo(*view);
#endif

    view->addTitle("Fun");
    view->addDescription("Spam, pyramid, and playful chat command options.");

    auto *modifierRow = new QWidget;
    auto *modifierLayout = new QHBoxLayout(modifierRow);
    modifierLayout->setContentsMargins(0, 0, 0, 0);
    SettingWidget::checkbox("FFZ and BTTV emote modifiers",
                            s.enableEmoteModifiers)
        ->setTooltip(
            "Turn off all modifier effects without changing your individual "
            "choices. Disabled modifiers appear as separate emote icons.")
        ->addToLayout(modifierLayout);
    auto *chooseModifiers = new QPushButton("Choose...", modifierRow);
    modifierLayout->addWidget(chooseModifiers);

    QMap<QString, QStringList> modifierNames{
        {"FFZ",
         {"ffzArrive", "ffzBounce", "ffzCursed", "ffzHyper", "ffzJam",
          "ffzLeave", "ffzRainbow", "ffzSlide", "ffzSpin", "ffzW", "ffzX",
          "ffzY"}},
        {"BTTV", {"w!", "h!", "v!", "l!", "r!", "z!", "c!", "p!", "s!"}},
    };
    const auto addLoadedModifiers = [&modifierNames](const auto &emotes,
                                                     const QString &provider) {
        for (const auto &[name, emote] : *emotes)
        {
            if (emote->modifierPlacement != EmoteModifierPlacement::None)
            {
                modifierNames[provider].append(name.string);
            }
        }
    };
    if (auto *ffz = getApp()->getFfzEmotes())
    {
        addLoadedModifiers(ffz->emotes(), "FFZ");
    }
    if (auto *bttv = getApp()->getBttvEmotes())
    {
        addLoadedModifiers(bttv->emotes(), "BTTV");
    }
    QStringList modifierKeywords{"FFZ", "BTTV", "emote", "modifiers"};
    for (auto &names : modifierNames)
    {
        names.removeDuplicates();
        names.sort();
        modifierKeywords.append(names);
    }
    view->addWidget(modifierRow, modifierKeywords);
    s.enableEmoteModifiers.connect(
        [chooseModifiers](bool enabled, auto) {
            chooseModifiers->setEnabled(enabled);
        },
        this->managedConnections_);
    QObject::connect(
        chooseModifiers, &QPushButton::clicked, this,
        [this, &s, modifierNames] {
            QDialog dialog(this);
            dialog.setWindowTitle("Emote modifiers");
            dialog.setWindowFlag(Qt::WindowContextHelpButtonHint, false);
            auto *layout = new QVBoxLayout(&dialog);
            auto *providers = new QHBoxLayout;
            layout->addLayout(providers);
            pajlada::Signals::SignalHolder connections;
            const QMap<QString, QString> modifierDescriptions{
                {QStringLiteral("w!"),
                 QStringLiteral("Stretches the emote wide.")},
                {QStringLiteral("h!"),
                 QStringLiteral("Flips the emote horizontally.")},
                {QStringLiteral("v!"),
                 QStringLiteral("Flips the emote vertically.")},
                {QStringLiteral("l!"),
                 QStringLiteral("Rotates the emote left.")},
                {QStringLiteral("r!"),
                 QStringLiteral("Rotates the emote right.")},
                {QStringLiteral("z!"),
                 QStringLiteral("Removes the space before the emote.")},
                {QStringLiteral("c!"),
                 QStringLiteral("Darkens the emote with high contrast.")},
                {QStringLiteral("p!"),
                 QStringLiteral("Cycles the emote through party colors.")},
                {QStringLiteral("s!"), QStringLiteral("Shakes the emote.")},
                {QStringLiteral("ffzW"),
                 QStringLiteral("Stretches the emote wide.")},
                {QStringLiteral("ffzX"),
                 QStringLiteral("Flips the emote horizontally.")},
                {QStringLiteral("ffzY"),
                 QStringLiteral("Flips the emote vertically.")},
                {QStringLiteral("ffzSpin"), QStringLiteral("Spins the emote.")},
                {QStringLiteral("ffzRainbow"),
                 QStringLiteral("Cycles the emote's colors.")},
                {QStringLiteral("ffzHyper"),
                 QStringLiteral("Turns the emote hyper-red and shakes it.")},
                {QStringLiteral("ffzCursed"),
                 QStringLiteral("Darkens the emote with high contrast.")},
                {QStringLiteral("ffzSlide"),
                 QStringLiteral("Slides the emote from side to side.")},
                {QStringLiteral("ffzArrive"),
                 QStringLiteral("Fades the emote in.")},
                {QStringLiteral("ffzLeave"),
                 QStringLiteral("Fades the emote out.")},
                {QStringLiteral("ffzJam"),
                 QStringLiteral("Pulses the emote to a beat.")},
                {QStringLiteral("ffzBounce"),
                 QStringLiteral("Squashes and flips the emote.")},
            };
            for (const auto &provider : {QString("FFZ"), QString("BTTV")})
            {
                auto *group = new QGroupBox(provider, &dialog);
                auto *choices = new QVBoxLayout(group);
                providers->addWidget(group);
                for (const auto &name : modifierNames.value(provider))
                {
                    auto *check = new QCheckBox(name, group);
                    if (const auto description =
                            modifierDescriptions.find(name);
                        description != modifierDescriptions.end())
                    {
                        check->setToolTip(description.value());
                    }
                    choices->addWidget(check);
                    s.disabledEmoteModifiers.connect(
                        [check, name](const QStringList &disabled, auto) {
                            const QSignalBlocker blocker(check);
                            check->setChecked(!disabled.contains(name));
                        },
                        connections);
                    QObject::connect(
                        check, &QCheckBox::toggled, &dialog,
                        [&s, name](bool enabled) {
                            auto disabled = s.disabledEmoteModifiers.getValue();
                            disabled.removeAll(name);
                            if (!enabled)
                            {
                                disabled.append(name);
                            }
                            s.disabledEmoteModifiers.setValue(disabled);
                        });
                }
                choices->addStretch();
            }
            auto *close =
                new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
            layout->addWidget(close);
            QObject::connect(close, &QDialogButtonBox::rejected, &dialog,
                             &QDialog::reject);
            dialog.adjustSize();
            dialog.resize(qRound(dialog.width() * 1.2), dialog.height());
            dialog.exec();
        });

    SettingWidget::checkbox("Show quote of the day", s.showDailyQuote)
        ->addKeywords({"quote", "daily", "zenquotes"})
        ->setTooltip("Show a quote from zenquotes.io once in the "
                     "selected chat when a new local day begins.")
        ->addTo(*view);

    SettingWidget::intInput("Delay between /spam and /pyramid messages",
                            s.spamCommandIntervalMs,
                            {.min = 10,
                             .max = 5000,
                             .singleStep = 10,
                             .suffix = QStringLiteral(" ms")})
        ->setTooltip("How long /spam and /pyramid wait between messages. "
                     "Lower values are faster, but Twitch may still "
                     "rate-limit accounts that are not mod, VIP, or "
                     "broadcaster in the channel.")
        ->addTo(*view);

    SettingWidget::checkbox("Use IRC for /spam and /pyramid",
                            s.spamCommandUseIrc)
        ->setTooltip("Send /spam and /pyramid through the old IRC path "
                     "instead of Twitch's Helix chat API.")
        ->addTo(*view);

    SettingWidget::checkbox("Show /spam and /pyramid status messages",
                            s.showSpamPyramidStatusMessages)
        ->setTooltip("Show the start and finished messages for /spam and "
                     "/pyramid. Errors and manual stop messages still show.")
        ->addTo(*view);

    SettingWidget::checkbox("Send message as warnings", s.sendMessageAsWarnings)
        ->setTooltip("Send eligible messages through the warning style "
                     "message flow instead of the normal chat path.")
        ->addTo(*view);
    view->addDescription("Spam, pyramid, and playful chat command options.");

    view->addTitle("Domain highlights");
    SettingWidget::checkbox("Block domain highlights", s.blockDomainHighlights)
        ->setTooltip("Prevent your own domain from triggering username mention "
                     "highlights. Links remain clickable.")
        ->addTo(*view);
    SettingWidget::lineEdit("Your domain", s.yourDomain, "e.g. example.com")
        ->setTooltip("Your domain, without https:// or a path. Subdomains are "
                     "included automatically.")
        ->conditionallyEnabledBy(s.blockDomainHighlights)
        ->addTo(*view);

    view->addTitle("Miscellaneous");
    auto *miscDesc = new SignalLabel(this);
    miscDesc->setText(
        "General JilChat Chatterino tweaks and interface adjustments.");
    miscDesc->setWordWrap(true);
    miscDesc->setStyleSheet("QLabel { color: #9aa0a6; }");
    view->addWidget(miscDesc);

    QObject::connect(miscDesc, &SignalLabel::leftMouseUp, this, [this] {
        this->logoClickCount_++;
        if (this->logoClickCount_ >= 8)
        {
            this->revealBotBadgeSettings(true);
        }
    });

    SettingWidget::checkbox("Show chatter list in all Twitch channels",
                            s.showChatterListInAllTwitchChannels)
        ->setTooltip(
            "Show the chatter list button even when you are not a moderator.")
        ->addTo(*view);
    SettingWidget::dropdown("Chatter list source", s.chatterListDataMode,
                            {{"Twitch and Tackling", "best"},
                             {"Twitch only", "twitch"},
                             {"Tackling only", "community"},
                             {"Chat session only", "local"}})
        ->setTooltip(
            "Choose the API used for the chatter list. Tackling provides the "
            "extended list. Twitch requires moderator access. All choices "
            "include chatters seen in your chat session. Refresh or reopen "
            "the list after changing its source.")
        ->addTo(*view);

    SettingWidget::checkbox("Show follow button in chat header",
                            s.showFollowButtonInSplitHeader)
        ->setTooltip("Show a follow/unfollow button in the top bar above "
                     "each Twitch chat.")
        ->addTo(*view);

    SettingWidget::checkbox("Confirm before unfollowing from chat header",
                            s.confirmUnfollowFromSplitHeader)
        ->setTooltip("Ask before the chat header follow button unfollows the "
                     "current channel. The /unfollow command still runs "
                     "without a prompt.")
        ->addTo(*view);

    SettingWidget::checkbox("Show the Shared Chat channel selector",
                            s.showSharedChatChannelSelector)
        ->setTooltip(
            "Show a channel picker in the chat header when Shared Chat "
            "includes more than one channel.")
        ->addTo(*view);

    SettingWidget::checkbox("Hide mod actions on moderator usercards",
                            s.hideModActionsOnModUsercards)
        ->setTooltip(
            "When you are a moderator, hide timeout and ban controls on "
            "moderator and broadcaster usercards. Broadcasters still see "
            "the full controls.")
        ->addTo(*view);

    SettingWidget::checkbox("Show mod actions on mod usercards as lead mod",
                            s.showModActionsOnModUsercardsAsLeadMod)
        ->setTooltip(
            "When mod actions are hidden on moderator usercards, show them "
            "anyway if Twitch confirms you are a lead moderator. Broadcaster "
            "usercards stay hidden.")
        ->conditionallyEnabledBy(s.hideModActionsOnModUsercards)
        ->addTo(*view);

    view->addStretch();

    view->addWidget(this->botBadgeFrame_, {"Bot Badge", "Developer", "Verify",
                                           "Client ID", "Client Secret"});
}

void MoltorinoPage::openAuthDialog()
{
    showMoltorinoAuthDialog(this);
    this->updateAuthSummary();
}

void MoltorinoPage::refreshAuthAccounts()
{
    if (this->authRefreshInFlight_)
    {
        return;
    }

    this->authRefreshInFlight_ = true;
    const int generation = ++this->authRefreshGeneration_;
    this->refreshAuthAccountsButton_->setEnabled(false);
    this->addAuthAccountButton_->setEnabled(false);
    this->updateAuthStatus("Refreshing accounts...", false);

    QPointer<MoltorinoPage> guard(this);
    MoltorinoAuth::refreshAccounts(
        [guard, generation](MoltorinoAuthRefreshResult result) {
            if (guard == nullptr || generation != guard->authRefreshGeneration_)
            {
                return;
            }

            guard->authRefreshInFlight_ = false;
            guard->refreshAuthAccountsButton_->setEnabled(true);
            guard->addAuthAccountButton_->setEnabled(true);
            guard->updateAuthSummary();

            if (result.total == 0)
            {
                guard->updateAuthStatus(
                    "Not logged in yet. Log in to continue.", false);
                return;
            }

            if (result.valid > 0)
            {
                return;
            }

            const auto error = result.errors.isEmpty()
                                   ? QString("No saved account validated "
                                             "successfully.")
                                   : result.errors.join("\n");
            guard->updateAuthStatus(error, false, true);
        });
}

void MoltorinoPage::updateAuthSummary()
{
    const auto summary = MoltorinoAuth::summary();

    if (this->refreshAuthAccountsButton_ != nullptr)
    {
        const bool hasRefreshableLogin =
            summary.accountCount > 0 || summary.hasLegacyToken;
        this->refreshAuthAccountsButton_->setVisible(hasRefreshableLogin);
        this->refreshAuthAccountsButton_->setEnabled(
            !this->authRefreshInFlight_);
    }
    if (this->addAuthAccountButton_ != nullptr)
    {
        const bool hasSavedLogin =
            summary.accountCount > 0 || summary.hasLegacyToken;
        this->addAuthAccountButton_->setText(hasSavedLogin ? "Add Account"
                                                           : "Log In");
        this->addAuthAccountButton_->setToolTip(
            hasSavedLogin ? "Add another account or manage saved accounts."
                          : "Log in with Device Login or Legacy Login.");
        this->addAuthAccountButton_->setEnabled(!this->authRefreshInFlight_);
    }

    if (summary.hasOnlyLegacyToken)
    {
        this->authInstructionsLabel_->setVisible(true);
        this->updateAuthInstructions(
            "Legacy login found. Existing features will keep working. Refresh "
            "accounts to show account details.");
        this->updateAuthStatus("Legacy login active.", true);
        return;
    }

    this->authInstructionsLabel_->clear();
    this->authInstructionsLabel_->setVisible(false);

    if (summary.accountCount <= 0)
    {
        this->updateAuthStatus("Not logged in yet. Log in to continue.", false);
        return;
    }

    this->updateAuthStatus(formatMoltorinoAuthSummary(summary),
                           summary.validAccountCount > 0,
                           summary.validAccountCount == 0);
}

void MoltorinoPage::updateAuthInstructions(const QString &text, bool isError)
{
    this->authInstructionsLabel_->setText(text);
    this->authInstructionsLabel_->setStyleSheet(
        QString("QLabel { color: %1; }").arg(isError ? "#ffb4a2" : "#9aa0a6"));
}

void MoltorinoPage::updateAuthStatus(const QString &text, bool isValid,
                                     bool isError)
{
    this->authStatusLabel_->setText(text);

    QString color = "#9aa0a6";
    if (isValid)
    {
        color = "#47d16c";
    }
    else if (isError)
    {
        color = "#ff7b72";
    }

    this->authStatusLabel_->setStyleSheet(
        QString("QLabel { color: %1; }").arg(color));
}

void MoltorinoPage::showBotBadgeSettings()
{
    this->revealBotBadgeSettings(true);

    // The frame only has its place once the page is shown and laid out.
    QTimer::singleShot(50, this, [this] {
        auto *area = this->settingsView_->findChild<QScrollArea *>();
        if (area == nullptr || area->widget() == nullptr)
        {
            return;
        }
        const auto top =
            this->botBadgeFrame_->mapTo(area->widget(), QPoint(0, 0)).y();
        area->verticalScrollBar()->setValue(std::max(0, top - 8));
    });
}

void MoltorinoPage::revealBotBadgeSettings(bool revealed)
{
    this->botBadgeUnlocked_ = revealed;
    this->botBadgeFrame_->setVisible(this->botBadgeUnlocked_);
}

void MoltorinoPage::populateBotBadgeFieldsFromSettings()
{
    const auto &settings = *getSettings();
    this->botBadgeClientIdEdit_->setText(settings.botBadgeClientID);
    this->botBadgeClientSecretEdit_->setText(settings.botBadgeClientSecret);
    this->botBadgeSenderEdit_->setText(settings.botBadgeUserLogin);

    const auto displayName = settings.botBadgeUserName.getValue().trimmed();
    const auto login = settings.botBadgeUserLogin.getValue().trimmed();
    const auto userId = settings.botBadgeUserID.getValue().trimmed();
    const auto appExpiry = settings.botBadgeAppTokenExpiry.getValue().trimmed();

    if (!userId.isEmpty())
    {
        this->botBadgeIdentityLabel_->setText(
            QString("Bot badge account: %1 (@%2) - ID %3\nToken expires: %4")
                .arg(displayName.isEmpty() ? login : displayName,
                     login.isEmpty() ? QString("unknown") : login, userId,
                     appExpiry.isEmpty() ? QString("not issued")
                                         : formatTimestampStatus(appExpiry)));
    }
    else
    {
        this->botBadgeIdentityLabel_->setText(
            "No bot badge account verified yet.");
    }

    this->updateBotBadgeStatus(
        settings.botBadgeAppAccessToken.getValue().trimmed().isEmpty()
            ? "Bot badge panel visible. Click Verify to test the setup."
            : "Bot badge setup saved. Click Verify to check it.",
        false);
}

void MoltorinoPage::updateBotBadgeStatus(const QString &text, bool isValid,
                                         bool isError)
{
    this->botBadgeStatusLabel_->setText(text);

    QString color = "#9aa0a6";
    if (isValid)
    {
        color = "#47d16c";
    }
    else if (isError)
    {
        color = "#ff7b72";
    }

    this->botBadgeStatusLabel_->setStyleSheet(
        QString("QLabel { color: %1; }").arg(color));
}

void MoltorinoPage::openBotBadgeAuthorization()
{
    const auto clientId = this->botBadgeClientIdEdit_->text().trimmed();
    if (clientId.isEmpty())
    {
        this->revealBotBadgeSettings(true);
        this->updateBotBadgeStatus(
            "Client ID is required before opening Twitch authorization.", false,
            true);
        return;
    }

    QUrl url("https://id.twitch.tv/oauth2/authorize");
    QUrlQuery query;
    query.addQueryItem("response_type", "token");
    query.addQueryItem("client_id", clientId);
    query.addQueryItem("redirect_uri", "http://localhost/");
    query.addQueryItem("scope", "user:write:chat user:bot");
    url.setQuery(query);

    if (QDesktopServices::openUrl(url))
    {
        this->updateBotBadgeStatus(
            "Twitch authorization opened. Approve access in the browser, then "
            "come back and click Verify again.");
    }
    else
    {
        this->updateBotBadgeStatus(
            "Could not open Twitch authorization automatically.", false, true);
    }
}

void MoltorinoPage::verifyBotBadgeConfiguration()
{
    const auto clientId = this->botBadgeClientIdEdit_->text().trimmed();
    const auto clientSecret = this->botBadgeClientSecretEdit_->text().trimmed();

    if (clientId.isEmpty() || clientSecret.isEmpty())
    {
        this->updateBotBadgeStatus("Client ID and Client Secret are required.",
                                   false, true);
        return;
    }

    QString login = this->botBadgeSenderEdit_->text().trimmed().toLower();

    if (login.isEmpty())
    {
        auto account = getApp()->getAccounts()->twitch.getCurrent();
        if (account->isAnon())
        {
            this->updateBotBadgeStatus(
                "You must enter a Bot Username or be logged into Twitch in "
                "Chatterino to verify.",
                false, true);
            return;
        }
        login = account->getUserName();
    }

    const int generation = ++this->botBadgeValidationGeneration_;
    QPointer<MoltorinoPage> guard(this);

    auto setBusy = [this](bool busy) {
        this->botBadgeIsValidating_ = busy;
    };

    setBusy(true);
    this->updateBotBadgeStatus(
        QString("Checking bot badge account @%1...").arg(login));

    QUrl tokenUrl("https://id.twitch.tv/oauth2/token");
    QUrlQuery tokenQuery;
    tokenQuery.addQueryItem("client_id", clientId);
    tokenQuery.addQueryItem("client_secret", clientSecret);
    tokenQuery.addQueryItem("grant_type", "client_credentials");
    tokenUrl.setQuery(tokenQuery);

    NetworkRequest(tokenUrl, NetworkRequestType::Post)
        .hideRequestBody()
        .timeout(20000)
        .onSuccess([guard, generation, clientId, clientSecret, login,
                    setBusy](const NetworkResult &appRes) {
            if (guard == nullptr ||
                generation != guard->botBadgeValidationGeneration_)
            {
                return;
            }

            const auto json = appRes.parseJson();
            const auto appToken =
                json.value("access_token").toString().trimmed();
            const auto appTokenExpiry =
                QDateTime::currentDateTimeUtc()
                    .addSecs(json.value("expires_in").toInt())
                    .toString(Qt::ISODate);

            if (appToken.isEmpty())
            {
                setBusy(false);
                guard->updateBotBadgeStatus(
                    "Could not verify the app. Check the Client Secret.", false,
                    true);
                return;
            }

            QUrl usersUrl("https://api.twitch.tv/helix/users");
            QUrlQuery usersQuery;
            usersQuery.addQueryItem("login", login);
            usersUrl.setQuery(usersQuery);

            NetworkRequest(usersUrl, NetworkRequestType::Get)
                .header("Client-ID", clientId)
                .header("Authorization", "Bearer " + appToken)
                .timeout(20000)
                .onSuccess([guard, generation, clientId, clientSecret, appToken,
                            appTokenExpiry, login,
                            setBusy](const NetworkResult &usersRes) {
                    if (guard == nullptr ||
                        generation != guard->botBadgeValidationGeneration_)
                    {
                        return;
                    }

                    const auto usersJson = usersRes.parseJson();
                    const auto users = usersJson.value("data").toArray();
                    if (users.isEmpty())
                    {
                        setBusy(false);
                        guard->updateBotBadgeStatus(
                            "Bot badge account could not be found.", false,
                            true);
                        return;
                    }

                    const auto user = users.first().toObject();
                    const auto resolvedUserId = user.value("id").toString();
                    const auto resolvedLogin = user.value("login").toString();
                    const auto resolvedDisplayName =
                        user.value("display_name").toString();

                    auto &settings = *getSettings();
                    settings.botBadgeClientID = clientId;
                    settings.botBadgeClientSecret = clientSecret;
                    settings.botBadgeAppAccessToken = appToken;
                    settings.botBadgeAppTokenExpiry = appTokenExpiry;
                    settings.botBadgeUserID = resolvedUserId;
                    settings.botBadgeUserLogin = resolvedLogin;
                    settings.botBadgeUserName = resolvedDisplayName.isEmpty()
                                                    ? resolvedLogin
                                                    : resolvedDisplayName;
                    settings.requestSave();

                    guard->populateBotBadgeFieldsFromSettings();
                    guard->updateBotBadgeStatus(
                        QString("Bot badge account @%1 verified.")
                            .arg(resolvedLogin),
                        true);
                    setBusy(false);
                })
                .onError(
                    [guard, generation, setBusy](const NetworkResult &res) {
                        if (guard == nullptr ||
                            generation != guard->botBadgeValidationGeneration_)
                        {
                            return;
                        }
                        setBusy(false);
                        guard->updateBotBadgeStatus(
                            "Verification failed: " + res.formatError(), false,
                            true);
                    })
                .execute();
        })
        .onError([guard, generation, setBusy](const NetworkResult &res) {
            if (guard == nullptr ||
                generation != guard->botBadgeValidationGeneration_)
            {
                return;
            }
            const auto json = res.parseJson();
            const auto message = json.value("message").toString();
            setBusy(false);
            guard->updateBotBadgeStatus(
                "Could not verify bot badge setup: " +
                    (message.isEmpty() ? res.formatError() : message),
                false, true);
        })
        .execute();
}

void MoltorinoPage::resetOnPageHide()
{
    this->logoClickCount_ = 0;
    this->revealBotBadgeSettings(false);
}

}  // namespace chatterino
