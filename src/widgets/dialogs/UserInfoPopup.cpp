// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/UserInfoPopup.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "common/Literals.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/commands/builtin/Misc.hpp"
#include "controllers/commands/CommandContext.hpp"
#include "controllers/commands/CommandController.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "controllers/highlights/HighlightBlacklistUser.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "controllers/userdata/UserDataController.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/Link.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "providers/bttv/BttvUsernameEffects.hpp"
#include "providers/IvrApi.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "providers/jiltv/JiltvAssetLoader.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/kick/KickApi.hpp"
#include "providers/kick/KickChatServer.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/pronouns/Pronouns.hpp"
#include "providers/seventv/paints/Paint.hpp"
#include "providers/seventv/SeventvPaints.hpp"
#include "providers/tiktok/TikTokChannel.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/TwitchGql.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchBadge.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchIrcServer.hpp"
#include "providers/twitch/TwitchNameHistory.hpp"
#include "providers/youtube/YouTubeChannel.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "singletons/Resources.hpp"
#include "singletons/Settings.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Clipboard.hpp"
#include "util/FormatTime.hpp"
#include "util/Helpers.hpp"
#include "util/IncognitoBrowser.hpp"
#include "util/LayoutCreator.hpp"
#include "util/PostToThread.hpp"
#include "widgets/buttons/FollowButton.hpp"
#include "widgets/buttons/LabelButton.hpp"
#include "widgets/buttons/PixmapButton.hpp"
#include "widgets/buttons/SvgButton.hpp"
#include "widgets/dialogs/EditUserNotesDialog.hpp"
#include "widgets/dialogs/UserBadgesDialog.hpp"
#include "widgets/helper/AvatarFrame.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/helper/InvisibleSizeGrip.hpp"
#include "widgets/helper/Line.hpp"
#include "widgets/helper/LiveIndicator.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/ScalingSpacerItem.hpp"
#include "widgets/helper/UsercardLogsView.hpp"
#include "widgets/helper/UsercardRolesView.hpp"
#include "widgets/Label.hpp"
#include "widgets/MarkdownLabel.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/Scrollbar.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitInput.hpp"
#include "widgets/TooltipWidget.hpp"
#include "widgets/Window.hpp"

#include <IrcMessage>
#include <QBuffer>
#include <QCheckBox>
#include <QColor>
#include <QCursor>
#include <QDate>
#include <QDesktopServices>
#include <QEnterEvent>
#include <QFile>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QLineEdit>
#include <QList>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMetaEnum>
#include <QMouseEvent>
#include <QMovie>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QShowEvent>
#include <QSpacerItem>
#include <QStringBuilder>
#include <QSvgRenderer>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidgetAction>

#ifdef Q_OS_WIN
#    include <qt_windows.h>
#endif

#include <algorithm>
#include <functional>
#include <memory>
#include <ranges>
#include <utility>

namespace {
constexpr QStringView TEXT_FOLLOWERS = u"Followers: %1";
constexpr QStringView TEXT_CREATED = u"Created: %1";
constexpr QStringView TEXT_TITLE = u"%1's Usercard - #%2";
constexpr QStringView TEXT_USER_ID = u"ID: ";
constexpr QStringView TEXT_UNAVAILABLE = u"(not available)";
constexpr QStringView TEXT_PRONOUNS = u"Pronouns: %1";
constexpr QStringView TEXT_UNSPECIFIED = u"(unspecified)";
constexpr QStringView TEXT_LOADING = u"(loading...)";
constexpr QStringView TEXT_LAST_LIVE = u"Last Live: %1";
constexpr QStringView TEXT_COLOR = u"Color: %1";
/// With whose paint it is: 7TV's or BetterTTV's.
constexpr QStringView TEXT_PAINT = u"%1 Paint: ";
constexpr auto PAINT_PREFIX_OBJECT_NAME = "UsercardPaintPrefix";
constexpr QStringView TEXT_CHATTERS = u"Chatters: %1";

constexpr QStringView SEVENTV_TWITCH_USER_API =
    u"https://7tv.io/v3/users/twitch/%1";
constexpr QStringView SEVENTV_KICK_USER_API =
    u"https://7tv.io/v3/users/kick/%1";
constexpr QStringView SEVENTV_USER_PAGE = u"https://7tv.app/users/";
constexpr QStringView SEVENTV_PAINT_PAGE = u"https://7database.com/paint/";

using namespace chatterino;

QString chatVaultTwitchChannelUrl(const QString &login)
{
    return QStringLiteral("https://chatvau.lt/channel/twitch/%1")
        .arg(QString::fromLatin1(QUrl::toPercentEncoding(login.toLower())));
}

QString lurkologyTwitchProfileUrl(const QString &login)
{
    return QStringLiteral("https://lurkology.com/%1")
        .arg(QString::fromLatin1(QUrl::toPercentEncoding(login.toLower())));
}

QString sevenTVUserCacheKey(const QString &userID, bool isKick)
{
    return (isKick ? QStringLiteral("kick:") : QStringLiteral("twitch:")) +
           userID;
}

QHash<QString, QString> &sevenTVUserIDCache()
{
    static QHash<QString, QString> cache;
    return cache;
}

class NameHistoryMenuRow final : public QWidget
{
public:
    NameHistoryMenuRow(QString login, QString leftText, QString rightText,
                       QWidget *parent)
        : QWidget(parent)
        , login_(std::move(login))
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setMouseTracking(true);
        this->setToolTip("Click to copy " + this->login_);

        const auto metrics = this->fontMetrics();
        const auto loginWidth = std::max(
            metrics.horizontalAdvance("koplayzenthraquiluxmorive") + 8, 132);
        const auto dateWidth = metrics.horizontalAdvance("Sep 30, 2026") + 8;
        const auto dashWidth = metrics.horizontalAdvance("-") + 8;

        auto *layout = new QGridLayout(this);
        layout->setContentsMargins(8, 2, 8, 2);
        layout->setHorizontalSpacing(4);
        layout->setVerticalSpacing(0);

        auto *loginLabel = new QLabel(
            metrics.elidedText(this->login_, Qt::ElideRight, loginWidth), this);
        loginLabel->setFixedWidth(loginWidth);
        loginLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        loginLabel->setToolTip(this->login_);
        layout->addWidget(loginLabel, 0, 0, Qt::AlignVCenter);

        auto *leftLabel = new QLabel(std::move(leftText), this);
        leftLabel->setFixedWidth(dateWidth);
        leftLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        leftLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(leftLabel, 0, 1, Qt::AlignVCenter);

        auto *dashLabel = new QLabel("-", this);
        dashLabel->setFixedWidth(dashWidth);
        dashLabel->setAlignment(Qt::AlignCenter);
        dashLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(dashLabel, 0, 2, Qt::AlignVCenter);

        auto *rightLabel = new QLabel(std::move(rightText), this);
        rightLabel->setFixedWidth(dateWidth);
        rightLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        rightLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(rightLabel, 0, 3, Qt::AlignVCenter);

        const auto height = std::max(metrics.height() + 6, 22);
        this->setFixedSize(loginWidth + dateWidth * 2 + dashWidth + 36, height);
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::Enter)
        {
            this->hovered_ = true;
            this->update();
        }
        else if (event->type() == QEvent::Leave)
        {
            this->hovered_ = false;
            this->update();
        }

        return QWidget::event(event);
    }

    void paintEvent(QPaintEvent *event) override
    {
        if (this->hovered_)
        {
            QPainter painter(this);
            auto highlight = this->palette().color(QPalette::Highlight);
            highlight.setAlpha(70);
            painter.fillRect(this->rect(), highlight);
        }

        QWidget::paintEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
        {
            QWidget::mouseReleaseEvent(event);
            return;
        }

        crossPlatformCopy(this->login_);
        QToolTip::showText(event->globalPosition().toPoint(),
                           QString("Copied %1").arg(this->login_), this);

        for (auto *widget = this->parentWidget(); widget != nullptr;
             widget = widget->parentWidget())
        {
            if (auto *menu = qobject_cast<QMenu *>(widget))
            {
                menu->close();
                break;
            }
        }
    }

private:
    QString login_;
    bool hovered_ = false;
};

class ClickableColorRow final : public Button
{
public:
    ClickableColorRow()
        : Button(nullptr)
        , layout_(this)
    {
        this->layout_.setContentsMargins(8, 0, 8, 0);
        this->layout_.setSpacing(5);
        this->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    }

    QHBoxLayout *layout()
    {
        return &this->layout_;
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        // Keep Button's reliable click handling without its hover/click wash.
    }

    void paintContent(QPainter & /*painter*/) override
    {
    }

private:
    QHBoxLayout layout_;
};

class ClickablePaintName final : public Button
{
public:
    ClickablePaintName()
        : Button(nullptr)
        , layout_(this)
    {
        this->layout_.setContentsMargins(0, 0, 0, 0);
        this->layout_.setSpacing(0);
        this->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        this->setCursor(Qt::PointingHandCursor);

        this->pixmapLabel_ = new QLabel(this);
        this->pixmapLabel_->setSizePolicy(QSizePolicy::Fixed,
                                          QSizePolicy::Fixed);
        this->pixmapLabel_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        this->pixmapLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
        this->layout_.addWidget(this->pixmapLabel_);
    }

    QLabel *pixmapLabel() const
    {
        return this->pixmapLabel_;
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        // Keep Button's reliable click handling without its hover/click wash.
    }

    void paintContent(QPainter & /*painter*/) override
    {
    }

private:
    QHBoxLayout layout_;
    QLabel *pixmapLabel_ = nullptr;
};

Label *addCopyableLabel(LayoutCreator<QHBoxLayout> box, const char *tooltip,
                        PixmapButton **copyButton = nullptr)
{
    auto label = box.emplace<Label>();
    auto button = box.emplace<PixmapButton>();
    if (copyButton != nullptr)
    {
        button.assign(copyButton);
    }
    button->setPixmap(getApp()->getThemes()->buttons.copy);
    button->setScaleIndependentSize(18, 18);
    button->setDim(DimButton::Dim::Lots);
    button->setToolTip(tooltip);
    QObject::connect(
        button.getElement(), &Button::leftClicked,
        [label = label.getElement()] {
            auto copyText = label->property("copy-text").toString();

            crossPlatformCopy(copyText.isEmpty() ? label->getText() : copyText);
        });

    return label.getElement();
};

void createUsercardStatusRow(LayoutCreator<QVBoxLayout> &vbox, QWidget **rowOut,
                             QLabel **iconOut, Label **labelOut)
{
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(8, 0, 8, 0);
    layout->setSpacing(4);

    auto *icon = new QLabel(row);
    icon->setVisible(false);
    layout->addWidget(icon, 0, Qt::AlignVCenter);

    auto *label = new Label("");
    label->setPadding({});
    layout->addWidget(label, 0, Qt::AlignVCenter);
    layout->addStretch(1);

    row->setVisible(false);
    vbox->addWidget(row);

    *rowOut = row;
    *iconOut = icon;
    *labelOut = label;
}

void createUsercardPaintRow(LayoutCreator<QVBoxLayout> &vbox, QWidget **rowOut,
                            QLabel **pixmapOut, Button **paintNameButtonOut,
                            LabelButton **hideButtonOut)
{
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(8, 0, 8, 0);
    layout->setSpacing(0);

    auto *prefixLabel = new Label(TEXT_PAINT.arg(QStringLiteral("7TV")));
    prefixLabel->setObjectName(PAINT_PREFIX_OBJECT_NAME);
    prefixLabel->setPadding({});
    layout->addWidget(prefixLabel, 0, Qt::AlignVCenter);

    auto *paintNameButton = new ClickablePaintName;
    layout->addWidget(paintNameButton, 0, Qt::AlignVCenter);

    auto *hideButton = new LabelButton("Hide", nullptr, QSize{6, 0});
    layout->addSpacing(4);
    layout->addWidget(hideButton, 0, Qt::AlignVCenter);
    layout->addStretch(1);

    row->setVisible(false);
    vbox->addWidget(row);

    *rowOut = row;
    *pixmapOut = paintNameButton->pixmapLabel();
    *paintNameButtonOut = paintNameButton;
    *hideButtonOut = hideButton;
}

void createUsercardColorRow(LayoutCreator<QVBoxLayout> &vbox, QWidget **rowOut,
                            QWidget **swatchOut, Label **labelOut)
{
    auto *row = new ClickableColorRow;
    auto *layout = row->layout();
    row->setCursor(Qt::PointingHandCursor);
    row->setToolTip("Click to copy color");

    auto *swatch = new QFrame(row);
    swatch->setObjectName("UsercardColorSwatch");
    swatch->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(swatch, 0, Qt::AlignVCenter);

    auto *label = new Label("");
    label->setPadding({});
    label->setCursor(Qt::PointingHandCursor);
    label->setToolTip(row->toolTip());
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(label, 0, Qt::AlignVCenter);
    layout->addStretch(1);

    row->setVisible(false);
    vbox->addWidget(row);

    *rowOut = row;
    *swatchOut = swatch;
    *labelOut = label;
}

QPixmap renderUsercardStatusIcon(const QString &path, int size, qreal scale)
{
    static QHash<QString, QPixmap> cache;
    const auto key = QStringLiteral("%1:%2:%3").arg(path).arg(size).arg(scale);
    if (auto it = cache.find(key); it != cache.end())
    {
        return *it;
    }

    QPixmap pixmap(QSize(size, size) * scale);
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);

    QSvgRenderer renderer(path);
    QPainter painter(&pixmap);
    renderer.render(&painter, QRectF(0, 0, size, size));

    cache.insert(key, pixmap);
    return pixmap;
}

QDateTime parseIvrTimestamp(const QString &isoTimestamp)
{
    auto timestamp = QDateTime::fromString(isoTimestamp, Qt::ISODateWithMs);
    if (!timestamp.isValid())
    {
        timestamp = QDateTime::fromString(isoTimestamp, Qt::ISODate);
    }
    if (!timestamp.isValid() && isoTimestamp.contains('.'))
    {
        auto trimmed = isoTimestamp;
        const auto dotIndex = trimmed.indexOf('.');
        const auto zoneIndex = trimmed.indexOf('Z', dotIndex);
        if (zoneIndex > dotIndex + 4)
        {
            trimmed = trimmed.left(dotIndex + 4) + trimmed.mid(zoneIndex);
            timestamp = QDateTime::fromString(trimmed, Qt::ISODateWithMs);
        }
    }

    return timestamp;
}

QString formatIvrDate(const QString &isoTimestamp)
{
    const auto timestamp = parseIvrTimestamp(isoTimestamp);
    if (!timestamp.isValid())
    {
        return {};
    }

    return timestamp.toLocalTime().date().toString(Qt::ISODate);
}

int completeCalendarMonthsBetween(const QDate &from, const QDate &to)
{
    if (!from.isValid() || !to.isValid() || from > to)
    {
        return 0;
    }

    auto months = (to.year() - from.year()) * 12 + (to.month() - from.month());
    if (to.day() < from.day())
    {
        --months;
    }

    return std::max(months, 0);
}

QString formatUsercardCount(int count, const QString &unit)
{
    return QStringLiteral("%1 %2%3").arg(count).arg(unit).arg(
        count == 1 ? QString() : QStringLiteral("s"));
}

QString formatUsercardYearsMonths(int totalMonths)
{
    if (totalMonths < 12)
    {
        return {};
    }

    const auto years = totalMonths / 12;
    const auto months = totalMonths % 12;
    auto result = QStringLiteral("%1y").arg(years);
    if (months > 0)
    {
        result += QStringLiteral(" %1m").arg(months);
    }

    return QStringLiteral(" (%1)").arg(result);
}

QString formatUsercardFollowRelativeTime(const QDate &followedDate)
{
    const auto today = QDateTime::currentDateTimeUtc().date();
    if (!followedDate.isValid() || followedDate > today)
    {
        return {};
    }

    const auto months = completeCalendarMonthsBetween(followedDate, today);
    if (months >= 12)
    {
        return formatUsercardYearsMonths(months);
    }
    if (months >= 1)
    {
        return QStringLiteral(" (%1)").arg(
            formatUsercardCount(months, QStringLiteral("month")));
    }

    const auto days = followedDate.daysTo(today);
    if (days >= 14)
    {
        return QStringLiteral(" (%1)").arg(
            formatUsercardCount(days / 7, QStringLiteral("week")));
    }
    if (days > 0)
    {
        return QStringLiteral(" (%1)").arg(
            formatUsercardCount(days, QStringLiteral("day")));
    }

    return QStringLiteral(" (today)");
}

QString formatFollowButtonToolTip(const QString &displayName, bool following,
                                  const std::optional<QDateTime> &followedAt)
{
    if (!following)
    {
        return QString("Follow %1").arg(displayName);
    }

    QString tooltip = QString("Unfollow %1").arg(displayName);

    if (!followedAt || !followedAt->isValid())
    {
        return tooltip;
    }

    const auto followedDate = followedAt->date();
    const auto followingSince = followedDate.toString(Qt::ISODate);
    auto relativeTime = QString();
    if (getSettings()->showUsercardFollowageRelativeTime)
    {
        relativeTime = formatUsercardFollowRelativeTime(followedDate);
    }

    tooltip += u'\n' + QStringLiteral("Following since ") + followingSince +
               relativeTime;

    return tooltip;
}

QString formatUsercardStatus(const IvrUserProfile &profile)
{
    if (profile.isStaff)
    {
        return "Staff";
    }
    if (profile.isVerifiedBot)
    {
        return "Verified Bot";
    }
    if (profile.isPartner)
    {
        return "Partner";
    }
    if (profile.isAffiliate)
    {
        return "Affiliate";
    }
    if (profile.isPreAffiliate)
    {
        return "Pre Affiliate";
    }

    return "Non Affiliate";
}

bool checkMessageUserName(const QString &userName, MessagePtr message)
{
    if (message->flags.has(MessageFlag::Whisper))
    {
        return false;
    }

    bool isSubscription = message->flags.has(MessageFlag::Subscription) &&
                          message->loginName.isEmpty() &&
                          message->messageText.split(" ").at(0).compare(
                              userName, Qt::CaseInsensitive) == 0;

    bool isModAction =
        message->timeoutUser.compare(userName, Qt::CaseInsensitive) == 0;
    bool isSelectedUser =
        message->loginName.compare(userName, Qt::CaseInsensitive) == 0;

    return (isSubscription || isModAction || isSelectedUser);
}

bool messageHasTwitchBadge(const Message &message, QStringView badge)
{
    const auto badgeName = badge.toString();
    for (const auto &twitchBadge : message.twitchBadges)
    {
        if (twitchBadge.key_.compare(badgeName, Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }

    return false;
}

/// Prefix of the ids of day separators shown between usercard messages.
constexpr QStringView USERCARD_DAY_SEPARATOR_ID = u"usercard-day-separator:";

/// The local day a usercard message was sent on, or an invalid date for day
/// separators and messages without a timestamp.
QDate usercardMessageDay(const MessagePtr &message)
{
    if (message == nullptr || !message->timestamp.isValid() ||
        message->id.startsWith(USERCARD_DAY_SEPARATOR_ID))
    {
        return {};
    }
    return message->timestamp.toLocalTime().date();
}

MessagePtr makeUsercardDaySeparator(QDate day)
{
    const auto text = QLocale().toString(day, QLocale::LongFormat);

    MessageBuilder builder;
    builder->id =
        USERCARD_DAY_SEPARATOR_ID.toString() + day.toString(Qt::ISODate);
    builder->flags.set(MessageFlag::System, MessageFlag::DoNotLog,
                       MessageFlag::DoNotTriggerNotification);
    builder->messageText = text;
    builder->searchText = text;
    builder.emplace<TextElement>(text, MessageElementFlag::Text,
                                 MessageColor::System);
    return builder.release();
}

/// Returns `messages` (oldest first) with a day separator in front of every
/// message that starts a new day. `previousDay` is the day of the message
/// shown right before them, if any.
std::vector<MessagePtr> withUsercardDaySeparators(
    const std::vector<MessagePtr> &messages, QDate previousDay = {})
{
    std::vector<MessagePtr> result;
    result.reserve(messages.size());
    for (const auto &message : messages)
    {
        const auto day = usercardMessageDay(message);
        if (day.isValid())
        {
            if (previousDay.isValid() && day != previousDay)
            {
                result.push_back(makeUsercardDaySeparator(day));
            }
            previousDay = day;
        }
        result.push_back(message);
    }
    return result;
}

/// The day of the first (`fromEnd == false`) or last message in `channel`.
QDate usercardEdgeDay(const ChannelPtr &channel, bool fromEnd)
{
    if (!channel)
    {
        return {};
    }
    const auto snapshot = channel->getMessageSnapshot();
    const auto find = [](const auto &messages) -> QDate {
        const auto it = std::ranges::find_if(messages, [](const auto &m) {
            return usercardMessageDay(m).isValid();
        });
        return it != std::ranges::end(messages) ? usercardMessageDay(*it)
                                                : QDate();
    };
    return fromEnd ? find(std::views::reverse(snapshot)) : find(snapshot);
}

/// Adds a new message at the end, with a day separator if the day changed.
void appendUsercardMessage(const ChannelPtr &channel, const MessagePtr &message)
{
    const auto day = usercardMessageDay(message);
    const auto lastDay = usercardEdgeDay(channel, true);
    if (day.isValid() && lastDay.isValid() && day != lastDay)
    {
        channel->addMessage(makeUsercardDaySeparator(day),
                            MessageContext::Repost);
    }
    channel->addMessage(message, MessageContext::Repost);
}

/// Adds older messages (oldest first) in front of the existing ones, with day
/// separators between days, including towards the first existing message, and
/// one at the very top, so the day of the oldest message is always shown.
void prependUsercardMessages(const ChannelPtr &channel,
                             const std::vector<MessagePtr> &messages)
{
    auto withSeparators = withUsercardDaySeparators(messages);

    const auto isDated = [](const auto &message) {
        return usercardMessageDay(message).isValid();
    };
    QDate firstNewDay;
    if (const auto it = std::ranges::find_if(messages, isDated);
        it != messages.end())
    {
        firstNewDay = usercardMessageDay(*it);
    }
    QDate lastNewDay;
    if (const auto reversed = std::views::reverse(messages);
        std::ranges::find_if(reversed, isDated) != reversed.end())
    {
        lastNewDay =
            usercardMessageDay(*std::ranges::find_if(reversed, isDated));
    }
    if (firstNewDay.isValid())
    {
        withSeparators.insert(withSeparators.begin(),
                              makeUsercardDaySeparator(firstNewDay));
    }

    const auto firstExistingDay = usercardEdgeDay(channel, false);
    const auto existing = channel->getMessageSnapshot();
    const bool topIsSeparator =
        !existing.empty() &&
        existing.front()->id.startsWith(USERCARD_DAY_SEPARATOR_ID);
    if (topIsSeparator)
    {
        // The separator at the top would now repeat the day in the middle of
        // it. Messages can't be removed, so the newest of the new messages
        // takes its place.
        if (lastNewDay.isValid() && lastNewDay == firstExistingDay &&
            !messages.empty())
        {
            channel->replaceMessage(size_t{0}, withSeparators.back());
            withSeparators.pop_back();
        }
    }
    else if (lastNewDay.isValid() && firstExistingDay.isValid() &&
             lastNewDay != firstExistingDay)
    {
        withSeparators.push_back(makeUsercardDaySeparator(firstExistingDay));
    }

    channel->addMessagesAtStart(withSeparators);
}

ChannelPtr filterMessages(const QString &userName, ChannelPtr channel)
{
    std::vector<MessagePtr> snapshot = channel->getMessageSnapshot();

    ChannelPtr channelPtr;
    if (channel->isTwitchChannel())
    {
        channelPtr = std::make_shared<TwitchChannel>(channel->getName());
    }
    else
    {
        channelPtr =
            std::make_shared<Channel>(channel->getName(), Channel::Type::None);
    }

    std::vector<MessagePtr> matching;
    for (const auto &message : snapshot)
    {
        if (checkMessageUserName(userName, message))
        {
            matching.push_back(message);
        }
    }
    for (const auto &message : withUsercardDaySeparators(matching))
    {
        channelPtr->addMessage(message, MessageContext::Repost);
    }

    return channelPtr;
};

QString escapeIrcTagValue(QString value)
{
    value.replace(QChar(u'\\'), QStringLiteral("\\\\"));
    value.replace(QChar(u';'), QStringLiteral("\\:"));
    value.replace(QChar(u' '), QStringLiteral("\\s"));
    value.replace(QChar(u'\r'), QStringLiteral("\\r"));
    value.replace(QChar(u'\n'), QStringLiteral("\\n"));
    return value;
}

QString cleanIrcMessageBody(QString value)
{
    value.replace(QChar(u'\r'), QChar(u' '));
    value.replace(QChar(u'\n'), QChar(u' '));
    return value;
}

MessagePtr makeUsercardModLogMessage(const GqlUsercardMessage &message,
                                     TwitchChannel *twitchChannel,
                                     const QString &channelName,
                                     const QString &fallbackUserId)
{
    auto sentAt = parseIvrTimestamp(message.sentAt);
    if (!sentAt.isValid())
    {
        sentAt = QDateTime::currentDateTime();
    }
    else
    {
        sentAt = sentAt.toLocalTime();
    }

    const auto userId =
        message.senderId.isEmpty() ? fallbackUserId : message.senderId;
    auto displayName = message.senderDisplayName.trimmed();
    if (displayName.isEmpty())
    {
        displayName = message.senderLogin;
    }
    const auto login =
        message.senderLogin.isEmpty() ? displayName : message.senderLogin;
    const auto body = cleanIrcMessageBody(message.text);

    if (twitchChannel != nullptr && !login.isEmpty())
    {
        QStringList tags;
        if (!message.id.isEmpty())
        {
            tags << QStringLiteral("id=") + escapeIrcTagValue(message.id);
        }
        if (!userId.isEmpty())
        {
            tags << QStringLiteral("user-id=") + escapeIrcTagValue(userId);
        }
        if (!message.senderColor.isEmpty())
        {
            tags << QStringLiteral("color=") +
                        escapeIrcTagValue(message.senderColor);
        }
        if (!message.senderBadges.isEmpty())
        {
            tags << QStringLiteral("badges=") +
                        escapeIrcTagValue(message.senderBadges);
        }
        if (!twitchChannel->roomId().isEmpty())
        {
            tags << QStringLiteral("room-id=") +
                        escapeIrcTagValue(twitchChannel->roomId());
        }
        if (!displayName.isEmpty())
        {
            tags << QStringLiteral("display-name=") +
                        escapeIrcTagValue(displayName);
        }
        tags << QStringLiteral("login=") + escapeIrcTagValue(login);
        if (sentAt.isValid())
        {
            tags << QStringLiteral("tmi-sent-ts=") +
                        QString::number(sentAt.toMSecsSinceEpoch());
        }

        const auto tagsText =
            tags.isEmpty() ? QString() : u"@" % tags.join(';') % u" ";
        const auto fakeIrcData =
            QStringLiteral("%1:%2!%2@%2.tmi.twitch.tv PRIVMSG #%3 :%4")
                .arg(tagsText, login, twitchChannel->getName(), body);

        auto *fakeMessage =
            Communi::IrcMessage::fromData(fakeIrcData.toUtf8(), nullptr);
        if (fakeMessage != nullptr && fakeMessage->command() == "PRIVMSG")
        {
            MessageParseArgs args;
            args.allowIgnore = false;
            auto result = MessageBuilder::makeIrcMessage(
                twitchChannel, fakeMessage, args, body, 0);
            auto builtMessage = std::move(result.first);
            fakeMessage->deleteLater();
            fakeMessage = nullptr;

            if (builtMessage)
            {
                builtMessage->flags.set(MessageFlag::DoNotLog,
                                        MessageFlag::DoNotTriggerNotification);
                if (message.isDeleted)
                {
                    builtMessage->flags.set(MessageFlag::Disabled,
                                            MessageFlag::InvalidReplyTarget);
                }
                return builtMessage;
            }
        }
        if (fakeMessage != nullptr)
        {
            fakeMessage->deleteLater();
        }
    }

    auto color = QColor(message.senderColor);
    const auto userColor = color.isValid() ? MessageColor::username(color)
                                           : MessageColor(MessageColor::Text);

    MessageBuilder builder;
    builder->id = message.id;
    builder->loginName = message.senderLogin;
    builder->displayName = displayName;
    builder->userID = userId;
    builder->messageText = body;
    builder->searchText = displayName + QStringLiteral(": ") + body;
    builder->channelName = channelName;
    builder->timestamp = sentAt;
    builder->usernameColor = color;
    builder->flags.set(MessageFlag::DoNotLog,
                       MessageFlag::DoNotTriggerNotification);
    if (message.isDeleted)
    {
        builder->flags.set(MessageFlag::Disabled,
                           MessageFlag::InvalidReplyTarget);
    }

    builder.emplace<TimestampElement>(sentAt.time());
    builder
        .emplace<TextElement>(displayName + QStringLiteral(":"),
                              MessageElementFlag::Username, userColor,
                              FontStyle::ChatMediumBold)
        ->setLink({Link::UserInfo, message.senderLogin});
    builder.appendOrEmplaceText(body, MessageColor::Text);

    return builder.release();
}

QDateTime oldestUsercardMessageTime(const ChannelPtr &channel)
{
    QDateTime oldest;
    if (!channel)
    {
        return oldest;
    }

    for (const auto &message : channel->getMessageSnapshot())
    {
        if (message == nullptr || !message->timestamp.isValid())
        {
            continue;
        }

        if (!oldest.isValid() || message->timestamp < oldest)
        {
            oldest = message->timestamp;
        }
    }

    return oldest;
}

qreal usercardMessagePreloadDistance(const Scrollbar &scrollbar)
{
    return std::clamp<qreal>(scrollbar.getPageSize() * 0.75, 8.0, 24.0);
}

const auto borderColor = QColor(255, 255, 255, 80);

int calculateTimeoutDuration(TimeoutButton timeout)
{
    static const QMap<QString, int> durations{
        {"s", 1}, {"m", 60}, {"h", 3600}, {"d", 86400}, {"w", 604800},
    };
    return timeout.second * durations[timeout.first];
}

QString normalizeModerationReason(QString reason)
{
    reason.replace('\r', ' ');
    reason.replace('\n', ' ');
    return reason.trimmed();
}

QString appendModerationReason(QString command, const QString &reason)
{
    const auto cleanedReason = normalizeModerationReason(reason);
    if (cleanedReason.isEmpty())
    {
        return command;
    }

    return command + ' ' + cleanedReason;
}

QString timeoutButtonReason(int index)
{
    if (index < 0)
    {
        return {};
    }

    const auto reasons = getSettings()->timeoutButtonReasons.getValue();
    if (index >= static_cast<int>(reasons.size()))
    {
        return {};
    }

    return normalizeModerationReason(reasons[index]);
}

QString timeoutBanReason()
{
    return normalizeModerationReason(
        getSettings()->timeoutBanReason.getValue());
}

bool shouldPromptForModerationReason(Qt::MouseButton button)
{
    if (button == Qt::RightButton &&
        getSettings()->timeoutReasonPromptOnRightClick.getValue())
    {
        return true;
    }

    if (!getSettings()->timeoutReasonPromptOnModifier.getValue())
    {
        return false;
    }

    const auto configuredModifier =
        getSettings()->timeoutReasonPromptModifier.getValue();
    const auto modifiers = QGuiApplication::keyboardModifiers();
    if (configuredModifier == "Ctrl")
    {
        return modifiers.testFlag(Qt::ControlModifier);
    }
    if (configuredModifier == "Alt")
    {
        return modifiers.testFlag(Qt::AltModifier);
    }

    return modifiers.testFlag(Qt::ShiftModifier);
}

bool shouldHandleModerationButtonClick(Qt::MouseButton button)
{
    return button == Qt::LeftButton ||
           (button == Qt::RightButton &&
            getSettings()->timeoutReasonPromptOnRightClick.getValue());
}

class ModerationReasonPopup final : public DraggablePopup
{
public:
    ModerationReasonPopup(const QString &title, const QString &placeholder,
                          const QString &initialReason, bool showSendButton,
                          std::function<void(QString)> onSend,
                          QWidget *parent = nullptr)
        : DraggablePopup(true, parent)
        , showSendButton_(showSendButton)
        , onSend_(std::move(onSend))
    {
        this->setWindowTitle(title);
        this->setAttribute(Qt::WA_DeleteOnClose);
        this->setScaleIndependentSize(showSendButton ? QSize(360, 42)
                                                     : QSize(290, 42));

        auto layout = LayoutCreator<QWidget>(this->getLayoutContainer())
                          .setLayoutType<QHBoxLayout>();
        this->layout_ = layout.getElement();

        this->input_ = layout.emplace<QLineEdit>().getElement();
        this->input_->setPlaceholderText(placeholder);
        this->input_->setText(initialReason);
        this->input_->setMouseTracking(true);
        this->input_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        if (this->showSendButton_)
        {
            this->sendButton_ =
                layout.emplace<QPushButton>("Send").getElement();
            this->sendButton_->setSizePolicy(QSizePolicy::Fixed,
                                             QSizePolicy::Fixed);
            this->sendButton_->setCursor(Qt::PointingHandCursor);
            this->sendButton_->setMouseTracking(true);

            QObject::connect(this->sendButton_, &QPushButton::clicked, this,
                             [this] {
                                 this->send();
                             });
        }
        QObject::connect(this->input_, &QLineEdit::returnPressed, this, [this] {
            this->send();
        });

        this->applyScaledLayout();
    }

    void showCenteredAt(const QPoint &center)
    {
        this->show();
        this->moveTo(center - QPoint(this->width() / 2, this->height() / 2),
                     widgets::BoundsChecking::DesiredPosition);
    }

protected:
    void scaleChangedEvent(float scale) override
    {
        DraggablePopup::scaleChangedEvent(scale);
        this->applyScaledLayout();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape)
        {
            QTimer::singleShot(0, this, &QWidget::close);
            return;
        }

        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
            (!event->modifiers() ||
             event->modifiers().testFlag(Qt::KeypadModifier)))
        {
            this->send();
            return;
        }

        DraggablePopup::keyPressEvent(event);
    }

    void showEvent(QShowEvent *event) override
    {
        DraggablePopup::showEvent(event);

        this->input_->setFocus(Qt::PopupFocusReason);
        this->input_->selectAll();
    }

private:
    void applyScaledLayout()
    {
        const auto effectiveScale = std::max(0.75F, this->scale());
        const int marginX = std::max(4, int(6 * effectiveScale));
        const int marginY = std::max(2, int(4 * effectiveScale));
        const int spacing = std::max(4, int(6 * effectiveScale));
        const int controlHeight = std::max(22, int(24 * effectiveScale));

        this->layout_->setContentsMargins(marginX, marginY, marginX, marginY);
        this->layout_->setSpacing(spacing);

        const auto uiFont =
            getApp()->getFonts()->getFont(FontStyle::UiMedium, effectiveScale);
        const auto buttonFont = getApp()->getFonts()->getFont(
            FontStyle::UiMediumBold, effectiveScale);
        this->input_->setFont(uiFont);
        this->input_->setFixedHeight(controlHeight);
        if (this->sendButton_ != nullptr)
        {
            this->sendButton_->setFont(buttonFont);
            const QFontMetrics buttonMetrics(buttonFont);
            this->sendButton_->setFixedHeight(controlHeight);
            this->sendButton_->setMinimumWidth(
                buttonMetrics.horizontalAdvance("Send") +
                std::max(22, int(24 * effectiveScale)));
        }
    }

    void send()
    {
        if (this->sent_)
        {
            return;
        }
        this->sent_ = true;

        if (this->onSend_)
        {
            this->onSend_(this->input_->text());
        }
        QTimer::singleShot(0, this, &QWidget::close);
    }

    QHBoxLayout *layout_{};
    QLineEdit *input_{};
    QPushButton *sendButton_{};
    bool showSendButton_ = false;
    std::function<void(QString)> onSend_;
    bool sent_ = false;
};

QString hashUrl(const QString &url)
{
    QByteArray bytes;

    bytes.append(url.toUtf8());
    QByteArray hashBytes(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));

    return hashBytes.toHex();
}

constexpr qint64 FOLLOWING_STATUS_RETRY_INTERVAL_MS = 30'000;

QMutex &activeUsercardsMutex()
{
    static QMutex mutex;
    return mutex;
}

/// A badge in the usercard's badge strip, telling when the mouse is on it.
class UsercardBadgeLabel : public QLabel
{
public:
    using QLabel::QLabel;

    std::function<void(bool)> hovered;

protected:
    void enterEvent(QEnterEvent *event) override
    {
        QLabel::enterEvent(event);
        if (this->hovered)
        {
            this->hovered(true);
        }
    }

    void leaveEvent(QEvent *event) override
    {
        QLabel::leaveEvent(event);
        if (this->hovered)
        {
            this->hovered(false);
        }
    }
};

QList<QPointer<UserInfoPopup>> &activeUsercards()
{
    static QList<QPointer<UserInfoPopup>> cards;
    return cards;
}

void registerActiveUsercard(UserInfoPopup *popup)
{
    QMutexLocker locker(&activeUsercardsMutex());
    activeUsercards().append(popup);
}

void unregisterActiveUsercard(UserInfoPopup *popup)
{
    QMutexLocker locker(&activeUsercardsMutex());
    activeUsercards().removeAll(popup);
}

}  // namespace

namespace chatterino {

namespace {

QUrl tiktokProfileUrl(const QString &handle)
{
    return QUrl(QStringLiteral("https://www.tiktok.com/@") + handle);
}

}  // namespace

using namespace literals;

/// The user's Twitch profile banner, cropped to a wide strip
class UsercardBanner : public QWidget
{
public:
    explicit UsercardBanner(QWidget *parent)
        : QWidget(parent)
    {
        // As high as the JilTV banner, above the usercard or behind it
        this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        this->setFixedHeight(100);
    }

    /// Called whenever the banner is shown, hidden or resized
    void setOnVisibility(std::function<void()> onVisibility)
    {
        this->onVisibility_ = std::move(onVisibility);
    }

    void setVisible(bool visible) override
    {
        QWidget::setVisible(visible);
        if (this->onVisibility_)
        {
            this->onVisibility_();
        }
    }

    void setPixmap(QPixmap pixmap)
    {
        this->pixmap_ = std::move(pixmap);
        this->update();
    }

    bool hasPixmap() const
    {
        return !this->pixmap_.isNull();
    }

protected:
    void resizeEvent(QResizeEvent * /*event*/) override
    {
        // Like the JilTV banner: about 4:1 of the usercard's width
        const int h = std::clamp(qRound(this->width() / 4.0), 90, 150);
        if (this->height() != h)
        {
            this->setFixedHeight(h);
        }
        if (this->onVisibility_)
        {
            this->onVisibility_();
        }
    }

    void paintEvent(QPaintEvent * /*event*/) override
    {
        // Drawn into a layer that is rounded once at the end. Rounding each
        // step would leave a brighter line along the edge.
        const auto dpr = this->devicePixelRatioF();
        QPixmap layer((QSizeF(this->size()) * dpr).toSize());
        layer.setDevicePixelRatio(dpr);
        layer.fill(Qt::black);
        {
            QPainter p(&layer);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            if (!this->pixmap_.isNull())
            {
                const auto size = this->pixmap_.size().scaled(
                    this->size(), Qt::KeepAspectRatioByExpanding);
                QRect target(QPoint(0, 0), size);
                target.moveCenter(this->rect().center());
                p.drawPixmap(target, this->pixmap_);
            }

            if (getSettings()->usercardBannerDisplayMode ==
                QStringLiteral("background"))
            {
                // Darkened so the name stays readable, and fading out into
                // the usercard whatever its background is
                p.fillRect(this->rect(), QColor(0, 0, 0, 100));
                p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                QLinearGradient fade(0, 0, 0, this->height());
                fade.setColorAt(0.0, QColor(0, 0, 0, 235));
                fade.setColorAt(0.4, QColor(0, 0, 0, 125));
                fade.setColorAt(1.0, QColor(0, 0, 0, 0));
                p.fillRect(QRect({0, 0}, this->size() + QSize(1, 1)), fade);
            }
        }

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(this->rect()), 8, 8);
        painter.setClipPath(clip);
        painter.drawPixmap(0, 0, layer);
    }

private:
    QPixmap pixmap_;
    std::function<void()> onVisibility_;
};

/// The user's JilTV profile banner (Supporter perk): 5:2, a 600×240
/// animated WebP, shown whole at the top of the usercard. Who has one is
/// looked up in the background, so the source is asked again every second;
/// the widget hides itself while there is none. Played with QMovie, which
/// decodes frame by frame: a banner of up to 15 s has far more frames than
/// Image keeps in memory (20 MB decoded).
class JiltvUsercardBanner : public QWidget
{
public:
    /// `behind`: lies behind the profile header, dimmed and fading out;
    /// otherwise a strip of its own above the usercard
    JiltvUsercardBanner(QWidget *parent, bool behind)
        : QWidget(parent)
        , behind_(behind)
    {
        // A strip across the top of the header, behind the picture and the
        // first lines of details (like Twitch banners in background mode);
        // never makes the usercard taller
        this->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        this->hide();
        this->timer_.setInterval(1000);
        QObject::connect(&this->timer_, &QTimer::timeout, this, [this] {
            this->refresh();
        });
    }

    QSize sizeHint() const override
    {
        return {0, 0};
    }

    QSize minimumSizeHint() const override
    {
        return {0, 0};
    }

protected:
    void resizeEvent(QResizeEvent * /*event*/) override
    {
        // About 4:1 of the usercard's width, within sensible bounds; the
        // 5:2 image is cut to it from the middle
        const int h = std::clamp(qRound(this->width() / 4.0), 90, 150);
        if (this->height() != h)
        {
            this->setFixedHeight(h);
        }
        if (this->onChange_)
        {
            this->onChange_();
        }
    }

public:
    /// Called whenever the banner is shown, hidden or resized
    void setOnChange(std::function<void()> onChange)
    {
        this->onChange_ = std::move(onChange);
    }

    /// `source` gives the banner URL (empty: none); `onChanged` gets whether
    /// a banner is shown now.
    void setSource(std::function<QString()> source,
                   std::function<void(bool)> onChanged)
    {
        this->source_ = std::move(source);
        this->onChanged_ = std::move(onChanged);
        this->url_.clear();
        this->refresh();
        this->timer_.start();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        if (!this->movie_)
        {
            return;
        }
        const auto pixmap = this->movie_->currentPixmap();
        if (pixmap.isNull())
        {
            return;
        }
        // Drawn into a layer first, so its lower part can fade out into the
        // usercard whatever the theme's background is
        const auto dpr = this->devicePixelRatioF();
        QPixmap layer((QSizeF(this->size()) * dpr).toSize());
        layer.setDevicePixelRatio(dpr);
        layer.fill(Qt::transparent);
        {
            QPainter p(&layer);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            const auto size = pixmap.size().scaled(
                this->size(), Qt::KeepAspectRatioByExpanding);
            QRect target(QPoint(0, 0), size);
            target.moveCenter(this->rect().center());
            p.drawPixmap(target, pixmap);
            if (this->behind_)
            {
                // Dimmed so the name and details on top stay readable
                p.fillRect(this->rect(), QColor(0, 0, 0, 110));
                // Fades out over the lower half
                p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
                QLinearGradient fade(0, 0, 0, this->height());
                fade.setColorAt(0.0, QColor(0, 0, 0, 255));
                fade.setColorAt(0.45, QColor(0, 0, 0, 255));
                fade.setColorAt(1.0, QColor(0, 0, 0, 0));
                p.fillRect(QRect({0, 0}, this->size() + QSize(1, 1)), fade);
            }
        }
        // Rounded once at the end, see UsercardBanner
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(this->rect()), 8, 8);
        painter.setClipPath(clip);
        painter.drawPixmap(0, 0, layer);
    }

private:
    void refresh()
    {
        const auto url = this->source_ ? this->source_() : QString{};
        if (url == this->url_)
        {
            return;
        }
        this->url_ = url;
        this->clear();
        if (url.isEmpty())
        {
            return;
        }
        // Banners are at most 1.5 MB; anything far bigger isn't loaded
        constexpr qint64 maxBytes = qint64{4} * 1024 * 1024;
        QPointer<JiltvUsercardBanner> self(this);
        jiltv::uncachedAssetLoader().request({{
            .url = url,
            .complete =
                [self, url](jiltv::AssetResult result) {
                    runInGuiThread([self, url, result = std::move(result)] {
                        if (!result.ok() || !self || self->url_ != url ||
                            result.data.size() > maxBytes)
                        {
                            return;
                        }
                        self->play(result.data);
                    });
                },
            .wanted = {},
        }});
    }

    void play(const QByteArray &data)
    {
        this->clear();
        this->buffer_ = new QBuffer(this);
        this->buffer_->setData(data);
        this->buffer_->open(QIODevice::ReadOnly);
        this->movie_ = new QMovie(this->buffer_, "webp", this);
        if (!this->movie_->isValid())
        {
            this->clear();
            return;
        }
        this->movie_->setCacheMode(QMovie::CacheNone);
        QObject::connect(this->movie_, &QMovie::frameChanged, this, [this] {
            this->update();
        });
        this->movie_->start();
        this->show();
        if (this->onChange_)
        {
            this->onChange_();
        }
        if (this->onChanged_)
        {
            this->onChanged_(true);
        }
    }

    void clear()
    {
        const bool had = this->movie_ != nullptr;
        if (this->movie_)
        {
            this->movie_->stop();
            this->movie_->deleteLater();
            this->movie_ = nullptr;
        }
        if (this->buffer_)
        {
            this->buffer_->deleteLater();
            this->buffer_ = nullptr;
        }
        this->hide();
        if (had && this->onChange_)
        {
            this->onChange_();
        }
        if (had && this->onChanged_)
        {
            this->onChanged_(false);
        }
    }

    std::function<QString()> source_;
    std::function<void(bool)> onChanged_;
    std::function<void()> onChange_;
    bool behind_;
    QString url_;
    QBuffer *buffer_ = nullptr;
    QMovie *movie_ = nullptr;
    QTimer timer_;
};

UserInfoPopup::UserInfoPopup(bool closeAutomatically, Split *split)
    : DraggablePopup(closeAutomatically, split)
    , split_(split)
    , closeAutomatically_(closeAutomatically)
{
    registerActiveUsercard(this);

    this->followingStatusChangedConnection_ =
        std::make_unique<pajlada::Signals::ScopedConnection>(
            this->followingStatusChanged_.connect([this] {
                this->updateUsercardFollowButton();
            }));

    assert(split != nullptr &&
           "split being nullptr causes lots of bugs down the road");
    this->setWindowTitle("Usercard");

    HotkeyController::HotkeyMap actions{
        {"delete",
         [this](std::vector<QString>) -> QString {
             this->deleteLater();
             return "";
         }},
        {"scrollPage",
         [this](std::vector<QString> arguments) -> QString {
             if (arguments.size() == 0)
             {
                 qCWarning(chatterinoHotkeys)
                     << "scrollPage hotkey called without arguments!";
                 return "scrollPage hotkey called without arguments!";
             }
             auto direction = arguments.at(0);

             auto &scrollbar = this->ui_.latestMessages->getScrollBar();
             if (direction == "up")
             {
                 scrollbar.offset(-scrollbar.getPageSize());
             }
             else if (direction == "down")
             {
                 scrollbar.offset(scrollbar.getPageSize());
             }
             else
             {
                 qCWarning(chatterinoHotkeys) << "Unknown scroll direction";
             }
             return "";
         }},
        {"execModeratorAction",
         [this](std::vector<QString> arguments) -> QString {
             if (!this->shouldShowModerationActions())
             {
                 return "";
             }

             if (arguments.empty())
             {
                 return "execModeratorAction action needs an argument, which "
                        "moderation action to execute, see description in the "
                        "editor";
             }
             auto target = arguments.at(0);
             UsercardModerationRequest request;

             // these can't have /timeout/ buttons because they are not timeouts
             if (target == "ban")
             {
                 request.action = UsercardModerationAction::Ban;
                 request.reason = timeoutBanReason();
             }
             else if (target == "unban")
             {
                 request.action = UsercardModerationAction::Unban;
             }
             else
             {
                 // find and execute timeout button #TARGET

                 bool ok;
                 int buttonNum = target.toInt(&ok);
                 if (!ok)
                 {
                     return QString("Invalid argument for execModeratorAction: "
                                    "%1. Use "
                                    "\"ban\", \"unban\" or the number of the "
                                    "timeout "
                                    "button to execute")
                         .arg(target);
                 }

                 const auto &timeoutButtons =
                     getSettings()->timeoutButtons.getValue();
                 if (static_cast<int>(timeoutButtons.size()) < buttonNum ||
                     0 >= buttonNum)
                 {
                     return QString("Invalid argument for execModeratorAction: "
                                    "%1. Integer out of usable range: [1, %2]")
                         .arg(buttonNum,
                              static_cast<int>(timeoutButtons.size()));
                 }
                 const auto &button = timeoutButtons.at(buttonNum - 1);
                 request.action = UsercardModerationAction::Timeout;
                 request.durationSeconds = calculateTimeoutDuration(button);
                 request.reason = timeoutButtonReason(buttonNum - 1);
             }

             this->executeUsercardModerationAction(request);
             return "";
         }},
        {"pin",
         [this](std::vector<QString> /*arguments*/) -> QString {
             this->togglePinned();
             return "";
         }},
        {"openProfilePictureMenu",
         [this](std::vector<QString> /*arguments*/) -> QString {
             return this->showProfilePictureContextMenu();
         }},

        // these actions make no sense in the context of a usercard, so they aren't implemented
        {"reject", nullptr},
        {"accept", nullptr},
        {"openTab", nullptr},
        {"search", nullptr},
    };

    this->shortcuts_ = getApp()->getHotkeys()->shortcutsForCategory(
        HotkeyCategory::PopupWindow, actions, this);

    auto layers = LayoutCreator<QWidget>(this->getLayoutContainer())
                      .setLayoutType<QGridLayout>()
                      .withoutMargin();
    auto layout = layers.emplace<QVBoxLayout>();

    // Profile banners: the JilTV one, else the Twitch one, as the banner
    // settings choose
    const bool bannersShown = getSettings()->showUsercardBanners &&
                              (!getApp()->getStreamerMode()->isEnabled() ||
                               !getSettings()->streamerModeHideUsercardBanners);
    const bool bannerBehind = getSettings()->usercardBannerDisplayMode ==
                              QStringLiteral("background");
    // Created first so it paints below the header when behind it
    this->ui_.jiltvBanner = new JiltvUsercardBanner(this, bannerBehind);
    if (!bannerBehind)
    {
        layout->addWidget(this->ui_.jiltvBanner);
    }

    // IVR profile banner
    if (bannersShown && getSettings()->usercardBannerSource.getValue() !=
                            QStringLiteral("jiltvOnly"))
    {
        auto *ivrBanner = new UsercardBanner(this);
        ivrBanner->hide();

        this->ui_.ivrBanner = ivrBanner;

        if (getSettings()->usercardBannerDisplayMode !=
            QStringLiteral("background"))
        {
            layout->addWidget(ivrBanner);
        }
    }

    // Profile header
    auto *profileHeader = new QWidget(this);
    auto *headerLayout = new QGridLayout(profileHeader);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(0);

    // Banner behind profile header
    if (this->ui_.ivrBanner != nullptr &&
        getSettings()->usercardBannerDisplayMode ==
            QStringLiteral("background"))
    {
        headerLayout->addWidget(this->ui_.ivrBanner, 0, 0, Qt::AlignTop);
    }

    // JilTV profile banner (in place of the Twitch one) behind the whole
    // header: picture and details lie on it, the usercard keeps its height
    this->ui_.jiltvBanner->setFixedHeight(100);
    if (bannerBehind)
    {
        headerLayout->addWidget(this->ui_.jiltvBanner, 0, 0, Qt::AlignTop);
    }

    // first line
    auto *headLayout = new QHBoxLayout;
    headLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->addLayout(headLayout, 0, 0);
    // Holds the picture; on a banner it is at least as high as the banner, so
    // what follows the picture is below it
    auto *avatarArea = new QGridLayout;
    auto *avatarSpace = new QSpacerItem(0, 0);
    avatarArea->addItem(avatarSpace, 0, 0);
    // On a banner the picture and details keep off its rounded edges
    if (bannerBehind)
    {
        const auto updateSpace = [this, headLayout, avatarArea, avatarSpace] {
            const QWidget *banner = nullptr;
            if (!this->ui_.jiltvBanner->isHidden())
            {
                banner = this->ui_.jiltvBanner;
            }
            else if (this->ui_.ivrBanner != nullptr &&
                     !this->ui_.ivrBanner->isHidden())
            {
                banner = this->ui_.ivrBanner;
            }
            const int pad = banner != nullptr ? 10 : 0;
            headLayout->setContentsMargins(pad, pad, pad, pad);
            avatarSpace->changeSize(
                0, banner != nullptr ? banner->height() - pad : 0);
            avatarArea->invalidate();
        };
        this->ui_.jiltvBanner->setOnChange(updateSpace);
        if (this->ui_.ivrBanner != nullptr)
        {
            this->ui_.ivrBanner->setOnVisibility(updateSpace);
        }
    }

    auto head = LayoutCreator<QHBoxLayout>(headLayout);
    {
        auto avatarBox = head.emplace<QVBoxLayout>().withoutMargin();
        avatarBox->setAlignment(Qt::AlignTop);
        // avatar
        auto *avatarFrame = new QWidget(this);
        auto *avatarLayout = new QGridLayout(avatarFrame);
        avatarLayout->setContentsMargins(0, 0, 0, 0);
        avatarLayout->setSpacing(0);
        avatarArea->addWidget(avatarFrame, 0, 0, Qt::AlignTop);
        avatarBox->addLayout(avatarArea);

        auto *avatar = new PixmapButton(nullptr);
        this->ui_.avatarButton = avatar;
        avatar->setScaleIndependentSize(100, 100);
        avatar->setDim(DimButton::Dim::None);
        avatar->setRound(true);
        avatar->setMarginEnabled(false);
        avatarLayout->addWidget(avatar, 0, 0, Qt::AlignCenter);

        // A JilTV frame lies over the picture, which shrinks to fit inside
        this->ui_.avatarFrame = new AvatarFrameOverlay(avatarFrame);
        avatarLayout->addWidget(this->ui_.avatarFrame, 0, 0);
        QObject::connect(
            avatar, &Button::clicked, [this](Qt::MouseButton button) {
                if (this->isKick_)
                {
                    this->onKickProfilePictureClick(button);
                    return;
                }

                if (this->isTikTok_)
                {
                    if (button == Qt::LeftButton)
                    {
                        QDesktopServices::openUrl(
                            tiktokProfileUrl(this->tiktokHandle_));
                    }
                    return;
                }

                if (this->isYouTube_)
                {
                    if (button == Qt::LeftButton &&
                        !this->youtubeChannelId_.isEmpty())
                    {
                        QDesktopServices::openUrl(
                            QUrl(QStringLiteral("https://www.youtube.com/"
                                                "channel/") +
                                 this->youtubeChannelId_));
                    }
                    return;
                }

                QUrl channelURL("https://www.twitch.tv/" +
                                this->userName_.toLower());

                switch (button)
                {
                    case Qt::LeftButton: {
                        QDesktopServices::openUrl(channelURL);
                    }
                    break;

                    case Qt::RightButton: {
                        if (this->avatarUrl_.isEmpty())
                        {
                            return;
                        }
                        this->showProfilePictureContextMenu();
                    }
                    break;

                    default:;
                }
            });
        auto *bannedLabel = new QLabel("BANNED", avatarFrame);
        bannedLabel->setAlignment(Qt::AlignCenter);
        bannedLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        bannedLabel->setStyleSheet("QLabel { background: rgba(185, 28, 28, "
                                   "220); color: white; font-weight: 700; "
                                   "padding: 2px 6px; border-radius: 3px; }");
        bannedLabel->hide();
        avatarLayout->addWidget(bannedLabel, 0, 0,
                                Qt::AlignHCenter | Qt::AlignBottom);
        this->ui_.bannedAvatarLabel = bannedLabel;

        auto switchAv =
            avatarBox.emplace<LabelButton>(QString{}, nullptr, QSize{2, 2})
                .assign(&this->ui_.switchAvatars);
        switchAv->hide();
        QObject::connect(
            switchAv.getElement(), &LabelButton::leftClicked, [this] {
                if (!this->seventvAvatar_)
                {
                    this->ui_.switchAvatars->hide();
                    return;
                }
                this->isTwitchAvatarShown_ = !this->isTwitchAvatarShown_;
                if (this->isTwitchAvatarShown_)
                {
                    this->seventvAvatar_->stop();
                    this->ui_.avatarButton->setPixmap(this->avatarPixmap_);
                    this->ui_.switchAvatars->setText(
                        this->jiltvAvatarShown_ ? "Show JilTV" : "Show 7TV");
                }
                else
                {
                    this->ui_.avatarButton->setPixmap(
                        this->seventvAvatar_->currentPixmap());
                    this->seventvAvatar_->start();
                    this->ui_.switchAvatars->setText(u"Show " %
                                                     this->platformName());
                }
                this->updateAvatarUrl();
            });

        avatarBox->addSpacing(2);
        auto *followButton =
            new SvgButton(followButtonSource(false), this, {4, 4});
        followButton->hide();
        this->ui_.followButton = followButton;
        avatarBox->addWidget(followButton, 0, Qt::AlignHCenter);
        QObject::connect(followButton, &Button::leftClicked, this, [this] {
            this->toggleUsercardFollow();
        });

        auto vbox = head.emplace<QVBoxLayout>();
        {
            // items on the right
            {
                auto box = vbox.emplace<QHBoxLayout>()
                               .withoutMargin()
                               .withoutSpacing();

                this->ui_.nameLabel = addCopyableLabel(box, "Copy name");
                this->ui_.nameLabel->setFontStyle(FontStyle::UiMediumBold);
                this->ui_.nameLabel->setPadding(QMargins(8, 0, 1, 0));
                this->ui_.liveIndicator = new LiveIndicator;
                this->ui_.liveIndicator->hide();
                // addCopyableLabel adds the copy button last -> add the indicator before that
                box->insertWidget(box->count() - 1, this->ui_.liveIndicator);
                box->insertItem(box->count() - 1,
                                ScalingSpacerItem::horizontal(7));
                auto nameHistory =
                    box.emplace<LabelButton>("aka", this, QSize{4, 0})
                        .assign(&this->ui_.nameHistoryButton);
                nameHistory->setToolTip("Show name history");
                nameHistory->hide();
                QObject::connect(nameHistory.getElement(), &Button::leftClicked,
                                 this, [this] {
                                     this->showNameHistoryMenu();
                                 });
                auto vanity =
                    box.emplace<LabelButton>("vanity", this, QSize{4, 0})
                        .assign(&this->ui_.vanityLabel);
                vanity->setToolTip(
                    "View earned cosmetics from various services");
                vanity->hide();
                QObject::connect(vanity.getElement(), &Button::leftClicked,
                                 this, [this] {
                                     this->openVanityPage();
                                 });
                auto badges =
                    box.emplace<LabelButton>("badges", this, QSize{4, 0})
                        .assign(&this->ui_.badgesLabel);
                badges->setToolTip("View earned Twitch badges");
                badges->hide();
                QObject::connect(badges.getElement(), &Button::leftClicked,
                                 this, [this] {
                                     this->openBadgesDialog();
                                 });
                box->addSpacing(5);
                box->addStretch(1);

                this->ui_.localizedNameLabel =
                    addCopyableLabel(box, "Copy localized name",
                                     &this->ui_.localizedNameCopyButton);
                this->ui_.localizedNameLabel->setFontStyle(
                    FontStyle::UiMediumBold);
                box->addSpacing(5);
                box->addStretch(1);

                auto palette = QPalette();
                palette.setColor(QPalette::WindowText, QColor("#aaa"));
                this->ui_.userIDLabel = addCopyableLabel(box, "Copy ID");
                this->ui_.userIDLabel->setPalette(palette);

                this->ui_.localizedNameLabel->setVisible(false);
                this->ui_.localizedNameCopyButton->setVisible(false);

                // button to pin the window (only if we close automatically)
                if (this->closeAutomatically_)
                {
                    box->addWidget(this->createPinButton());
                }

                QPointer<UserInfoPopup> self(this);
                this->currentUserChangedConnection_ =
                    getApp()->getAccounts()->twitch.currentUserChanged.connect(
                        [self] {
                            runInGuiThread([self] {
                                if (!self)
                                {
                                    return;
                                }

                                if (!self->isKick_ && self->underlyingChannel_)
                                {
                                    if (auto *twitchChannel =
                                            dynamic_cast<TwitchChannel *>(
                                                self->underlyingChannel_.get()))
                                    {
                                        twitchChannel->refreshLeadModStatus();
                                    }
                                }

                                if (!self->isKick_ &&
                                    (!self->userName_.isEmpty() ||
                                     !self->userId_.isEmpty()))
                                {
                                    self->resetUsercardInfoRows();
                                    self->updateUserData();
                                }

                                if (!self->isKick_ &&
                                    !self->userId_.isEmpty() &&
                                    getSettings()->showFollowButtonInUsercard)
                                {
                                    self->refreshFollowingStatus(true);
                                }
                                self->updateUsercardFollowButton();
                                self->userStateChanged_.invoke();
                            });
                        });
            }

            // items on the left
            {
                auto *strip = new QWidget(this);
                auto *stripLayout = new QHBoxLayout(strip);
                stripLayout->setContentsMargins(0, 0, 0, 0);
                stripLayout->setSpacing(4);
                strip->hide();
                this->ui_.badgeStrip = strip;
                vbox->addWidget(strip);
            }
            if (getSettings()->showPronouns)
            {
                vbox.emplace<Label>(TEXT_PRONOUNS.arg(TEXT_LOADING))
                    .assign(&this->ui_.pronounsLabel);
            }
            vbox.emplace<Label>(TEXT_FOLLOWERS.arg(""))
                .assign(&this->ui_.followerCountLabel);
            vbox.emplace<Label>(TEXT_CREATED.arg(""))
                .assign(&this->ui_.createdDateLabel);
            vbox.emplace<Label>("").assign(&this->ui_.lastLiveLabel);
            createUsercardColorRow(vbox, &this->ui_.userColorRow,
                                   &this->ui_.userColorSwatch,
                                   &this->ui_.userColorLabel);
            if (auto *colorRow =
                    dynamic_cast<ClickableColorRow *>(this->ui_.userColorRow))
            {
                QObject::connect(colorRow, &Button::leftClicked, this, [this] {
                    const auto color =
                        this->ui_.userColorRow->property("copy-color")
                            .toString();
                    if (color.isEmpty())
                    {
                        return;
                    }

                    crossPlatformCopy(color);
                    const auto message =
                        QString("Copied user color %1").arg(color);
                    QToolTip::showText(QCursor::pos(), message, this);
                    if (this->channel_)
                    {
                        this->channel_->addSystemMessage(message);
                    }
                });
            }
            Button *seventvPaintNameButton = nullptr;
            createUsercardPaintRow(vbox, &this->ui_.seventvPaintRow,
                                   &this->ui_.seventvPaintPixmapLabel,
                                   &seventvPaintNameButton,
                                   &this->ui_.seventvPaintHideButton);
            QObject::connect(
                this->ui_.seventvPaintHideButton, &Button::leftClicked, this,
                [this] {
                    if (!this->seventvPaint_ ||
                        this->seventvPaint_->id.isEmpty())
                    {
                        return;
                    }

                    auto *paints = getApp()->getSeventvPaints();
                    if (paints->isPaintHidden(this->seventvPaint_->id))
                    {
                        paints->unhidePaint(this->seventvPaint_->id);
                    }
                    else
                    {
                        paints->hidePaint(this->seventvPaint_->id,
                                          this->seventvPaint_->name);
                    }
                });
            if (seventvPaintNameButton)
            {
                QObject::connect(
                    seventvPaintNameButton, &Button::leftClicked, this, [this] {
                        // The page is about 7TV paints.
                        if (!this->seventvPaint_ ||
                            this->seventvPaint_->id.isEmpty() ||
                            this->seventvPaint_->sourceName() != u"7TV")
                        {
                            return;
                        }

                        const auto encodedID = QString::fromLatin1(
                            QUrl::toPercentEncoding(this->seventvPaint_->id));
                        QDesktopServices::openUrl(
                            QUrl(SEVENTV_PAINT_PAGE.toString() + encodedID));
                    });
            }
            vbox.emplace<Label>("").assign(&this->ui_.statusLabel);
            vbox.emplace<Label>("").assign(&this->ui_.chatterCountLabel);
            createUsercardStatusRow(vbox, &this->ui_.followageRow,
                                    &this->ui_.followageIcon,
                                    &this->ui_.followageLabel);
            createUsercardStatusRow(vbox, &this->ui_.subageRow,
                                    &this->ui_.subageIcon,
                                    &this->ui_.subageLabel);
            createUsercardStatusRow(vbox, &this->ui_.subGiftRow,
                                    &this->ui_.subGiftIcon,
                                    &this->ui_.subGiftLabel);

            auto applyPopupVisibility = [this] {
                auto *settings = getSettings();
                if (this->ui_.chatterCountLabel)
                {
                    this->ui_.chatterCountLabel->setVisible(
                        settings->showUsercardChatterCount &&
                        settings->showUserinfoPopupChatters.getValue());
                }
                if (this->ui_.lastLiveLabel)
                {
                    this->ui_.lastLiveLabel->setVisible(
                        settings->showUsercardLastLive &&
                        settings->showUserinfoPopupLastLive.getValue());
                }
                if (this->ui_.userColorRow)
                {
                    this->ui_.userColorRow->setVisible(
                        settings->showUsercardColor &&
                        settings->showUserinfoPopupColor.getValue());
                }
            };

            applyPopupVisibility();
            getSettings()->showUserinfoPopupChatters.connect(
                [applyPopupVisibility](auto) {
                    applyPopupVisibility();
                },
                this->signalHolder_, false);
            getSettings()->showUserinfoPopupLastLive.connect(
                [applyPopupVisibility](auto) {
                    applyPopupVisibility();
                },
                this->signalHolder_, false);
            getSettings()->showUserinfoPopupColor.connect(
                [applyPopupVisibility](auto) {
                    applyPopupVisibility();
                },
                this->signalHolder_, false);
        }
    }

    layout->addWidget(profileHeader);
    layout.emplace<Line>(false);

    // second line
    auto user = layout.emplace<QHBoxLayout>().withoutMargin();
    {
        user->addStretch(1);

        user.emplace<QCheckBox>("Block").assign(&this->ui_.block);
        user.emplace<QCheckBox>("Ignore highlights")
            .assign(&this->ui_.ignoreHighlights);
        // visibility of this is updated in setData

        user.emplace<LabelButton>("&Notes", this).assign(&this->ui_.notesAdd);
        auto whisper = user.emplace<LabelButton>("&Whisper", this)
                           .assign(&this->ui_.whisperLabel);
        auto usercard = user.emplace<LabelButton>("&Usercard", this)
                            .assign(&this->ui_.usercardLabel);
        auto userlogs = user.emplace<LabelButton>("&Logs", this)
                            .assign(&this->ui_.userlogsLabel);
        userlogs->hide();
        auto sevenTVUser = user.emplace<LabelButton>("7TV", this)
                               .assign(&this->ui_.sevenTVUserLabel);
        sevenTVUser->setToolTip("Checking 7TV profile...");
        sevenTVUser->setEnabled(false);
        sevenTVUser->hide();
        auto rolesView = user.emplace<LabelButton>("Roles", this)
                             .assign(&this->ui_.rolesViewLabel);
        rolesView->setToolTip("View roles and channels");
        rolesView->hide();
        auto roles = user.emplace<LabelButton>("Manage roles", this)
                         .assign(&this->ui_.rolesLabel);
        roles->setToolTip("Manage editor and lead mod roles");
        roles->hide();
        auto mod = user.emplace<PixmapButton>(this);
        mod->setPixmap(
            modernstyle::resource(getResources().buttons.mod, "mod"));
        mod->setScaleIndependentSize(30, 30);
        auto unmod = user.emplace<PixmapButton>(this);
        unmod->setPixmap(
            modernstyle::resource(getResources().buttons.unmod, "unmod"));
        unmod->setScaleIndependentSize(30, 30);
        auto vip = user.emplace<PixmapButton>(this);
        vip->setPixmap(
            modernstyle::resource(getResources().buttons.vip, "vip"));
        vip->setScaleIndependentSize(30, 30);
        auto unvip = user.emplace<PixmapButton>(this);
        unvip->setPixmap(
            modernstyle::resource(getResources().buttons.unvip, "unvip"));
        unvip->setScaleIndependentSize(30, 30);

        user->addStretch(1);

        auto openWhisper = [this] {
            if (this->userName_.isEmpty() || this->split_ == nullptr ||
                this->isYouTube_ || this->isTikTok_ || this->isKick_)
            {
                return;
            }

            this->split_->getInput().setWhisperTarget(this->userName_);
            this->split_->window()->activateWindow();
            this->split_->setFocus(Qt::MouseFocusReason);
        };
        QObject::connect(whisper.getElement(), &Button::leftClicked, this,
                         openWhisper);
        this->registerMnemonicButton(this->ui_.whisperLabel, Qt::Key_W,
                                     openWhisper);

        auto openUsercard = [this] {
            MessagePlatform platform =
                this->isYouTube_  ? MessagePlatform::YouTube
                : this->isTikTok_ ? MessagePlatform::TikTok
                : this->isKick_   ? MessagePlatform::Kick
                                  : MessagePlatform::AnyOrTwitch;
            QString channelName = this->underlyingChannel_
                                      ? this->underlyingChannel_->getName()
                                      : QString();
            UserInfoPopup::openUserChannelAction(
                this->isTikTok_ ? this->tiktokHandle_ : this->userName_,
                platform, channelName, this->youtubeChannelId_);
        };
        QObject::connect(usercard.getElement(), &Button::leftClicked,
                         openUsercard);
        this->registerMnemonicButton(this->ui_.usercardLabel, Qt::Key_U,
                                     openUsercard);

        auto openLogs = [this] {
            if (!this->underlyingChannel_)
            {
                return;
            }

            if (!getSettings()->loadOlderMessagesFromPublicLogs)
            {
                // Nothing is loaded from the public logs then: open their
                // page in the browser instead.
                QUrl url("https://lurkology.com/logs");
                QUrlQuery query;
                query.addQueryItem("c", this->underlyingChannel_->getName());
                query.addQueryItem("u", this->userName_);
                url.setQuery(query);
                QDesktopServices::openUrl(url);
                return;
            }

            this->setUsercardLogsShown(!this->usercardLogsShown_);
        };
        QObject::connect(userlogs.getElement(), &Button::leftClicked, openLogs);
        this->registerMnemonicButton(this->ui_.userlogsLabel, Qt::Key_L,
                                     openLogs);

        auto openSevenTVUser = [this] {
            if (!this->jiltvUserID_.isEmpty() &&
                getSettings()->showJiltvUsercardButton)
            {
                QDesktopServices::openUrl(
                    QUrl(QStringLiteral("https://jiltv.app/users/") +
                         this->jiltvUserID_));
                return;
            }
            if (this->seventvUserID_.isEmpty())
            {
                this->refreshSevenTVUserButtonVisibility();
                return;
            }

            QDesktopServices::openUrl(
                QUrl(SEVENTV_USER_PAGE % this->seventvUserID_));
        };
        QObject::connect(sevenTVUser.getElement(), &Button::leftClicked,
                         openSevenTVUser);
        this->registerMnemonicButton(this->ui_.sevenTVUserLabel, Qt::Key_V,
                                     openSevenTVUser);

        auto openRoleMenu = [this] {
            this->showRoleManagementMenu();
        };
        QObject::connect(roles.getElement(), &Button::leftClicked,
                         openRoleMenu);
        this->registerMnemonicButton(this->ui_.rolesLabel, Qt::Key_R,
                                     openRoleMenu);

        auto toggleRolesView = [this] {
            this->setUsercardRolesShown(!this->usercardRolesShown_);
        };
        QObject::connect(rolesView.getElement(), &Button::leftClicked,
                         toggleRolesView);

        QObject::connect(mod.getElement(), &Button::leftClicked, [this] {
            QString value = "/mod " + this->userName_;
            value = getApp()->getCommands()->execCommand(
                value, this->underlyingChannel_, false);
            this->underlyingChannel_->sendMessage(value);
        });
        QObject::connect(unmod.getElement(), &Button::leftClicked, [this] {
            QString value = "/unmod " + this->userName_;
            value = getApp()->getCommands()->execCommand(
                value, this->underlyingChannel_, false);
            this->underlyingChannel_->sendMessage(value);
        });
        QObject::connect(vip.getElement(), &Button::leftClicked, [this] {
            QString value = "/vip " + this->userName_;
            value = getApp()->getCommands()->execCommand(
                value, this->underlyingChannel_, false);
            this->underlyingChannel_->sendMessage(value);
        });
        QObject::connect(unvip.getElement(), &Button::leftClicked, [this] {
            QString value = "/unvip " + this->userName_;
            value = getApp()->getCommands()->execCommand(
                value, this->underlyingChannel_, false);
            this->underlyingChannel_->sendMessage(value);
        });

        // userstate
        // We can safely ignore this signal connection since this is a private signal, and
        // we only connect once
        std::ignore = this->userStateChanged_.connect([this, mod, unmod, vip,
                                                       unvip, roles]() mutable {
            TwitchChannel *twitchChannel =
                dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());

            bool visibilityModButtons = false;

            if (twitchChannel)
            {
                bool isMyself =
                    QString::compare(getApp()
                                         ->getAccounts()
                                         ->twitch.getCurrent()
                                         ->getUserName(),
                                     this->userName_, Qt::CaseInsensitive) == 0;

                const bool canManageRoles =
                    twitchChannel->isBroadcaster() ||
                    (getSettings()->showLeadModRoleButtons &&
                     twitchChannel->isLeadMod());

                visibilityModButtons =
                    canManageRoles && !isMyself && !this->isBroadcaster_;
            }
            mod->setVisible(visibilityModButtons);
            unmod->setVisible(visibilityModButtons);
            vip->setVisible(visibilityModButtons);
            unvip->setVisible(visibilityModButtons);
            roles->setVisible(this->canShowRoleManagementMenu());
        });
    }

    auto notesPreview = layout.emplace<MarkdownLabel>(this, QString())
                            .assign(&this->ui_.notesPreview);
    notesPreview->setVisible(false);
    notesPreview->setShouldElide(true);

    auto lineMod = layout.emplace<Line>(false);

    // third line
    auto moderation = layout.emplace<QHBoxLayout>().withoutMargin();
    {
        auto timeout = moderation.emplace<TimeoutWidget>().assign(
            &this->ui_.timeoutWidget);

        // We can safely ignore this signal connection since this is a private signal, and
        // we only connect once
        std::ignore =
            this->userStateChanged_.connect([this, lineMod, timeout]() mutable {
                const bool moderation = this->shouldShowModerationActions();
                const bool cross = this->crossActionAvailable();
                lineMod->setVisible(moderation || cross);
                timeout->setModerationVisible(moderation);
                timeout->setCrossVisible(cross);
                timeout->setVisible(moderation || cross);
            });
        getSettings()->showCrossActionsInUnmoderatedChannels.connect(
            [this](bool, auto) {
                this->userStateChanged_.invoke();
            },
            this->signalHolder_, false);

        // We can safely ignore this signal connection since we own the button, and
        // the button will always be destroyed before the UserInfoPopup
        std::ignore = timeout->buttonClicked.connect(
            [this](const UsercardModerationRequest &request) {
                if (request.promptForReason)
                {
                    this->showUsercardModerationReasonPopup(request);
                    return;
                }

                this->executeUsercardModerationAction(request);
            });
        std::ignore = timeout->crossActionClicked.connect([this](bool ban) {
            this->runCrossAction(ban ? QStringLiteral("/crossban")
                                     : QStringLiteral("/crossunban"));
        });
    }

    layout.emplace<Line>(false);

    // fourth line (last messages)
    auto logs = layout.emplace<QVBoxLayout>().withoutMargin();
    {
        this->ui_.noMessagesLabel = new Label("No recent messages");
        this->ui_.noMessagesLabel->setVisible(false);
        this->ui_.noMessagesLabel->setSizePolicy(QSizePolicy::Expanding,
                                                 QSizePolicy::Expanding);

        this->ui_.latestMessages =
            new ChannelView(this, this->split_, ChannelView::Context::UserCard,
                            getSettings()->scrollbackUsercardLimit);
        this->ui_.latestMessages->setMinimumSize(400, 275);
        this->ui_.latestMessages->setSizePolicy(QSizePolicy::Expanding,
                                                QSizePolicy::Expanding);

        auto loadMore =
            new LabelButton("Load more messages", this, QSize{8, 2});
        loadMore->setVisible(false);
        loadMore->setToolTip(
            "Load older messages (Twitch mod logs or public logs)");
        this->ui_.loadMoreMessages = loadMore;

        QObject::connect(loadMore, &Button::leftClicked, this, [this] {
            this->requestMoreUsercardMessages(true);
        });
        this->usercardScrollConnection_ =
            std::make_unique<pajlada::Signals::ScopedConnection>(
                this->ui_.latestMessages->getScrollBar()
                    .getDesiredValueChanged()
                    .connect([this] {
                        this->maybeLoadMoreUsercardMessagesFromScroll();
                    }));

        logs->addWidget(this->ui_.loadMoreMessages);
        logs->setAlignment(this->ui_.loadMoreMessages, Qt::AlignHCenter);
        QVBoxLayout *content = logs.getElement();
        if (modernstyle::enabled())
        {
            auto *card = new QFrame(this);
            card->setObjectName("usercardMessages");
            card->setStyleSheet(
                QStringLiteral("QFrame#usercardMessages { background: %1; "
                               "border: none; border-radius: 12px; }")
                    .arg(this->theme->splits.background.name()));
            content = new QVBoxLayout(card);
            content->setContentsMargins(8, 8, 8, 8);
            logs->addSpacing(4);
            logs->addWidget(card, 1);
        }
        content->addWidget(this->ui_.noMessagesLabel);
        content->addWidget(this->ui_.latestMessages);

        this->ui_.logsView = new UsercardLogsView(this->split_, this);
        this->ui_.logsView->setMinimumSize(400, 275);
        this->ui_.logsView->hide();
        content->addWidget(this->ui_.logsView);

        this->ui_.rolesView = new UsercardRolesView(this);
        this->ui_.rolesView->setMinimumSize(400, 275);
        this->ui_.rolesView->hide();
        content->addWidget(this->ui_.rolesView);
        content->setAlignment(this->ui_.noMessagesLabel, Qt::AlignHCenter);
    }

    // size grip
    if (closeAutomatically)
    {
        layers->addWidget(new InvisibleSizeGrip(this), 0, 0,
                          Qt::AlignRight | Qt::AlignBottom);
    }

    if (modernstyle::enabled())
    {
        user->setSpacing(2);
        const std::initializer_list<LabelButton *> actions{
            this->ui_.notesAdd,         this->ui_.whisperLabel,
            this->ui_.usercardLabel,    this->ui_.userlogsLabel,
            this->ui_.sevenTVUserLabel, this->ui_.rolesViewLabel,
            this->ui_.rolesLabel,       this->ui_.loadMoreMessages,
        };
        for (auto *button : actions)
        {
            button->setPadding({11, 7});
            button->setFilled(true);
        }

        QPalette muted;
        muted.setColor(QPalette::WindowText,
                       modernstyle::colors(*this->theme).mutedText);
        const std::initializer_list<Label *> details{
            this->ui_.pronounsLabel,     this->ui_.followerCountLabel,
            this->ui_.createdDateLabel,  this->ui_.lastLiveLabel,
            this->ui_.userColorLabel,    this->ui_.statusLabel,
            this->ui_.chatterCountLabel, this->ui_.followageLabel,
            this->ui_.subageLabel,       this->ui_.subGiftLabel,
        };
        for (auto *label : details)
        {
            if (label != nullptr)
            {
                label->setPalette(muted);
            }
        }
    }

    this->installEvents();
    this->updateUsercardStatusIcons();
    // Animated badges in the strip move along with the ones in the chat.
    this->signalHolder_.managedConnect(
        getApp()->getEmotes()->getGIFTimer()->signal, [this] {
            for (const auto &[label, image] : this->usercardAnimatedBadges_)
            {
                if (label)
                {
                    this->setUsercardBadgePixmap(label, image);
                }
            }
        });
    std::ignore = this->userStateChanged_.connect([this] {
        this->updateUsercardBadges();
        // The roles view may have been opened before the user's ID was known.
        if (this->usercardRolesShown_)
        {
            this->ui_.rolesView->setTarget(this->userId_, this->userName_);
        }
        this->updateLoadMoreMessagesButton();
    });
    this->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Policy::Ignored);
}

void UserInfoPopup::themeChangedEvent()
{
    BaseWindow::themeChangedEvent();

    for (auto &&child : this->findChildren<QCheckBox *>())
    {
        child->setFont(
            getApp()->getFonts()->getFont(FontStyle::UiMedium, this->scale()));
    }

    this->updateUsercardStatusIcons();

    if (this->seventvPaint_)
    {
        this->updateSeventvPaintPixmap();
    }
}

namespace {

/// Parses "a,b" as written by rememberPosition and rememberSize.
std::optional<QPoint> parseIntPair(const QString &text)
{
    const auto parts = text.split(u',');
    bool okA = false;
    bool okB = false;
    if (parts.size() != 2)
    {
        return std::nullopt;
    }
    const QPoint pair(parts[0].toInt(&okA), parts[1].toInt(&okB));
    return okA && okB ? std::optional(pair) : std::nullopt;
}

std::optional<QSize> rememberedSize()
{
    if (!getSettings()->rememberUsercardGeometry)
    {
        return std::nullopt;
    }
    const auto size = parseIntPair(getSettings()->lastUsercardSize);
    return size ? std::optional(QSize(size->x(), size->y())) : std::nullopt;
}

/// Where the next usercard opens: where the user left the last one, or next
/// to the usercards that are already there.
std::optional<QPoint> rememberedPosition(const UserInfoPopup *opening)
{
    if (!getSettings()->rememberUsercardGeometry)
    {
        return std::nullopt;
    }
    auto position = parseIntPair(getSettings()->lastUsercardPosition);
    if (!position)
    {
        return std::nullopt;
    }

    constexpr int gap = 8;
    constexpr int samePlace = 24;
    QMutexLocker locker(&activeUsercardsMutex());
    const auto &cards = activeUsercards();
    // Each pass moves past one card, so this many passes are enough.
    for (qsizetype pass = 0; pass < cards.size(); ++pass)
    {
        const auto taken = std::ranges::find_if(cards, [&](const auto &card) {
            return card && card != opening && card->isVisible() &&
                   (card->pos() - *position).manhattanLength() < samePlace;
        });
        if (taken == cards.end())
        {
            break;
        }
        position->setX((*taken)->x() + (*taken)->width() + gap);
    }
    return position;
}

}  // namespace

void UserInfoPopup::scaleChangedEvent(float scale)
{
    this->themeChangedEvent();

    if (this->ui_.followButton != nullptr)
    {
        const int buttonSize = std::max(1, int(28 * scale));
        this->ui_.followButton->setFixedSize(buttonSize, buttonSize);
    }

    QTimer::singleShot(20, this, [this] {
        auto geo = this->geometry();
        geo.setWidth(10);
        geo.setHeight(10);

        this->setGeometry(geo);
        if (rememberedSize())
        {
            this->fitToContent();
        }
    });
}

void UserInfoPopup::moveTo(QPoint point, widgets::BoundsChecking mode)
{
    if (const auto remembered = rememberedPosition(this))
    {
        BaseWindow::moveTo(*remembered,
                           widgets::BoundsChecking::DesiredPosition);
        return;
    }
    BaseWindow::moveTo(point, mode);
}

void UserInfoPopup::showAndMoveTo(QPoint point, widgets::BoundsChecking mode)
{
    if (const auto remembered = rememberedPosition(this))
    {
        BaseWindow::showAndMoveTo(*remembered,
                                  widgets::BoundsChecking::DesiredPosition);
        return;
    }
    BaseWindow::showAndMoveTo(point, mode);
}

void UserInfoPopup::fitToContent()
{
    const auto remembered = rememberedSize();
    if (!remembered)
    {
        this->adjustSize();
        return;
    }
    this->resize(remembered->expandedTo(this->sizeHint()));
}

void UserInfoPopup::rememberPosition()
{
    if (!getSettings()->rememberUsercardGeometry)
    {
        return;
    }
    getSettings()->lastUsercardPosition =
        u"%1,%2"_s.arg(this->x()).arg(this->y());
}

void UserInfoPopup::rememberSize()
{
    if (!getSettings()->rememberUsercardGeometry)
    {
        return;
    }
    getSettings()->lastUsercardSize =
        u"%1,%2"_s.arg(this->width()).arg(this->height());
}

void UserInfoPopup::showEvent(QShowEvent *event)
{
    DraggablePopup::showEvent(event);
    if (rememberedSize())
    {
        this->fitToContent();
    }
}

// Windows tells us when the user starts and stops dragging or resizing the
// window. Elsewhere, changes while the mouse button is down are the user's.
#ifdef Q_OS_WIN
bool UserInfoPopup::nativeEvent(const QByteArray &eventType, void *message,
                                qintptr *result)
{
    const auto *msg = static_cast<MSG *>(message);
    if (msg->message == WM_ENTERSIZEMOVE)
    {
        this->geometryBeforeUserChange_ = this->geometry();
    }
    else if (msg->message == WM_EXITSIZEMOVE &&
             this->geometryBeforeUserChange_.isValid())
    {
        if (this->size() != this->geometryBeforeUserChange_.size())
        {
            this->rememberSize();
        }
        else if (this->pos() != this->geometryBeforeUserChange_.topLeft())
        {
            this->rememberPosition();
        }
        this->geometryBeforeUserChange_ = {};
    }
    return DraggablePopup::nativeEvent(eventType, message, result);
}
#endif

void UserInfoPopup::moveEvent(QMoveEvent *event)
{
    DraggablePopup::moveEvent(event);
#ifndef Q_OS_WIN
    if (this->isVisible() &&
        QGuiApplication::mouseButtons().testFlag(Qt::LeftButton))
    {
        this->rememberPosition();
    }
#endif
}

void UserInfoPopup::resizeEvent(QResizeEvent *event)
{
    DraggablePopup::resizeEvent(event);
#ifndef Q_OS_WIN
    if (this->isVisible() &&
        QGuiApplication::mouseButtons().testFlag(Qt::LeftButton))
    {
        this->rememberSize();
    }
#endif
}

void UserInfoPopup::windowDeactivationEvent()
{
    if (this->editUserNotesDialog_.isNull() ||
        !this->editUserNotesDialog_->isVisible())
    {
        BaseWindow::windowDeactivationEvent();
    }
}

void UserInfoPopup::registerMnemonicButton(LabelButton *button, int key,
                                           std::function<void()> action)
{
    if (button == nullptr)
    {
        return;
    }

    this->mnemonicActions_[key] = {
        std::move(action),
        [button] {
            return button->isVisible() && button->isEnabled();
        },
    };
}

void UserInfoPopup::keyPressEvent(QKeyEvent *event)
{
    const auto modifiers = event->modifiers() & ~Qt::KeypadModifier;
    if (modifiers == Qt::NoModifier || modifiers == Qt::AltModifier)
    {
        auto it = this->mnemonicActions_.find(event->key());
        if (it != this->mnemonicActions_.end())
        {
            const auto &[action, canRun] = it->second;
            if (!canRun || canRun())
            {
                action();
                event->accept();
                return;
            }
        }
    }

    DraggablePopup::keyPressEvent(event);
}

void UserInfoPopup::installEvents()
{
    std::shared_ptr<bool> ignoreNext = std::make_shared<bool>(false);

    // block
    QObject::connect(
        this->ui_.block, &QCheckBox::stateChanged,
        [this](int newState) mutable {
            if (this->isKick_ || this->isYouTube_ || this->isTikTok_)
            {
                return;
            }

            auto currentUser = getApp()->getAccounts()->twitch.getCurrent();

            const auto reenableBlockCheckbox = [this] {
                this->ui_.block->setEnabled(true);
            };

            if (!this->ui_.block->isEnabled())
            {
                reenableBlockCheckbox();
                return;
            }

            if (newState == Qt::Unchecked)
            {
                this->ui_.block->setEnabled(false);

                getApp()->getAccounts()->twitch.getCurrent()->unblockUser(
                    this->userId_, this->userName_, this,
                    [this, reenableBlockCheckbox, currentUser] {
                        this->channel_->addSystemMessage(
                            QString("You successfully unblocked user %1")
                                .arg(this->userName_));
                        reenableBlockCheckbox();
                    },
                    [this, reenableBlockCheckbox] {
                        this->channel_->addSystemMessage(
                            QString("User %1 couldn't be unblocked, an unknown "
                                    "error occurred!")
                                .arg(this->userName_));
                        reenableBlockCheckbox();
                    });
                return;
            }

            if (newState == Qt::Checked)
            {
                this->ui_.block->setEnabled(false);

                bool wasPinned = this->ensurePinned();
                auto btn = QMessageBox::warning(
                    this, u"Blocking " % this->userName_,
                    u"Blocking %1 can cause unintended side-effects like unfollowing.\n\n"_s
                    "Are you sure you want to block %1?".arg(this->userName_),
                    QMessageBox::Yes | QMessageBox::Cancel,
                    QMessageBox::Cancel);
                if (wasPinned)
                {
                    this->togglePinned();
                }
                if (btn != QMessageBox::Yes)
                {
                    reenableBlockCheckbox();
                    QSignalBlocker blocker(this->ui_.block);
                    this->ui_.block->setCheckState(Qt::Unchecked);
                    return;
                }

                getApp()->getAccounts()->twitch.getCurrent()->blockUser(
                    this->userId_, this->userName_, this,
                    [this, reenableBlockCheckbox, currentUser] {
                        this->channel_->addSystemMessage(
                            QString("You successfully blocked user %1")
                                .arg(this->userName_));
                        reenableBlockCheckbox();
                    },
                    [this, reenableBlockCheckbox] {
                        this->channel_->addSystemMessage(
                            QString("User %1 couldn't be blocked, an "
                                    "unknown error occurred!")
                                .arg(this->userName_));
                        reenableBlockCheckbox();
                    });
                return;
            }

            qCWarning(chatterinoWidget)
                << "Unexpected check-state when blocking" << this->userName_
                << QMetaEnum::fromType<Qt::CheckState>().valueToKey(newState);
        });

    // ignore highlights
    QObject::connect(
        this->ui_.ignoreHighlights, &QCheckBox::clicked,
        [this](bool checked) mutable {
            this->ui_.ignoreHighlights->setEnabled(false);

            if (checked)
            {
                getSettings()->blacklistedUsers.insert(
                    HighlightBlacklistUser{this->userName_, false});
                this->ui_.ignoreHighlights->setEnabled(true);
            }
            else
            {
                const auto &vector = getSettings()->blacklistedUsers.raw();

                for (int i = 0; i < static_cast<int>(vector.size()); i++)
                {
                    if (this->userName_ ==
                        vector[static_cast<size_t>(i)].getPattern())
                    {
                        getSettings()->blacklistedUsers.removeAt(i);
                        i--;
                    }
                }
                if (getSettings()->isBlacklistedUser(this->userName_))
                {
                    this->ui_.ignoreHighlights->setToolTip(
                        "Name matched by regex");
                }
                else
                {
                    this->ui_.ignoreHighlights->setEnabled(true);
                }
            }
        });

    // user notes
    auto openNotes = [this]() mutable {
        if (this->editUserNotesDialog_.isNull())
        {
            this->editUserNotesDialog_ = new EditUserNotesDialog(this);
            // ignoring since it the dialog is only used in this instance
            std::ignore = this->editUserNotesDialog_->onOk.connect(
                [userId = this->userId_](const QString &newNotes) {
                    getApp()->getUserData()->setUserNotes(userId, newNotes);
                });
        }

        auto userData = getApp()->getUserData()->getUser(this->userId_);
        auto initialNotes = userData.has_value() ? userData->notes : QString();

        this->editUserNotesDialog_->setNotes(initialNotes);
        this->editUserNotesDialog_->updateWindowTitle(this->userName_);
        this->editUserNotesDialog_->show();
    };
    QObject::connect(this->ui_.notesAdd, &LabelButton::clicked,
                     [openNotes](Qt::MouseButton) mutable {
                         openNotes();
                     });
    this->registerMnemonicButton(this->ui_.notesAdd, Qt::Key_N, openNotes);

    this->userDataUpdatedConnection_ =
        std::make_unique<pajlada::Signals::ScopedConnection>(
            getApp()->getUserData()->userDataUpdated().connect([this]() {
                this->updateNotes();
            }));

    getSettings()->hideModActionsOnModUsercards.connect(
        [this](bool enabled) {
            if (enabled && getSettings()->showModActionsOnModUsercardsAsLeadMod)
            {
                if (auto *twitchChannel = dynamic_cast<TwitchChannel *>(
                        this->underlyingChannel_.get()))
                {
                    twitchChannel->refreshLeadModStatus();
                }
            }
            this->userStateChanged_.invoke();
        },
        this->signalHolder_);
    getSettings()->showModActionsOnModUsercardsAsLeadMod.connect(
        [this](bool enabled) {
            if (enabled && getSettings()->hideModActionsOnModUsercards)
            {
                if (auto *twitchChannel = dynamic_cast<TwitchChannel *>(
                        this->underlyingChannel_.get()))
                {
                    twitchChannel->refreshLeadModStatus();
                }
            }

            this->userStateChanged_.invoke();
        },
        this->signalHolder_);
    getSettings()->showLeadModRoleButtons.connect(
        [this](bool enabled) {
            if (enabled)
            {
                if (auto *twitchChannel = dynamic_cast<TwitchChannel *>(
                        this->underlyingChannel_.get()))
                {
                    twitchChannel->refreshLeadModStatus(true);
                }
            }

            this->userStateChanged_.invoke();
        },
        this->signalHolder_);
    getSettings()->showUsercardRoleManagementMenu.connect(
        [this](bool) {
            this->userStateChanged_.invoke();
        },
        this->signalHolder_);
    getSettings()->showUsercardSevenTVPaint.connect(
        [this](bool) {
            this->refreshSeventvPaint();
        },
        this->signalHolder_);
    getSettings()->usernamePaintSource.connect(
        [this](const auto &) {
            this->refreshSeventvPaint();
        },
        this->signalHolder_, false);
    getSettings()->showUsercardRolesButton.connect(
        [this](bool enabled) {
            if (!enabled && this->usercardRolesShown_)
            {
                this->setUsercardRolesShown(false);
            }
            // Shown wherever the logs button is.
            this->ui_.rolesViewLabel->setVisible(
                enabled && !this->ui_.userlogsLabel->isHidden());
        },
        this->signalHolder_, false);
    getSettings()->showUsercardBadges.connect(
        [this](bool) {
            this->updateUsercardBadges();
        },
        this->signalHolder_, false);
    this->signalHolder_.managedConnect(
        getSettings()->hiddenSevenTVPaints.delayedItemsChanged, [this] {
            this->refreshSeventvPaint();
        });
    getSettings()->showSevenTVUsercardButton.connect(
        [this](bool enabled) {
            if (enabled && this->seventvUserID_.isEmpty() &&
                !this->seventvUserLookupInFlight_ &&
                !this->seventvUserLookupFinished_ && !this->userId_.isEmpty())
            {
                auto userID = this->userId_;
                const QStringView kickPrefix = u"kick:";
                if (this->isKick_ && userID.startsWith(kickPrefix))
                {
                    userID = userID.mid(kickPrefix.size());
                }
                this->loadSevenTVAvatar(userID, this->isKick_, false);
                return;
            }

            this->refreshSevenTVUserButtonVisibility();
        },
        this->signalHolder_);
    getSettings()->showJiltvUsercardButton.connect(
        [this](bool) {
            this->refreshSevenTVUserButtonVisibility();
        },
        this->signalHolder_, false);
    getSettings()->showUsercardNameHistoryButton.connect(
        [this](bool) {
            this->updateNameHistoryButton();
        },
        this->signalHolder_);
    getSettings()->showFollowButtonInUsercard.connect(
        [this](bool enabled) {
            if (enabled && !this->isKick_ && !this->userId_.isEmpty())
            {
                this->refreshFollowingStatus(false);
            }
            this->updateUsercardFollowButton();
        },
        this->signalHolder_);
    getSettings()->showUsercardLiveViewerCount.connect(
        [this](bool) {
            this->updateLiveIndicatorDisplay();
        },
        this->signalHolder_);
    getSettings()->showUsercardLoadMoreMessagesButton.connect(
        [this](bool) {
            this->updateLoadMoreMessagesButton();
        },
        this->signalHolder_);
    getSettings()->alwaysLoadMoreUsercardMessages.connect(
        [this](bool enabled) {
            if (!enabled)
            {
                this->usercardMessagesLazyLoadEnabled_ = false;
                this->updateLoadMoreMessagesButton();
                return;
            }

            this->maybeStartUsercardMessageAutoLoad();
        },
        this->signalHolder_);
    getSettings()->moltorinoAuthAccounts.connect(
        [this](const QString &, auto) {
            if (!this->isKick_ && !this->userId_.isEmpty() &&
                getSettings()->showFollowButtonInUsercard)
            {
                this->refreshFollowingStatus(true);
            }
            this->updateUsercardFollowButton();
            this->userStateChanged_.invoke();
            this->updateLoadMoreMessagesButton();
            this->maybeStartUsercardMessageAutoLoad();
        },
        this->signalHolder_);
    this->signalHolder_.managedConnect(
        getApp()->getWindows()->gifRepaintRequested, [this] {
            if (!this->isVisible() ||
                !getSettings()->showUsercardSevenTVPaint ||
                !this->seventvPaint_ || !this->seventvPaint_->animated())
            {
                return;
            }

            this->updateSeventvPaintPixmap();
        });
}

void UserInfoPopup::refreshTargetModerationStatus()
{
    if (this->userName_.isEmpty() || !this->underlyingChannel_ ||
        !this->underlyingChannel_->isTwitchChannel())
    {
        return;
    }

    this->isBroadcaster_ =
        this->userName_.compare(this->underlyingChannel_->getName(),
                                Qt::CaseInsensitive) == 0;

    for (const auto &message : this->underlyingChannel_->getMessageSnapshot())
    {
        this->updateTargetModerationStatusFromMessage(message);

        if (this->isMod_ && this->isBroadcaster_)
        {
            break;
        }
    }
}

bool UserInfoPopup::updateTargetModerationStatusFromMessage(
    const MessagePtr &message)
{
    if (message == nullptr || this->userName_.isEmpty())
    {
        return false;
    }

    if (message->loginName.compare(this->userName_, Qt::CaseInsensitive) != 0)
    {
        return false;
    }

    bool changed = false;
    if (!this->isMod_ && (messageHasTwitchBadge(*message, u"moderator") ||
                          messageHasTwitchBadge(*message, u"lead_moderator")))
    {
        this->isMod_ = true;
        changed = true;
    }
    if (!this->isBroadcaster_ &&
        (messageHasTwitchBadge(*message, u"broadcaster") ||
         (this->underlyingChannel_ &&
          this->userName_.compare(this->underlyingChannel_->getName(),
                                  Qt::CaseInsensitive) == 0)))
    {
        this->isBroadcaster_ = true;
        changed = true;
    }

    return changed;
}

bool UserInfoPopup::shouldShowModerationActions() const
{
    if (this->isYouTube_ || this->isTikTok_)
    {
        return false;
    }
    if (this->userName_.isEmpty() || !this->underlyingChannel_)
    {
        return false;
    }

    if (auto *twitchChannel =
            dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get()))
    {
        const bool isMyself =
            getApp()->getAccounts()->twitch.getCurrent()->getUserName().compare(
                this->userName_, Qt::CaseInsensitive) == 0;
        if (isMyself || !twitchChannel->hasModRights())
        {
            return false;
        }
        if (twitchChannel->isBroadcaster())
        {
            return true;
        }

        if (!getSettings()->hideModActionsOnModUsercards)
        {
            return true;
        }

        if (!this->isMod_ && !this->isBroadcaster_)
        {
            return true;
        }

        return getSettings()->showModActionsOnModUsercardsAsLeadMod &&
               twitchChannel->isLeadMod() && this->isMod_ &&
               !this->isBroadcaster_;
    }

    if (auto *kickChannel =
            dynamic_cast<KickChannel *>(this->underlyingChannel_.get()))
    {
        const bool isMyself =
            getApp()->getAccounts()->kick.current()->username().compare(
                this->userName_, Qt::CaseInsensitive) == 0;
        return kickChannel->hasModRights() && !isMyself;
    }

    return false;
}

bool UserInfoPopup::crossActionAvailable() const
{
    const auto *twitchChannel =
        dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
    if (this->isKick_ || this->isYouTube_ || this->isTikTok_ ||
        this->userName_.isEmpty() || twitchChannel == nullptr ||
        twitchChannel->roomId().isEmpty())
    {
        return false;
    }

    const bool isMyself =
        getApp()->getAccounts()->twitch.getCurrent()->getUserName().compare(
            this->userName_, Qt::CaseInsensitive) == 0;
    if (isMyself)
    {
        return false;
    }

    auto auth = MoltorinoAuth::resolveModerationToken(twitchChannel->roomId(),
                                                      twitchChannel->getName());
    if (!auth.hasToken() &&
        getSettings()->showCrossActionsInUnmoderatedChannels)
    {
        auth = MoltorinoAuth::resolveCurrentUserToken();
    }
    return auth.hasToken() && !auth.legacy;
}

void UserInfoPopup::runCrossAction(const QString &command)
{
    if (!this->crossActionAvailable() || !this->underlyingChannel_)
    {
        return;
    }

    auto value = getApp()->getCommands()->execCommand(
        command + ' ' + this->userName_, this->underlyingChannel_, false);
    if (!value.isEmpty())
    {
        this->underlyingChannel_->sendMessage(value);
    }
}

void UserInfoPopup::setData(const QString &name, const ChannelPtr &channel)
{
    this->setData(name, channel, channel);
}

void UserInfoPopup::setData(const QString &name,
                            const ChannelPtr &contextChannel,
                            const ChannelPtr &openingChannel)
{
    // The logs view belongs to the user shown before.
    if (this->usercardLogsShown_)
    {
        this->setUsercardLogsShown(false);
    }
    if (this->usercardRolesShown_)
    {
        this->setUsercardRolesShown(false);
    }

    const QStringView idPrefix = u"id:";
    bool isId = name.startsWith(idPrefix);
    if (isId)
    {
        this->userId_ = name.mid(idPrefix.size());
        this->updateNotes();
        this->userName_ = "";
    }
    else
    {
        this->userId_.clear();
        this->userName_ = name;
        this->kickUserSlug_ = KickApi::slugify(name);
    }

    this->channel_ = openingChannel;

    if (!contextChannel->isEmpty())
    {
        this->underlyingChannel_ = contextChannel;
    }
    else
    {
        this->underlyingChannel_ = openingChannel;
    }
    this->twitchUserStateConnection_.reset();
    if (auto *twitchChannel =
            dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get()))
    {
        QPointer<UserInfoPopup> self(this);
        this->twitchUserStateConnection_ =
            std::make_unique<pajlada::Signals::ScopedConnection>(
                twitchChannel->userStateChanged.connect([self] {
                    QTimer::singleShot(0, self, [self] {
                        if (!self)
                        {
                            return;
                        }

                        self->userStateChanged_.invoke();
                    });
                }));
    }

    this->setWindowTitle(
        TEXT_TITLE.arg(name, this->underlyingChannel_->getName()));
    this->isKick_ = this->underlyingChannel_->getType() == Channel::Type::Kick;
    this->isYouTube_ =
        this->forceYouTube_ ||
        this->underlyingChannel_->getType() == Channel::Type::YouTube;
    this->isTikTok_ =
        this->underlyingChannel_->getType() == Channel::Type::TikTok;
    this->forceYouTube_ = false;
    if (this->isKick_)
    {
        this->ui_.timeoutWidget->setMinTimeout(60);
    }

    this->resetNameHistory();
    this->resetUsercardMessageLoader();
    this->isMod_ = false;
    this->isBroadcaster_ = false;
    this->userDataRequestGeneration_++;
    this->seventvUserRequestGeneration_++;
    this->seventvUserID_.clear();
    this->seventvUserLookupInFlight_ = false;
    this->seventvUserLookupFinished_ = false;
    this->clearJiltvUser();
    this->refreshSevenTVUserButtonVisibility();
    this->refreshSeventvPaint();
    this->refreshTargetModerationStatus();
    if (!this->isKick_)
    {
        if (auto *twitchChannel =
                dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get()))
        {
            twitchChannel->refreshLeadModStatus();
        }
    }

    this->ui_.nameLabel->setText(name);
    this->ui_.nameLabel->setProperty("copy-text", name);
    this->resetUsercardInfoRows();
    this->resetFollowingStatus();
    this->updateUsercardFollowButton();

    if (this->isKick_)
    {
        this->updateKickUserData();
        if (this->ui_.pronounsLabel)
        {
            this->ui_.pronounsLabel->hide();
        }
    }
    else if (this->isTikTok_)
    {
        this->updateTikTokUserData();
    }
    else if (this->isYouTube_)
    {
        this->updateYouTubeUserData();
    }
    else
    {
        this->updateUserData();
        if (!this->userId_.isEmpty())
        {
            this->refreshFollowingStatus(false);
        }
    }

    this->userStateChanged_.invoke();

    if (this->isTikTok_)
    {
        this->updateTikTokLatestMessages();
    }
    else if (this->isYouTube_)
    {
        this->updateYouTubeLatestMessages();
    }
    else if (!isId)
    {
        this->updateLatestMessages();
    }
    // If we're opening by ID, this will be called as soon as we get the information from twitch

    auto type = this->channel_->getType();
    if (this->isTikTok_)
    {
        this->ui_.usercardLabel->setText("Open profile on &TikTok");
        this->ui_.usercardLabel->setVisible(!this->tiktokHandle_.isEmpty());
        this->ui_.whisperLabel->hide();
        this->ui_.userlogsLabel->hide();
        this->ui_.rolesViewLabel->hide();
    }
    else if (this->isYouTube_)
    {
        this->ui_.usercardLabel->setText("Open channel on &YouTube");
        this->ui_.usercardLabel->setVisible(!this->youtubeChannelId_.isEmpty());
        this->ui_.whisperLabel->hide();
        this->ui_.userlogsLabel->hide();
        this->ui_.rolesViewLabel->hide();
    }
    else if (type == Channel::Type::TwitchLive ||
             type == Channel::Type::TwitchWhispers ||
             type == Channel::Type::Misc || type == Channel::Type::Kick)
    {
        // not a normal twitch channel, the url opened by the button will be invalid, so hide the button
        this->ui_.usercardLabel->hide();
        this->ui_.userlogsLabel->hide();
        this->ui_.rolesViewLabel->hide();
        this->ui_.whisperLabel->setVisible(!this->isKick_);
    }
    else
    {
        this->ui_.usercardLabel->setText("&Usercard");
        this->ui_.usercardLabel->show();
        this->ui_.whisperLabel->show();
        this->ui_.userlogsLabel->show();
        this->ui_.rolesViewLabel->setVisible(
            getSettings()->showUsercardRolesButton);
    }

    this->updateVanityButton();
    this->updateBadgesButton();
}

void UserInfoPopup::setYouTubeContext()
{
    this->forceYouTube_ = true;
}

void UserInfoPopup::openUserChannelAction(const QString &userName,
                                          MessagePlatform platform,
                                          const QString &channelName,
                                          const QString &channelId)
{
    QString url;
    switch (platform)
    {
        case MessagePlatform::YouTube:
            if (channelId.isEmpty())
            {
                return;
            }
            url = u"https://www.youtube.com/channel/" % channelId;
            break;
        case MessagePlatform::Kick:
            url = u"https://kick.com/" % KickApi::slugify(userName);
            break;
        case MessagePlatform::TikTok:
            url = u"https://www.tiktok.com/@" % userName;
            break;
        case MessagePlatform::AnyOrTwitch:
            if (channelName.isEmpty())
            {
                return;
            }
            url = u"https://www.twitch.tv/popout/" % channelName %
                  u"/viewercard/" % userName;
            break;
    }

    if (url.isEmpty())
    {
        return;
    }

    if (getSettings()->openLinksIncognito && supportsIncognitoLinks())
    {
        openLinkIncognito(url);
    }
    else
    {
        QDesktopServices::openUrl(QUrl(url));
    }
}

void UserInfoPopup::updateTikTokUserData()
{
    // userName_ is the handle, or "id:<user id>" for someone without one
    auto *channel =
        dynamic_cast<TikTokChannel *>(this->underlyingChannel_.get());
    QStringView key = this->userName_;
    if (key.startsWith(u"id:"))
    {
        key = key.sliced(3);
    }
    const auto author = channel ? channel->author(key).value_or(TikTokAuthor{})
                                : TikTokAuthor{};

    this->tiktokHandle_ = author.handle;
    if (this->tiktokHandle_.isEmpty() && !this->userName_.startsWith(u"id:"))
    {
        this->tiktokHandle_ = this->userName_;
    }
    this->tiktokUserId_ = author.id;
    if (this->tiktokUserId_.isEmpty() && this->userName_.startsWith(u"id:"))
    {
        this->tiktokUserId_ = this->userName_.sliced(3);
    }

    QString name = author.displayName;
    if (name.isEmpty())
    {
        name = this->tiktokHandle_;
    }
    if (!this->tiktokHandle_.isEmpty() &&
        name.compare(this->tiktokHandle_, Qt::CaseInsensitive) != 0)
    {
        name += u" (@" % this->tiktokHandle_ % u')';
    }
    this->ui_.nameLabel->setText(name);

    if (this->tiktokUserId_.isEmpty())
    {
        this->ui_.userIDLabel->setText(u"ID " % TEXT_UNAVAILABLE);
        this->ui_.userIDLabel->setProperty("copy-text",
                                           TEXT_UNAVAILABLE.toString());
    }
    else
    {
        this->ui_.userIDLabel->setText(TEXT_USER_ID % this->tiktokUserId_);
        this->ui_.userIDLabel->setProperty("copy-text", this->tiktokUserId_);
    }

    if (this->ui_.pronounsLabel)
    {
        this->ui_.pronounsLabel->hide();
    }
    this->ui_.followerCountLabel->hide();
    this->ui_.createdDateLabel->hide();
    this->ui_.followageRow->hide();
    this->ui_.subageRow->hide();
    this->hideUsercardSubGiftRow();
    this->ui_.chatterCountLabel->hide();
    this->ui_.lastLiveLabel->hide();
    this->ui_.sevenTVUserLabel->hide();
    this->ui_.rolesLabel->hide();
    this->ui_.notesAdd->hide();
    this->ui_.notesPreview->setVisible(false);
    this->ui_.block->hide();
    if (this->ui_.followButton)
    {
        this->ui_.followButton->hide();
    }

    this->loadYouTubeAvatar(author.avatarUrl);
}

void UserInfoPopup::updateTikTokLatestMessages()
{
    auto matches = [this](const MessagePtr &message) {
        if (message->platform != MessagePlatform::TikTok)
        {
            return false;
        }
        if (!this->tiktokUserId_.isEmpty() &&
            message->userID == this->tiktokUserId_)
        {
            return true;
        }
        return !this->tiktokHandle_.isEmpty() &&
               message->loginName.compare(this->tiktokHandle_,
                                          Qt::CaseInsensitive) == 0;
    };

    auto channelPtr = std::make_shared<Channel>(
        this->underlyingChannel_ ? this->underlyingChannel_->getName()
                                 : QString(),
        Channel::Type::None);
    if (this->underlyingChannel_)
    {
        for (const auto &message :
             this->underlyingChannel_->getMessageSnapshot())
        {
            if (matches(message))
            {
                channelPtr->addMessage(message, MessageContext::Repost);
            }
        }
    }
    this->usercardMessagesChannel_ = channelPtr;
    this->ui_.latestMessages->setChannel(channelPtr);
    this->ui_.latestMessages->setSourceChannel(this->underlyingChannel_);
    this->updateUsercardMessagesVisibility();

    if (this->underlyingChannel_)
    {
        this->refreshConnection_ =
            std::make_unique<pajlada::Signals::ScopedConnection>(
                this->underlyingChannel_->messageAppended.connect(
                    [this, matches](auto message, auto) {
                        if (matches(message) && this->usercardMessagesChannel_)
                        {
                            this->usercardMessagesChannel_->addMessage(
                                message, MessageContext::Repost);
                            this->updateUsercardMessagesVisibility();
                        }
                    }));
    }
}

void UserInfoPopup::updateYouTubeUserData()
{
    this->youtubeChannelId_ = YouTubeChannel::channelIdForDisplayName(
        this->underlyingChannel_, this->userName_);

    QString labelName = this->userName_;
    if (this->userName_.startsWith(u"UC") &&
        !this->youtubeChannelId_.isEmpty() && this->underlyingChannel_)
    {
        for (const auto &message :
             this->underlyingChannel_->getMessageSnapshot())
        {
            if (message->loginName == this->youtubeChannelId_ &&
                !message->displayName.isEmpty())
            {
                labelName = message->displayName;
                break;
            }
        }
    }
    this->ui_.nameLabel->setText(labelName);

    if (this->youtubeChannelId_.isEmpty())
    {
        this->ui_.userIDLabel->setText(u"ID " % TEXT_UNAVAILABLE);
        this->ui_.userIDLabel->setProperty("copy-text",
                                           TEXT_UNAVAILABLE.toString());
    }
    else
    {
        this->ui_.userIDLabel->setText(TEXT_USER_ID % this->youtubeChannelId_);
        this->ui_.userIDLabel->setProperty("copy-text",
                                           this->youtubeChannelId_);
    }

    if (this->ui_.pronounsLabel)
    {
        this->ui_.pronounsLabel->hide();
    }
    this->ui_.followerCountLabel->hide();
    this->ui_.createdDateLabel->hide();
    this->ui_.followageRow->hide();
    this->ui_.subageRow->hide();
    this->hideUsercardSubGiftRow();
    this->ui_.chatterCountLabel->hide();
    this->ui_.lastLiveLabel->hide();
    this->ui_.sevenTVUserLabel->hide();
    this->ui_.rolesLabel->hide();
    this->ui_.notesAdd->hide();
    this->ui_.notesPreview->setVisible(false);
    this->ui_.block->hide();
    if (this->ui_.followButton)
    {
        this->ui_.followButton->hide();
    }

    this->loadYouTubeAvatar(
        YouTubeChannel::authorPhotoFor(this->youtubeChannelId_));
}

void UserInfoPopup::loadYouTubeAvatar(const QString &url)
{
    if (url.isEmpty())
    {
        this->ui_.avatarButton->setPixmap(QPixmap());
        return;
    }

    this->avatarUrl_ = url;

    auto filename = getApp()->getPaths().cacheDirectory() + "/" + hashUrl(url);
    QFile cacheFile(filename);
    if (cacheFile.exists() && cacheFile.open(QIODevice::ReadOnly))
    {
        QPixmap avatar;
        avatar.loadFromData(cacheFile.readAll());
        this->ui_.avatarButton->setPixmap(avatar);
        this->avatarPixmap_ = std::move(avatar);
        return;
    }

    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, "Chatterino");
    static auto *manager = new QNetworkAccessManager();
    auto *reply = manager->get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply,
                     &QObject::deleteLater);
    QObject::connect(reply, &QNetworkReply::finished, this,
                     [this, reply, filename] {
                         if (reply->error() == QNetworkReply::NoError)
                         {
                             const auto data = reply->readAll();
                             QPixmap avatar;
                             avatar.loadFromData(data);
                             this->ui_.avatarButton->setPixmap(avatar);
                             this->saveCacheAvatar(data, filename);
                             this->avatarPixmap_ = std::move(avatar);
                         }
                         else
                         {
                             this->ui_.avatarButton->setPixmap(QPixmap());
                         }
                     });
}

void UserInfoPopup::updateYouTubeLatestMessages()
{
    const QString needle =
        YouTubeChannel::normalizeDisplayName(this->userName_);
    auto matches = [this, needle](const MessagePtr &message) {
        if (!this->youtubeChannelId_.isEmpty() &&
            message->loginName.compare(this->youtubeChannelId_,
                                       Qt::CaseInsensitive) == 0)
        {
            return true;
        }
        if (needle.isEmpty())
        {
            return false;
        }
        const auto name =
            YouTubeChannel::normalizeDisplayName(message->displayName);
        return name == needle || name.startsWith(needle);
    };

    auto channelPtr = std::make_shared<Channel>(
        this->underlyingChannel_ ? this->underlyingChannel_->getName()
                                 : QString(),
        Channel::Type::None);
    if (this->underlyingChannel_)
    {
        for (const auto &message :
             this->underlyingChannel_->getMessageSnapshot())
        {
            if (matches(message))
            {
                channelPtr->addMessage(message, MessageContext::Repost);
            }
        }
    }

    this->usercardMessagesChannel_ = channelPtr;
    this->ui_.latestMessages->setChannel(channelPtr);
    this->ui_.latestMessages->setSourceChannel(this->underlyingChannel_);
    this->updateUsercardMessagesVisibility();

    if (this->underlyingChannel_)
    {
        this->refreshConnection_ =
            std::make_unique<pajlada::Signals::ScopedConnection>(
                this->underlyingChannel_->messageAppended.connect(
                    [this, matches](auto message, auto) {
                        if (!matches(message))
                        {
                            return;
                        }
                        if (this->usercardMessagesChannel_)
                        {
                            this->usercardMessagesChannel_->addMessage(
                                message, MessageContext::Repost);
                            this->updateUsercardMessagesVisibility();
                        }
                    }));
    }
}

Split *UserInfoPopup::getSplit() const
{
    return this->split_;
}

void UserInfoPopup::updateLatestMessages()
{
    this->usercardMessagesChannel_ =
        filterMessages(this->userName_, this->underlyingChannel_);
    this->ui_.latestMessages->setChannel(this->usercardMessagesChannel_);
    this->ui_.latestMessages->setSourceChannel(this->underlyingChannel_);

    this->updateUsercardMessagesVisibility();
    this->maybeStartUsercardMessageAutoLoad();

    this->refreshConnection_ =
        std::make_unique<pajlada::Signals::ScopedConnection>(
            this->underlyingChannel_->messageAppended.connect(
                [this](auto message, auto) {
                    if (this->updateTargetModerationStatusFromMessage(message))
                    {
                        this->userStateChanged_.invoke();
                    }

                    if (!checkMessageUserName(this->userName_, message))
                    {
                        return;
                    }

                    if (this->usercardMessagesChannel_ &&
                        this->usercardMessagesChannel_->hasMessages())
                    {
                        appendUsercardMessage(this->usercardMessagesChannel_,
                                              message);
                        this->updateUsercardMessagesVisibility();
                    }
                    else
                    {
                        // The ChannelView is currently hidden, so manually refresh
                        // and display the latest messages
                        this->updateLatestMessages();
                    }
                }));

    this->replaceConnection_ =
        std::make_unique<pajlada::Signals::ScopedConnection>(
            this->underlyingChannel_->messageReplaced.connect(
                [this](auto, const auto &message, const auto &replacement) {
                    if (!checkMessageUserName(this->userName_, replacement))
                    {
                        return;
                    }

                    this->ui_.latestMessages->channel()->replaceMessage(
                        message, replacement);
                }));
}

void UserInfoPopup::updateUsercardMessagesVisibility()
{
    const bool hasMessages = this->usercardMessagesChannel_ &&
                             this->usercardMessagesChannel_->hasMessages();
    const bool hadMessages = this->ui_.latestMessages->isVisible();
    const bool hadNoMessagesLabel = this->ui_.noMessagesLabel->isVisible();
    const bool hadLoadMoreButton = this->ui_.loadMoreMessages != nullptr &&
                                   this->ui_.loadMoreMessages->isVisible();
    const auto previousNoMessagesText = this->ui_.noMessagesLabel->getText();
    this->updateUsercardBadges();
    if (this->usercardLogsShown_ || this->usercardRolesShown_)
    {
        // The logs or roles view takes the place of the recent messages.
        this->ui_.latestMessages->hide();
        this->ui_.noMessagesLabel->hide();
        this->ui_.loadMoreMessages->hide();
        return;
    }
    const auto noMessagesText = this->usercardMessagesLoading_
                                    ? QStringLiteral("Loading messages...")
                                    : QStringLiteral("No recent messages");

    this->ui_.latestMessages->setVisible(hasMessages);
    this->ui_.noMessagesLabel->setText(noMessagesText);
    this->ui_.noMessagesLabel->setVisible(!hasMessages);
    this->updateLoadMoreMessagesButton();

    const bool hasLoadMoreButton = this->ui_.loadMoreMessages != nullptr &&
                                   this->ui_.loadMoreMessages->isVisible();
    // The label's text only matters for the size while it is shown.
    const bool labelTextChanged =
        !hasMessages && previousNoMessagesText != noMessagesText;
    if (hadMessages != hasMessages || hadNoMessagesLabel != !hasMessages ||
        hadLoadMoreButton != hasLoadMoreButton || labelTextChanged)
    {
        if ((hadMessages && hasMessages) || this->keepUsercardSize_)
        {
            // The messages stay, so keep a size the user may have picked;
            // only grow if something doesn't fit anymore.
            this->resize(this->size().expandedTo(this->sizeHint()));
        }
        else
        {
            this->fitToContent();
        }
    }
}

void UserInfoPopup::resetUsercardMessageLoader()
{
    ++this->usercardMessagesRequestGeneration_;
    this->usercardMessagesCursor_.clear();
    this->usercardMessagesError_.clear();
    this->usercardMessagesLoading_ = false;
    this->usercardMessagesHasNextPage_ = true;
    this->usercardMessagesLazyLoadEnabled_ =
        getSettings()->alwaysLoadMoreUsercardMessages;
    this->usercardMessagesChannel_.reset();
    this->usercardLogMonths_.clear();
    this->usercardLogMonthIndex_ = 0;
    this->usercardLogOffset_ = 0;
    this->usercardLogMonthsLoaded_ = false;
    this->usercardLogNoticeShown_ = false;
    this->updateLoadMoreMessagesButton();
}

bool UserInfoPopup::canLoadMoreUsercardMessages() const
{
    if (!getSettings()->loadOlderUsercardMessages || this->isKick_ ||
        this->userName_.isEmpty() || this->userId_.isEmpty() ||
        !this->underlyingChannel_)
    {
        return false;
    }

    auto *twitchChannel =
        dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
    if (twitchChannel == nullptr || twitchChannel->roomId().isEmpty())
    {
        return false;
    }

    const auto auth = MoltorinoAuth::resolveModerationToken(
        twitchChannel->roomId(), twitchChannel->getName());
    if (auth.hasToken() && (!auth.legacy || twitchChannel->hasModRights()))
    {
        return true;
    }

    // Without moderator access we can fall back to the public logs.
    return getSettings()->loadOlderMessagesFromPublicLogs;
}

void UserInfoPopup::setUsercardRolesShown(bool shown)
{
    if (shown && this->usercardLogsShown_)
    {
        this->setUsercardLogsShown(false);
    }
    if (shown)
    {
        this->ui_.rolesView->setTarget(this->userId_, this->userName_);
    }
    this->usercardRolesShown_ = shown;
    this->ui_.rolesView->setVisible(shown);
    this->ui_.rolesViewLabel->setText(shown ? "Messages" : "Roles");
    this->ui_.rolesViewLabel->setToolTip(shown ? "Return to recent messages"
                                               : "View roles and channels");
    // Switching the view shouldn't undo a size the user picked.
    this->keepUsercardSize_ = true;
    this->updateUsercardMessagesVisibility();
    this->keepUsercardSize_ = false;
}

void UserInfoPopup::setUsercardLogsShown(bool shown)
{
    if (shown && this->usercardRolesShown_)
    {
        this->setUsercardRolesShown(false);
    }
    if (shown && this->underlyingChannel_)
    {
        this->ui_.logsView->setTarget(this->underlyingChannel_,
                                      this->userName_);
    }
    this->usercardLogsShown_ = shown;
    this->ui_.logsView->setVisible(shown);
    this->ui_.userlogsLabel->setText(shown ? "Messages" : "&Logs");
    this->ui_.userlogsLabel->setToolTip(shown ? "Return to recent messages"
                                              : "View logs");
    // Switching the view shouldn't undo a size the user picked.
    this->keepUsercardSize_ = true;
    this->updateUsercardMessagesVisibility();
    this->keepUsercardSize_ = false;
}

void UserInfoPopup::updateLoadMoreMessagesButton()
{
    auto *button = this->ui_.loadMoreMessages;
    if (button == nullptr)
    {
        return;
    }
    if (this->usercardLogsShown_ || this->usercardRolesShown_)
    {
        button->hide();
        return;
    }

    const bool canLoad = getSettings()->showUsercardLoadMoreMessagesButton &&
                         this->canLoadMoreUsercardMessages() &&
                         this->usercardMessagesHasNextPage_ &&
                         !this->usercardMessagesLazyLoadEnabled_;
    button->setVisible(canLoad);
    button->setEnabled(canLoad && !this->usercardMessagesLoading_);

    if (this->usercardMessagesLoading_)
    {
        button->setText("Loading messages...");
        button->setToolTip("Loading older messages");
    }
    else
    {
        button->setText("Load more messages");
        button->setToolTip(
            this->usercardMessagesError_.isEmpty()
                ? "Load older messages (Twitch mod logs or public logs)"
                : "Couldn't load messages. Try again.");
    }
}

void UserInfoPopup::maybeStartUsercardMessageAutoLoad()
{
    if (!getSettings()->alwaysLoadMoreUsercardMessages ||
        !this->canLoadMoreUsercardMessages() ||
        !this->usercardMessagesHasNextPage_)
    {
        return;
    }

    this->usercardMessagesLazyLoadEnabled_ = true;
    this->updateLoadMoreMessagesButton();

    const bool hasMessages = this->usercardMessagesChannel_ &&
                             this->usercardMessagesChannel_->hasMessages();
    if (!hasMessages)
    {
        this->requestMoreUsercardMessages(false);
        return;
    }

    this->maybeLoadMoreUsercardMessagesFromScroll();
}

void UserInfoPopup::requestMoreUsercardMessages(bool enableLazyLoadOnSuccess)
{
    if (this->usercardMessagesLoading_ ||
        !this->canLoadMoreUsercardMessages() ||
        !this->usercardMessagesHasNextPage_)
    {
        return;
    }

    this->usercardMessagesError_.clear();
    this->usercardMessagesLoading_ = true;
    this->updateUsercardMessagesVisibility();
    this->fetchMoreUsercardMessages(2, enableLazyLoadOnSuccess);
}

void UserInfoPopup::maybeLoadMoreUsercardMessagesFromScroll()
{
    if (!this->usercardMessagesLazyLoadEnabled_ ||
        this->usercardMessagesLoading_ || !this->usercardMessagesHasNextPage_)
    {
        return;
    }

    auto &scrollbar = this->ui_.latestMessages->getScrollBar();
    if (scrollbar.getDesiredValue() >
        scrollbar.getMinimum() + usercardMessagePreloadDistance(scrollbar))
    {
        return;
    }

    this->requestMoreUsercardMessages(false);
}

void UserInfoPopup::fetchMoreUsercardMessages(int emptyPageSkipsLeft,
                                              bool enableLazyLoadOnSuccess)
{
    auto *twitchChannel =
        dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
    if (twitchChannel == nullptr)
    {
        this->usercardMessagesLazyLoadEnabled_ = false;
        this->usercardMessagesLoading_ = false;
        this->updateUsercardMessagesVisibility();
        return;
    }

    const auto auth = MoltorinoAuth::resolveModerationToken(
        twitchChannel->roomId(), twitchChannel->getName());
    if (!auth.hasToken() || (auth.legacy && !twitchChannel->hasModRights()))
    {
        // The Twitch mod logs need moderator access; use the public logs.
        if (getSettings()->loadOlderMessagesFromPublicLogs)
        {
            this->fetchMoreUsercardLogMessages(emptyPageSkipsLeft,
                                               enableLazyLoadOnSuccess);
            return;
        }
        this->usercardMessagesLazyLoadEnabled_ = false;
        this->usercardMessagesLoading_ = false;
        this->updateUsercardMessagesVisibility();
        return;
    }

    const auto generation = this->usercardMessagesRequestGeneration_;
    const auto channelId = twitchChannel->roomId();
    const auto channelName = twitchChannel->getName();
    const auto targetUserId = this->userId_;
    const auto cursor = this->usercardMessagesCursor_;
    const auto oldestLoadedMessage =
        oldestUsercardMessageTime(this->usercardMessagesChannel_);
    const QPointer<UserInfoPopup> self(this);

    TwitchGql::getUsercardMessagesBySender(
        channelId, targetUserId, cursor, auth.token,
        [self, generation, targetUserId, channelName, emptyPageSkipsLeft,
         oldestLoadedMessage,
         enableLazyLoadOnSuccess](GqlUsercardMessagePage page) mutable {
            if (!self ||
                generation != self->usercardMessagesRequestGeneration_ ||
                self->userId_ != targetUserId)
            {
                return;
            }

            self->usercardMessagesCursor_ = page.nextCursor;
            self->usercardMessagesHasNextPage_ =
                page.hasNextPage && !page.nextCursor.isEmpty();

            self->ensureUsercardMessagesChannel(channelName);

            std::vector<MessagePtr> messages;
            messages.reserve(static_cast<size_t>(page.messages.size()));
            auto *renderChannel =
                dynamic_cast<TwitchChannel *>(self->underlyingChannel_.get());
            for (auto it = page.messages.crbegin(); it != page.messages.crend();
                 ++it)
            {
                const auto sentAt = parseIvrTimestamp(it->sentAt);
                if (oldestLoadedMessage.isValid() && sentAt.isValid() &&
                    sentAt >= oldestLoadedMessage)
                {
                    continue;
                }

                if (self->usercardMessagesChannel_->findMessageByID(it->id))
                {
                    continue;
                }

                messages.push_back(makeUsercardModLogMessage(
                    *it, renderChannel, channelName, targetUserId));
            }

            if (!messages.empty())
            {
                self->prependLoadedUsercardMessages(messages);
                if (enableLazyLoadOnSuccess)
                {
                    self->usercardMessagesLazyLoadEnabled_ = true;
                }
                self->usercardMessagesLoading_ = false;
                self->usercardMessagesError_.clear();
                self->updateUsercardMessagesVisibility();
                QTimer::singleShot(0, self.data(), [self] {
                    if (self)
                    {
                        self->maybeLoadMoreUsercardMessagesFromScroll();
                    }
                });
                return;
            }

            if (self->usercardMessagesHasNextPage_ && emptyPageSkipsLeft > 0)
            {
                self->fetchMoreUsercardMessages(emptyPageSkipsLeft - 1,
                                                enableLazyLoadOnSuccess);
                return;
            }

            self->usercardMessagesLoading_ = false;
            self->updateUsercardMessagesVisibility();
        },
        [self, generation](const QString &error) {
            if (!self || generation != self->usercardMessagesRequestGeneration_)
            {
                return;
            }

            qCWarning(chatterinoWidget)
                << "Failed to load usercard messages:" << error;
            self->usercardMessagesError_ = error;
            self->usercardMessagesLazyLoadEnabled_ = false;
            self->usercardMessagesLoading_ = false;
            self->updateUsercardMessagesVisibility();
        });
}

void UserInfoPopup::prependLoadedUsercardMessages(
    const std::vector<MessagePtr> &messages)
{
    // While everything fits there is no scrollbar, and the view doesn't count
    // as being at the bottom. Without this it would end up slightly above the
    // bottom once the loaded messages make it scrollable.
    auto &scrollbar = this->ui_.latestMessages->getScrollBar();
    const bool stayAtBottom = scrollbar.isAtBottom() || !scrollbar.isVisible();

    prependUsercardMessages(this->usercardMessagesChannel_, messages);

    if (stayAtBottom)
    {
        scrollbar.scrollToBottom();
    }
}

void UserInfoPopup::ensureUsercardMessagesChannel(const QString &channelName)
{
    if (this->usercardMessagesChannel_)
    {
        return;
    }

    this->usercardMessagesChannel_ =
        std::make_shared<TwitchChannel>(channelName);
    this->ui_.latestMessages->setChannel(this->usercardMessagesChannel_);
    this->ui_.latestMessages->setSourceChannel(this->underlyingChannel_);
}

void UserInfoPopup::showUsercardLogNotice(const QString &channelName,
                                          const QString &text)
{
    if (this->usercardLogNoticeShown_)
    {
        return;
    }
    this->usercardLogNoticeShown_ = true;
    this->ensureUsercardMessagesChannel(channelName);

    // No timestamp: it's about the logs, not a message from some point in time.
    MessageBuilder builder;
    builder->flags.set(MessageFlag::System, MessageFlag::DoNotLog,
                       MessageFlag::DoNotTriggerNotification);
    builder->messageText = text;
    builder->searchText = text;
    builder.emplace<TextElement>(text, MessageElementFlag::Text,
                                 MessageColor::System);
    this->usercardMessagesChannel_->addMessagesAtStart(
        std::vector<MessagePtr>{builder.release()});
}

void UserInfoPopup::fetchMoreUsercardLogMessages(int emptyPageSkipsLeft,
                                                 bool enableLazyLoadOnSuccess)
{
    auto *twitchChannel =
        dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
    if (twitchChannel == nullptr)
    {
        this->usercardMessagesLazyLoadEnabled_ = false;
        this->usercardMessagesLoading_ = false;
        this->updateUsercardMessagesVisibility();
        return;
    }

    const auto generation = this->usercardMessagesRequestGeneration_;
    const auto channelName = twitchChannel->getName();
    const auto userName = this->userName_.toLower();
    const QPointer<UserInfoPopup> self(this);

    // publiclogs::get only calls back while this is still the current load.
    const auto isCurrent = [self, generation] {
        return self && generation == self->usercardMessagesRequestGeneration_;
    };
    const auto noLogsNotice =
        u"No public logs for this user in this channel (not logged or opted "
        u"out)."_s;
    const auto finish = [self, channelName](const QString &error) {
        if (!error.isEmpty())
        {
            qCWarning(chatterinoWidget)
                << "Failed to load usercard logs:" << error;
            self->usercardMessagesLazyLoadEnabled_ = false;
            self->showUsercardLogNotice(
                channelName, u"Couldn't load the public logs: %1"_s.arg(error));
        }
        self->usercardMessagesError_ = error;
        self->usercardMessagesLoading_ = false;
        self->updateUsercardMessagesVisibility();
    };

    // Step 1: ask which months have logs for this user in this channel.
    if (!this->usercardLogMonthsLoaded_)
    {
        publiclogs::get(
            publiclogs::listUrl(channelName, userName), 15000,
            [self, finish, channelName, noLogsNotice, emptyPageSkipsLeft,
             enableLazyLoadOnSuccess](const NetworkResult &result) {
                self->usercardLogMonths_ = publiclogs::parseLogDates(result);
                self->usercardLogMonthIndex_ = 0;
                self->usercardLogOffset_ = 0;
                self->usercardLogMonthsLoaded_ = true;
                self->usercardMessagesHasNextPage_ =
                    !self->usercardLogMonths_.empty();
                if (self->usercardLogMonths_.empty())
                {
                    self->showUsercardLogNotice(channelName, noLogsNotice);
                    finish({});
                    return;
                }
                self->fetchMoreUsercardLogMessages(emptyPageSkipsLeft,
                                                   enableLazyLoadOnSuccess);
            },
            [self, finish, channelName,
             noLogsNotice](const NetworkResult &result) {
                // 404: nobody logged this user in this channel, or the user
                // opted out of logging.
                if (result.status() == 404)
                {
                    self->usercardLogMonthsLoaded_ = true;
                    self->usercardMessagesHasNextPage_ = false;
                    self->showUsercardLogNotice(channelName, noLogsNotice);
                    finish({});
                    return;
                }
                finish(result.formatError());
            },
            isCurrent);
        return;
    }

    if (this->usercardLogMonthIndex_ >= this->usercardLogMonths_.size())
    {
        this->usercardMessagesHasNextPage_ = false;
        finish({});
        return;
    }

    // Step 2: load the next (older) page of the current month. The logs are
    // paged newest first so a click only waits for one small request.
    const int pageSize = std::clamp(
        getSettings()->usercardOlderMessagesPageSize.getValue(), 10, 100);
    const auto url = publiclogs::userMonthUrl(
        channelName, userName,
        this->usercardLogMonths_[this->usercardLogMonthIndex_], pageSize,
        this->usercardLogOffset_);
    const auto oldestLoadedMessage =
        oldestUsercardMessageTime(this->usercardMessagesChannel_);

    publiclogs::get(
        url, 20000,
        [self, finish, channelName, emptyPageSkipsLeft, enableLazyLoadOnSuccess,
         oldestLoadedMessage, pageSize](const NetworkResult &result) {
            const auto logs = publiclogs::parseLogLines(result);

            // A short page means this month is exhausted.
            if (logs.size() < pageSize)
            {
                ++self->usercardLogMonthIndex_;
                self->usercardLogOffset_ = 0;
            }
            else
            {
                self->usercardLogOffset_ += static_cast<int>(logs.size());
            }
            self->usercardMessagesHasNextPage_ =
                self->usercardLogMonthIndex_ < self->usercardLogMonths_.size();
            self->ensureUsercardMessagesChannel(channelName);

            // Built like chat messages, so ignored/blocked users stay hidden.
            // Skips what the usercard already shows.
            std::vector<MessagePtr> messages;
            if (auto *renderChannel = dynamic_cast<TwitchChannel *>(
                    self->underlyingChannel_.get()))
            {
                messages = publiclogs::buildMessages(
                    logs, renderChannel, true, [&](const QJsonObject &line) {
                        const auto sentAt = parseIvrTimestamp(
                            line.value("timestamp").toString());
                        return !(oldestLoadedMessage.isValid() &&
                                 sentAt.isValid() &&
                                 sentAt >= oldestLoadedMessage) &&
                               !self->usercardMessagesChannel_->findMessageByID(
                                   line.value("id").toString());
                    });
            }

            if (!messages.empty())
            {
                self->prependLoadedUsercardMessages(messages);
                if (enableLazyLoadOnSuccess)
                {
                    self->usercardMessagesLazyLoadEnabled_ = true;
                }
                finish({});
                QTimer::singleShot(0, self.data(), [self] {
                    if (self)
                    {
                        self->maybeLoadMoreUsercardMessagesFromScroll();
                    }
                });
                return;
            }

            // Pages that only held already shown messages don't count as
            // empty, so we don't give up while catching up with the chat.
            const auto skipsLeft =
                logs.isEmpty() ? emptyPageSkipsLeft - 1 : emptyPageSkipsLeft;
            if (self->usercardMessagesHasNextPage_ && skipsLeft >= 0)
            {
                self->fetchMoreUsercardLogMessages(skipsLeft,
                                                   enableLazyLoadOnSuccess);
                return;
            }
            finish({});
        },
        [finish](const NetworkResult &result) {
            finish(result.formatError());
        },
        isCurrent);
}

void UserInfoPopup::updateUserData()
{
    this->ui_.userlogsLabel->setVisible(true);
    this->ui_.rolesViewLabel->setVisible(
        getSettings()->showUsercardRolesButton);

    std::weak_ptr<bool> hack = this->lifetimeHack_;
    const auto requestGeneration = ++this->userDataRequestGeneration_;
    const auto isCurrentRequest = [this, hack, requestGeneration] {
        return hack.lock() &&
               requestGeneration == this->userDataRequestGeneration_;
    };
    auto currentUser = getApp()->getAccounts()->twitch.getCurrent();

    const auto onUserFetchFailed = [this, isCurrentRequest] {
        if (!isCurrentRequest())
        {
            return;
        }

        // this can occur when the account doesn't exist.
        if (getSettings()->showUsercardFollowerCount)
        {
            this->ui_.followerCountLabel->setText(
                TEXT_FOLLOWERS.arg(TEXT_UNAVAILABLE));
            this->ui_.followerCountLabel->setVisible(true);
        }
        if (getSettings()->showUsercardCreatedDate)
        {
            this->ui_.createdDateLabel->setText(
                TEXT_CREATED.arg(TEXT_UNAVAILABLE));
            this->ui_.createdDateLabel->setVisible(true);
        }

        this->ui_.nameLabel->setText(this->userName_);

        this->ui_.userIDLabel->setText(u"ID " % TEXT_UNAVAILABLE);
        this->ui_.userIDLabel->setProperty("copy-text",
                                           TEXT_UNAVAILABLE.toString());

        if (getSettings()->showUsercardFollowage)
        {
            this->ui_.followageLabel->setText({});
        }
        if (getSettings()->showUsercardSubage)
        {
            this->ui_.subageLabel->setText({});
        }
        this->hideUsercardSubGiftRow();
        if (getSettings()->showUsercardChatterCount)
        {
            this->ui_.chatterCountLabel->setText("Chatters: " %
                                                 TEXT_UNAVAILABLE);
        }
        if (getSettings()->showUsercardLastLive)
        {
            this->ui_.lastLiveLabel->setText("Last live: " % TEXT_UNAVAILABLE);
        }
        if (getSettings()->showUsercardColor)
        {
            this->ui_.userColorRow->setProperty("copy-color", {});
            this->ui_.userColorRow->setProperty("swatch-color", {});
            this->ui_.userColorLabel->setText("Color: " % TEXT_UNAVAILABLE);
            this->updateUsercardStatusIcons();
        }
        if (getSettings()->showUsercardStatus)
        {
            this->ui_.statusLabel->setText("Status: " % TEXT_UNAVAILABLE);
        }

        this->seventvUserRequestGeneration_++;
        this->seventvUserID_.clear();
        this->seventvUserLookupInFlight_ = false;
        this->seventvUserLookupFinished_ = true;
        this->clearJiltvUser();
        this->refreshSevenTVUserButtonVisibility();
    };
    const auto onUserFetched = [this, isCurrentRequest,
                                currentUser](const HelixUser &user) {
        if (!isCurrentRequest())
        {
            return;
        }

        this->userId_ = user.id;
        this->refreshFollowingStatus(false);
        this->updateUsercardFollowButton();

        // Correct for when being opened with ID
        if (this->userName_.isEmpty())
        {
            this->userName_ = user.login;
            this->ui_.nameLabel->setText(user.login);

            this->refreshTargetModerationStatus();
            this->userStateChanged_.invoke();

            // Ensure recent messages are shown
            this->updateLatestMessages();
        }

        this->resetNameHistory();
        this->updateLoadMoreMessagesButton();
        this->maybeStartUsercardMessageAutoLoad();
        this->helixAvatarUrl_ = user.profileImageUrl;
        this->updateAvatarUrl();
        this->loadJiltvAvatar(user.login);
        this->ui_.jiltvBanner->setSource(
            [login = user.login] {
                // Streamer mode may hide banners
                if (getApp()->getStreamerMode()->isEnabled() &&
                    getSettings()->streamerModeHideUsercardBanners)
                {
                    return QString{};
                }
                return Jiltv::instance().bannerUrl(login);
            },
            [this](bool shown) {
                if (this->ui_.ivrBanner != nullptr)
                {
                    this->ui_.ivrBanner->setVisible(
                        !shown && this->ui_.ivrBanner->hasPixmap());
                }
            });
        // The frame they wear in this channel (outfits differ per channel).
        this->ui_.avatarFrame->setSource(
            [login = user.login,
             channel = this->underlyingChannel_
                           ? this->underlyingChannel_->getName()
                           : QString()] {
                return Jiltv::instance().frame(login, channel);
            },
            [this](bool framed) {
                auto *avatar = this->ui_.avatarButton;
                if (framed)
                {
                    this->ui_.avatarFrame->setFixedSize(avatar->size());
                    const int side = int(100 * AVATAR_IN_FRAME);
                    avatar->setScaleIndependentSize(side, side);
                }
                else
                {
                    avatar->setScaleIndependentSize(100, 100);
                    this->ui_.avatarFrame->setMinimumSize(0, 0);
                    this->ui_.avatarFrame->setMaximumSize(QWIDGETSIZE_MAX,
                                                          QWIDGETSIZE_MAX);
                }
            });
        this->updateNotes();

        // copyable button for login name of users with a localized username
        if (user.displayName.toLower() != user.login)
        {
            this->ui_.localizedNameLabel->setText(user.displayName);
            this->ui_.localizedNameLabel->setProperty("copy-text",
                                                      user.displayName);
            this->ui_.localizedNameLabel->setVisible(true);
            this->ui_.localizedNameCopyButton->setVisible(true);
        }
        else
        {
            this->ui_.nameLabel->setText(user.displayName);
            this->ui_.nameLabel->setProperty("copy-text", user.displayName);
        }

        this->setWindowTitle(TEXT_TITLE.arg(
            user.displayName, this->underlyingChannel_->getName()));
        if (getSettings()->showUsercardCreatedDate)
        {
            auto createdAt =
                QDateTime::fromString(user.createdAt, Qt::ISODateWithMs);
            auto createdStr =
                createdAt.toLocalTime().date().toString(Qt::ISODate);
            this->ui_.createdDateLabel->setText(TEXT_CREATED.arg(createdStr));
            this->ui_.createdDateLabel->setToolTip(
                formatLongFriendlyDuration(createdAt,
                                           QDateTime::currentDateTimeUtc()) +
                u" ago"_s);
            this->ui_.createdDateLabel->setMouseTracking(true);
            this->ui_.createdDateLabel->setVisible(true);
        }
        this->ui_.userIDLabel->setText(TEXT_USER_ID % user.id);
        this->ui_.userIDLabel->setProperty("copy-text", user.id);

        this->loadCurrentAvatar();

        if (getSettings()->showUsercardFollowerCount)
        {
            getHelix()->getChannelFollowers(
                user.id, {},
                [this, isCurrentRequest](const auto &followers) {
                    if (!isCurrentRequest() ||
                        !getSettings()->showUsercardFollowerCount)
                    {
                        return;
                    }
                    this->ui_.followerCountLabel->setText(
                        TEXT_FOLLOWERS.arg(localizeNumbers(followers.total)));
                    this->ui_.followerCountLabel->setVisible(true);
                },
                [](const auto &errorMessage) {
                    qCWarning(chatterinoTwitch)
                        << "Error getting followers:" << errorMessage;
                });
        }
        getHelix()->getStreamById(
            user.id,
            [this, isCurrentRequest](bool isLive, const auto &stream) {
                if (!isCurrentRequest())
                {
                    return;
                }

                if (isLive)
                {
                    this->isUserLive_ = true;
                    this->liveViewerCount_ = stream.viewerCount;
                }
                else
                {
                    this->isUserLive_ = false;
                    this->liveViewerCount_ = 0;
                }
                this->updateLiveIndicatorDisplay();
            },
            [id{user.id}]() {
                qCWarning(chatterinoWidget)
                    << "Failed to get stream for user ID" << id;
            },
            []() {});

        // get ignore state
        bool isIgnoring = currentUser->blockedUserIds().contains(user.id);

        // get ignoreHighlights state
        bool isIgnoringHighlights = false;
        const auto &vector = getSettings()->blacklistedUsers.raw();
        for (const auto &blockedUser : vector)
        {
            if (this->userName_ == blockedUser.getPattern())
            {
                isIgnoringHighlights = true;
                break;
            }
        }
        if (getSettings()->isBlacklistedUser(this->userName_) &&
            !isIgnoringHighlights)
        {
            this->ui_.ignoreHighlights->setToolTip("Name matched by regex");
        }
        else
        {
            this->ui_.ignoreHighlights->setEnabled(true);
        }
        this->ui_.block->setChecked(isIgnoring);
        this->ui_.block->setEnabled(true);
        this->ui_.ignoreHighlights->setChecked(isIgnoringHighlights);
        this->ui_.notesAdd->setEnabled(true);

        auto type = this->underlyingChannel_->getType();

        if (type == Channel::Type::Twitch)
        {
            // get subage
            if (getSettings()->showUsercardSubage ||
                getSettings()->showUsercardSubGiftGifter)
            {
                getIvr()->getSubage(
                    this->userName_, this->underlyingChannel_->getName(),
                    [this, isCurrentRequest](const IvrSubage &subageInfo) {
                        if (!isCurrentRequest())
                        {
                            return;
                        }

                        if (!getSettings()->showUsercardSubage)
                        {
                            this->ui_.subageLabel->setText({});
                            this->ui_.subageRow->setVisible(false);
                            this->ui_.subageIcon->setVisible(false);
                            this->updateUsercardSubGiftRow(subageInfo);
                            return;
                        }

                        if (subageInfo.isSubHidden)
                        {
                            this->ui_.subageLabel->setText(
                                "Subscription status hidden");
                            this->updateUsercardStatusIcons();
                            this->ui_.subageRow->setVisible(true);
                            this->ui_.subageIcon->setVisible(false);
                        }
                        else if (subageInfo.isSubbed)
                        {
                            auto subageText =
                                QString("Tier %1 - Subscribed for %2 months")
                                    .arg(subageInfo.subTier)
                                    .arg(subageInfo.totalSubMonths);
                            if (getSettings()->showUsercardSubageRelativeTime)
                            {
                                subageText += formatUsercardYearsMonths(
                                    subageInfo.totalSubMonths);
                            }
                            this->ui_.subageLabel->setText(subageText);
                            this->updateUsercardStatusIcons();
                            this->ui_.subageRow->setVisible(true);
                            this->ui_.subageIcon->setVisible(true);
                        }
                        else if (subageInfo.totalSubMonths)
                        {
                            auto subageText =
                                QString("Previously subscribed for %1 months")
                                    .arg(subageInfo.totalSubMonths);
                            if (getSettings()->showUsercardSubageRelativeTime)
                            {
                                subageText += formatUsercardYearsMonths(
                                    subageInfo.totalSubMonths);
                            }
                            this->ui_.subageLabel->setText(subageText);
                            this->updateUsercardStatusIcons();
                            this->ui_.subageRow->setVisible(true);
                            this->ui_.subageIcon->setVisible(true);
                        }
                        else
                        {
                            this->ui_.subageLabel->setText({});
                            this->ui_.subageRow->setVisible(true);
                            this->ui_.subageIcon->setVisible(false);
                        }

                        this->updateUsercardSubGiftRow(subageInfo);
                    },
                    [this, isCurrentRequest] {
                        if (!isCurrentRequest())
                        {
                            return;
                        }

                        if (getSettings()->showUsercardSubage)
                        {
                            this->ui_.subageLabel->setText({});
                            this->ui_.subageRow->setVisible(true);
                            this->ui_.subageIcon->setVisible(false);
                        }
                        if (getSettings()->showUsercardSubGiftGifter)
                        {
                            this->hideUsercardSubGiftRow();
                        }
                    });
            }

            // get followage
            if (getSettings()->showUsercardFollowage)
            {
                auto *twitchChannel = dynamic_cast<TwitchChannel *>(
                    this->underlyingChannel_.get());
                if (twitchChannel &&
                    (twitchChannel->isBroadcaster() ||
                     twitchChannel->isMod()) &&
                    !twitchChannel->roomId().isEmpty())
                {
                    getHelix()->getChannelFollowers(
                        twitchChannel->roomId(), user.id,
                        [this, isCurrentRequest](const auto &response) {
                            if (!isCurrentRequest() ||
                                !getSettings()->showUsercardFollowage)
                            {
                                return;
                            }

                            if (response.specifiedFollower)
                            {
                                this->setUsercardFollowage(
                                    response.specifiedFollower->followedAt);
                            }
                            else
                            {
                                this->setUsercardFollowage(std::nullopt);
                            }
                        },
                        [this, isCurrentRequest](const auto &errorMessage) {
                            qCWarning(chatterinoTwitch)
                                << "Error getting follow age:" << errorMessage;
                            if (!isCurrentRequest() ||
                                !getSettings()->showUsercardFollowage)
                            {
                                return;
                            }

                            this->setUsercardFollowage(std::nullopt);
                        });
                }
            }

            getIvr()->getUser(
                user.login,
                [this, isCurrentRequest](const IvrUserProfile &profile) {
                    if (!isCurrentRequest())
                    {
                        return;
                    }

                    this->applyIvrUserProfile(profile);
                },
                [this, isCurrentRequest] {
                    if (!isCurrentRequest())
                    {
                        return;
                    }

                    if (getSettings()->showUsercardChatterCount)
                    {
                        this->ui_.chatterCountLabel->setText("Chatters: " %
                                                             TEXT_UNAVAILABLE);
                    }
                    if (getSettings()->showUsercardLastLive)
                    {
                        this->ui_.lastLiveLabel->setText("Last live: " %
                                                         TEXT_UNAVAILABLE);
                    }
                    if (getSettings()->showUsercardColor)
                    {
                        this->ui_.userColorRow->setProperty("copy-color", {});
                        this->ui_.userColorRow->setProperty("swatch-color", {});
                        this->ui_.userColorLabel->setText("Color: " %
                                                          TEXT_UNAVAILABLE);
                        this->updateUsercardStatusIcons();
                    }
                    if (getSettings()->showUsercardStatus)
                    {
                        this->ui_.statusLabel->setText("Status: " %
                                                       TEXT_UNAVAILABLE);
                    }
                });
        }

        // get roles
        getIvr()->getUserRoles(
            this->userName_,
            [this, isCurrentRequest](const IvrResolve &userInfo) {
                if (!isCurrentRequest())
                {
                    return;
                }

                QString rolesString = "";

                if (userInfo.isBot)
                {
                    rolesString += "Bot ";
                }
                if (userInfo.isPartner)
                {
                    rolesString += "Partner ";
                }
                if (userInfo.isAffiliate)
                {
                    rolesString += "Affiliate ";
                }
                if (userInfo.isStaff)
                {
                    rolesString += "Staff ";
                }
                if (userInfo.isExStaff)
                {
                    rolesString += "Ex-Staff ";
                }

                this->ui_.rolesLabel->setText((rolesString));

                if (userInfo.chatterCount >= 0)
                {
                    this->ui_.chatterCountLabel->setText(TEXT_CHATTERS.arg(
                        localizeNumbers(userInfo.chatterCount)));
                }
                else
                {
                    this->ui_.chatterCountLabel->setText(
                        TEXT_CHATTERS.arg(TEXT_UNAVAILABLE));
                }

                if (!userInfo.lastBroadcastStartedAt.isEmpty())
                {
                    this->ui_.lastLiveLabel->setText(TEXT_LAST_LIVE.arg(
                        userInfo.lastBroadcastStartedAt.section("T", 0, 0)));
                    this->ui_.lastLiveLabel->setToolTip(
                        formatLongFriendlyDuration(
                            QDateTime::fromString(
                                userInfo.lastBroadcastStartedAt,
                                Qt::ISODateWithMs),
                            QDateTime::currentDateTimeUtc()) +
                        u" ago"_s);
                    this->ui_.lastLiveLabel->setMouseTracking(true);
                }
                else
                {
                    this->ui_.lastLiveLabel->setText(
                        TEXT_LAST_LIVE.arg(TEXT_UNAVAILABLE));
                }

                if (!userInfo.chatColor.isEmpty())
                {
                    this->ui_.userColorRow->setProperty("copy-color",
                                                        userInfo.chatColor);
                    this->ui_.userColorRow->setProperty("swatch-color",
                                                        userInfo.chatColor);
                    this->ui_.userColorLabel->setText(
                        TEXT_COLOR.arg(userInfo.chatColor));
                    this->updateUsercardStatusIcons();
                }
                else
                {
                    this->ui_.userColorRow->setProperty("copy-color", {});
                    this->ui_.userColorRow->setProperty("swatch-color", {});
                    this->ui_.userColorLabel->setText(
                        TEXT_COLOR.arg(TEXT_UNAVAILABLE));
                    this->updateUsercardStatusIcons();
                }
            },
            [] {});

        // get pronouns
        if (getSettings()->showPronouns)
        {
            getApp()->getPronouns()->getUserPronoun(
                user.login,
                [this, isCurrentRequest](const auto userPronoun) {
                    runInGuiThread([this, isCurrentRequest,
                                    userPronoun = std::move(userPronoun)]() {
                        if (!isCurrentRequest() ||
                            this->ui_.pronounsLabel == nullptr)
                        {
                            return;
                        }
                        if (!userPronoun.isUnspecified())
                        {
                            this->ui_.pronounsLabel->setText(
                                TEXT_PRONOUNS.arg(userPronoun.format()));
                        }
                        else
                        {
                            this->ui_.pronounsLabel->setText(
                                TEXT_PRONOUNS.arg(TEXT_UNSPECIFIED));
                        }
                    });
                },
                [this, isCurrentRequest]() {
                    runInGuiThread([this, isCurrentRequest]() {
                        qCWarning(chatterinoTwitch) << "Error getting pronouns";
                        if (!isCurrentRequest())
                        {
                            return;
                        }
                        this->ui_.pronounsLabel->setText(
                            TEXT_PRONOUNS.arg(TEXT_UNSPECIFIED));
                    });
                });
        }
    };

    if (!this->userId_.isEmpty())
    {
        getHelix()->getUserById(this->userId_, onUserFetched,
                                onUserFetchFailed);
    }
    else
    {
        getHelix()->getUserByName(this->userName_, onUserFetched,
                                  onUserFetchFailed);
    }

    this->ui_.block->setEnabled(false);
    this->ui_.ignoreHighlights->setEnabled(false);
    this->ui_.notesAdd->setEnabled(false);

    bool isMyself =
        getApp()->getAccounts()->twitch.getCurrent()->getUserName().compare(
            this->userName_, Qt::CaseInsensitive) == 0;
    this->ui_.block->setVisible(!isMyself);
    this->ui_.ignoreHighlights->setVisible(!isMyself);
}

void UserInfoPopup::loadAvatar(const QString &userID, const QString &pictureURL,
                               bool isKick)
{
    auto filename =
        getApp()->getPaths().cacheDirectory() + "/" + hashUrl(pictureURL);
    QFile cacheFile(filename);
    if (cacheFile.exists() && cacheFile.open(QIODevice::ReadOnly))
    {
        // In this case, readAll will just return empty data.
        std::ignore = cacheFile.open(QIODevice::ReadOnly);
        QPixmap avatar{};

        avatar.loadFromData(cacheFile.readAll());
        this->ui_.avatarButton->setPixmap(avatar);
        this->avatarPixmap_ = std::move(avatar);
    }
    else
    {
        QNetworkRequest req(pictureURL);
        req.setHeader(QNetworkRequest::UserAgentHeader, "Chatterino");
        static auto *manager = new QNetworkAccessManager();
        auto *reply = manager->get(req);
        QObject::connect(reply, &QNetworkReply::finished, reply,
                         &QObject::deleteLater);

        QObject::connect(reply, &QNetworkReply::finished, this,
                         [this, reply, filename] {
                             if (reply->error() == QNetworkReply::NoError)
                             {
                                 const auto data = reply->readAll();

                                 QPixmap avatar;
                                 avatar.loadFromData(data);
                                 this->ui_.avatarButton->setPixmap(avatar);
                                 this->saveCacheAvatar(data, filename);
                                 this->avatarPixmap_ = std::move(avatar);
                             }
                             else
                             {
                                 this->ui_.avatarButton->setPixmap(QPixmap());
                             }
                         });
    }

    this->helixAvatarUrl_ = pictureURL;
    this->updateAvatarUrl();

    if (getSettings()->displaySevenTVAnimatedProfile ||
        getSettings()->showSevenTVUsercardButton)
    {
        this->loadSevenTVAvatar(userID, isKick);
    }
    if (!isKick)
    {
        this->loadJiltvUser(userID);
    }
}

void UserInfoPopup::clearJiltvUser()
{
    ++this->jiltvUserRequestGeneration_;
    this->jiltvUserID_.clear();
}

void UserInfoPopup::loadJiltvUser(const QString &twitchUserID)
{
    this->clearJiltvUser();
    if (twitchUserID.isEmpty() || !getSettings()->enableJiltv)
    {
        this->refreshSevenTVUserButtonVisibility();
        return;
    }

    // JilTV accounts by Twitch ID, from JilTV's public GraphQL API
    const QJsonObject body{
        {"query",
         "query($id:String!){userByPlatform(platform:TWITCH,platformId:$id)"
         "{id}}"},
        {"variables", QJsonObject{{"id", twitchUserID}}},
    };
    NetworkRequest(
        QUrl(Jiltv::instance().apiUrl() + QStringLiteral("/v1/graphql")),
        NetworkRequestType::Post)
        .json(body)
        .timeout(15000)
        .caller(this)
        .onSuccess([this, generation = this->jiltvUserRequestGeneration_](
                       const NetworkResult &result) {
            if (generation != this->jiltvUserRequestGeneration_)
            {
                return;
            }
            const auto id = result.parseJson()
                                .value("data")
                                .toObject()
                                .value("userByPlatform")
                                .toObject()
                                .value("id")
                                .toString();
            // Goes into a URL path, so only what JilTV's IDs are made of
            const bool valid =
                !id.isEmpty() && id.size() <= 64 &&
                std::ranges::all_of(id, [](QChar c) {
                    return c.isLetterOrNumber() || c == u'-' || c == u'_';
                });
            this->jiltvUserID_ = valid ? id : QString{};
            this->refreshSevenTVUserButtonVisibility();
        })
        .execute();
}

void UserInfoPopup::loadSevenTVAvatar(const QString &userID, bool isKick,
                                      bool allowAvatarDownload)
{
    const auto generation = ++this->seventvUserRequestGeneration_;
    if (userID.isEmpty())
    {
        this->seventvUserID_.clear();
        this->seventvUserLookupInFlight_ = false;
        this->seventvUserLookupFinished_ = true;
        this->refreshSevenTVUserButtonVisibility();
        return;
    }

    auto fmt = isKick ? SEVENTV_KICK_USER_API : SEVENTV_TWITCH_USER_API;
    const auto cacheKey = sevenTVUserCacheKey(userID, isKick);
    const auto cachedIt = sevenTVUserIDCache().constFind(cacheKey);
    const bool hadCachedUserID =
        cachedIt != sevenTVUserIDCache().constEnd() && !cachedIt->isEmpty();
    const bool needsAvatar =
        allowAvatarDownload && getSettings()->displaySevenTVAnimatedProfile;

    if (cachedIt != sevenTVUserIDCache().constEnd())
    {
        this->seventvUserID_ = *cachedIt;
        this->seventvUserLookupInFlight_ = false;
        this->seventvUserLookupFinished_ = true;
        this->refreshSevenTVUserButtonVisibility();

        if (!needsAvatar || this->seventvUserID_.isEmpty())
        {
            return;
        }
    }
    else
    {
        this->seventvUserID_.clear();
        this->seventvUserLookupInFlight_ = true;
        this->seventvUserLookupFinished_ = false;
        this->refreshSevenTVUserButtonVisibility();
    }

    NetworkRequest(fmt.arg(userID))
        .timeout(20000)
        .onSuccess([this, hack = std::weak_ptr<bool>(this->lifetimeHack_),
                    generation, cacheKey,
                    allowAvatarDownload](const NetworkResult &result) {
            if (!hack.lock() ||
                generation != this->seventvUserRequestGeneration_)
            {
                return;
            }

            const auto root = result.parseJson();
            const auto userObj = root["user"].toObject();
            this->seventvUserID_ = userObj["id"].toString();
            if (!this->seventvUserID_.isEmpty())
            {
                sevenTVUserIDCache().insert(cacheKey, this->seventvUserID_);
            }
            this->seventvUserLookupInFlight_ = false;
            this->seventvUserLookupFinished_ = true;
            this->refreshSevenTVUserButtonVisibility();

            if (!allowAvatarDownload ||
                !getSettings()->displaySevenTVAnimatedProfile)
            {
                return;
            }

            auto url = userObj["avatar_url"].toString();

            if (url.isEmpty())
            {
                return;
            }
            if (!url.startsWith(u"https:"))
            {
                url.prepend(u"https:");
            }
            this->seventvAvatarUrl_ = url;
            if (this->helixAvatarUrl_ == this->seventvAvatarUrl_)
            {
                return;
            }

            auto dotIdx = url.lastIndexOf('.') + 1;
            QByteArray format;
            if (dotIdx > 0)
            {
                auto end = url.size();
                auto queryIdx = url.lastIndexOf('?');
                if (queryIdx > dotIdx)
                {
                    end = queryIdx;
                }
                format = QStringView(url).sliced(dotIdx, end - dotIdx).toUtf8();
            }

            // We're implementing custom caching here,
            // because we need the cached file path.
            auto hash = hashUrl(url);
            auto filename = getApp()->getPaths().cacheDirectory() + "/" + hash;

            QFile cacheFile(filename);
            if (cacheFile.exists())
            {
                this->setSevenTVAvatar(filename, format);
                return;
            }

            QNetworkRequest req(url);

            // We're using this manager instead of the one provided
            // in NetworkManager, because we're on a different thread.
            static auto *manager = new QNetworkAccessManager();
            auto *reply = manager->get(req);
            QObject::connect(reply, &QNetworkReply::finished, reply,
                             &QObject::deleteLater);

            QObject::connect(reply, &QNetworkReply::finished, this,
                             [this, reply, url, filename, format] {
                                 if (reply->error() == QNetworkReply::NoError)
                                 {
                                     this->saveCacheAvatar(reply->readAll(),
                                                           filename);
                                     this->setSevenTVAvatar(filename, format);
                                 }
                                 else
                                 {
                                     qCWarning(chatterinoSeventv)
                                         << "Error fetching Profile Picture:"
                                         << reply->error();
                                 }
                                 reply->deleteLater();
                             });

            return;
        })
        .onError([this, hack = std::weak_ptr<bool>(this->lifetimeHack_),
                  generation, cacheKey,
                  hadCachedUserID](const NetworkResult &result) {
            if (!hack.lock() ||
                generation != this->seventvUserRequestGeneration_)
            {
                return;
            }

            const auto status = result.status();
            if (status && *status == 404)
            {
                sevenTVUserIDCache().insert(cacheKey, {});
            }
            else if (hadCachedUserID)
            {
                return;
            }

            this->seventvUserID_.clear();
            this->seventvUserLookupInFlight_ = false;
            this->seventvUserLookupFinished_ = true;
            this->refreshSevenTVUserButtonVisibility();
        })
        .execute();
}

void UserInfoPopup::setSevenTVAvatar(const QString &filename,
                                     const QByteArray &format)
{
    if (this->jiltvAvatarShown_)
    {
        return;  // the JilTV picture wins
    }
    auto *movie = new QMovie(filename, format, this);
    if (!movie->isValid())
    {
        qCWarning(chatterinoSeventv)
            << "Error reading Profile Picture, " << movie->lastErrorString();
        return;
    }

    QObject::connect(movie, &QMovie::frameChanged, this, [this, movie] {
        this->ui_.avatarButton->setPixmap(movie->currentPixmap());
    });

    movie->start();
    this->seventvAvatar_ = movie;
    this->ui_.switchAvatars->show();
    this->ui_.switchAvatars->setText(u"Show " % this->platformName());
    this->isTwitchAvatarShown_ = false;
    this->updateAvatarUrl();
}

void UserInfoPopup::loadJiltvAvatar(const QString &login)
{
    if (this->jiltvAvatarTimer_ == nullptr)
    {
        this->jiltvAvatarTimer_ = new QTimer(this);
        this->jiltvAvatarTimer_->setInterval(1000);
    }
    this->jiltvAvatarTimer_->stop();
    QObject::disconnect(this->jiltvAvatarTimer_, nullptr, this, nullptr);
    this->jiltvAvatarUrl_.clear();
    if (login.isEmpty() || !getSettings()->enableJiltv ||
        !getSettings()->showJiltvAvatars)
    {
        return;
    }
    auto tries = std::make_shared<int>(0);
    const auto check = [this, login, tries] {
        const auto url = Jiltv::instance().avatarUrl(login);
        if (url.isEmpty())
        {
            // Most people have none: give up after a few seconds
            if (++*tries >= 8)
            {
                this->jiltvAvatarTimer_->stop();
            }
            return;
        }
        this->jiltvAvatarTimer_->stop();
        if (url == this->jiltvAvatarUrl_)
        {
            return;
        }
        this->jiltvAvatarUrl_ = url;
        // Pictures are at most 2 MB; anything far bigger isn't loaded
        constexpr qint64 maxBytes = qint64{4} * 1024 * 1024;
        QPointer<UserInfoPopup> self(this);
        jiltv::uncachedAssetLoader().request({{
            .url = url,
            .complete =
                [self, url](jiltv::AssetResult result) {
                    runInGuiThread([self, url, result = std::move(result)] {
                        if (!result.ok() || !self ||
                            self->jiltvAvatarUrl_ != url ||
                            result.data.size() > maxBytes)
                        {
                            return;
                        }
                        self->setJiltvAvatar(result.data, url);
                    });
                },
            .wanted = {},
        }});
    };
    QObject::connect(this->jiltvAvatarTimer_, &QTimer::timeout, this, check);
    check();
    if (this->jiltvAvatarUrl_.isEmpty())
    {
        this->jiltvAvatarTimer_->start();
    }
}

void UserInfoPopup::setJiltvAvatar(const QByteArray &data, const QString &url)
{
    auto *buffer = new QBuffer(this);
    buffer->setData(data);
    buffer->open(QIODevice::ReadOnly);
    // Decoded frame by frame: an animation of up to 15 s
    auto *movie = new QMovie(buffer, "webp", this);
    if (!movie->isValid())
    {
        movie->deleteLater();
        buffer->deleteLater();
        return;
    }
    movie->setCacheMode(QMovie::CacheNone);
    if (this->seventvAvatar_ != nullptr)
    {
        this->seventvAvatar_->stop();
    }
    QObject::connect(movie, &QMovie::frameChanged, this, [this, movie] {
        if (this->seventvAvatar_ == movie && !this->isTwitchAvatarShown_)
        {
            this->ui_.avatarButton->setPixmap(movie->currentPixmap());
        }
    });
    // Shares the switch with 7TV's: "Show Twitch" goes back to the platform's
    this->seventvAvatar_ = movie;
    this->seventvAvatarUrl_ = url;
    this->jiltvAvatarShown_ = true;
    this->isTwitchAvatarShown_ = false;
    movie->start();
    this->ui_.switchAvatars->show();
    this->ui_.switchAvatars->setText(u"Show " % this->platformName());
    this->updateAvatarUrl();
}

void UserInfoPopup::saveCacheAvatar(const QByteArray &avatar,
                                    const QString &filename) const
{
    QFile outfile(filename);
    if (outfile.open(QIODevice::WriteOnly))
    {
        if (outfile.write(avatar) == -1)
        {
            qCWarning(chatterinoImage) << "Error writing to cache" << filename;
            this->ui_.avatarButton->setPixmap(QPixmap());
        }
    }
    else
    {
        qCWarning(chatterinoImage) << "Error writing to cache" << filename;
        this->ui_.avatarButton->setPixmap(QPixmap());
    }
}

void UserInfoPopup::updateNotes()
{
    static QRegularExpression onlySpaceRegex{"^\\s*$"};

    auto userData = getApp()->getUserData()->getUser(this->userId_);
    if (!userData.has_value() ||
        onlySpaceRegex.match(userData->notes).hasMatch())
    {
        this->ui_.notesPreview->setText("");
        this->ui_.notesPreview->setVisible(false);
        return;
    }

    this->ui_.notesPreview->setText(userData->notes);
    this->ui_.notesPreview->setVisible(true);
}

void UserInfoPopup::updateKickUserData()
{
    assert(this->isKick_);

    auto onChannelFetchFailed = [](UserInfoPopup *self) {
        // this can occur when the account doesn't exist.
        if (getSettings()->showUsercardFollowerCount)
        {
            self->ui_.followerCountLabel->setText(
                TEXT_FOLLOWERS.arg(TEXT_UNAVAILABLE));
            self->ui_.followerCountLabel->setVisible(true);
        }
        if (getSettings()->showUsercardCreatedDate)
        {
            self->ui_.createdDateLabel->setText(
                TEXT_CREATED.arg(TEXT_UNAVAILABLE));
            self->ui_.createdDateLabel->setVisible(true);
        }

        self->ui_.nameLabel->setText(self->userName_);

        self->ui_.userIDLabel->setText(u"ID " % TEXT_UNAVAILABLE);
        self->ui_.userIDLabel->setProperty("copy-text",
                                           TEXT_UNAVAILABLE.toString());

        self->seventvUserRequestGeneration_++;
        self->seventvUserID_.clear();
        self->seventvUserLookupInFlight_ = false;
        self->seventvUserLookupFinished_ = true;
        self->refreshSevenTVUserButtonVisibility();
    };
    auto fetchDefaultAvatar = [](UserInfoPopup *self) {
        // The "full" channel info doesn't include the profile picture.
        KickApi::privateChannelInfoSmall(
            self->userName_, [self = QPointer(self)](const auto &res) {
                if (!self || !res)
                {
                    return;
                }
                const auto &url = res->user.profilePictureURL;
                if (!url || *url == self->helixAvatarUrl_ ||
                    !self->helixAvatarUrl_.startsWith(u"https://kick.com"))
                {
                    return;
                }
                self->helixAvatarUrl_ = *url;
                self->updateAvatarUrl();
                self->loadCurrentAvatar();
            });
    };
    auto onChannelFetched = [fetchDefaultAvatar](
                                UserInfoPopup *self,
                                const KickPrivateChannelInfo &channel) {
        // Correct for when being opened with ID or slug/username mismatch.
        self->kickUserSlug_ = channel.slug;
        self->userName_ = channel.user.username;
        self->ui_.nameLabel->setText(channel.user.username);
        if (self->userName_.compare(self->kickUserSlug_, Qt::CaseInsensitive) !=
            0)
        {
            self->ui_.localizedNameLabel->setText(self->kickUserSlug_);
            self->ui_.localizedNameLabel->setProperty("copy-text",
                                                      self->kickUserSlug_);
            self->ui_.localizedNameLabel->setVisible(true);
            self->ui_.localizedNameCopyButton->setVisible(true);
        }

        // Ensure recent messages are shown
        self->updateLatestMessages();

        self->kickUserID_ = channel.user.userID;
        auto userIDStr = QString::number(self->kickUserID_);
        self->userId_ = u"kick:" % userIDStr;
        self->helixAvatarUrl_ = channel.user.profilePictureURL.value_or(
            u"https://kick.com/img/default-profile-pictures/default-avatar-2.webp"_s);
        self->updateAvatarUrl();
        self->loadCurrentAvatar();
        self->updateNotes();

        if (!channel.user.profilePictureURL.has_value())
        {
            fetchDefaultAvatar(self);
        }

        self->ui_.nameLabel->setText(channel.user.username);
        self->ui_.nameLabel->setProperty("copy-text", channel.user.username);

        self->setWindowTitle(TEXT_TITLE.arg(
            channel.user.username, self->underlyingChannel_->getName()));
        if (getSettings()->showUsercardCreatedDate)
        {
            self->ui_.createdDateLabel->setText(TEXT_CREATED.arg(
                channel.chatroom.createdAt.date().toString(Qt::ISODate)));
            self->ui_.createdDateLabel->setToolTip(
                formatLongFriendlyDuration(channel.chatroom.createdAt,
                                           QDateTime::currentDateTimeUtc()) +
                u" ago"_s);
            self->ui_.createdDateLabel->setMouseTracking(true);
            self->ui_.createdDateLabel->setVisible(true);
        }
        self->ui_.userIDLabel->setText(TEXT_USER_ID % userIDStr);
        self->ui_.userIDLabel->setProperty("copy-text", userIDStr);

        if (getSettings()->showUsercardFollowerCount)
        {
            self->ui_.followerCountLabel->setText(
                TEXT_FOLLOWERS.arg(localizeNumbers(channel.followersCount)));
            self->ui_.followerCountLabel->setVisible(true);
        }

        // get ignoreHighlights state
        bool isIgnoringHighlights = false;
        const auto &vector = getSettings()->blacklistedUsers.raw();
        for (const auto &blockedUser : vector)
        {
            if (self->userName_ == blockedUser.getPattern())
            {
                isIgnoringHighlights = true;
                break;
            }
        }
        if (getSettings()->isBlacklistedUser(self->userName_) &&
            !isIgnoringHighlights)
        {
            self->ui_.ignoreHighlights->setToolTip("Name matched by regex");
        }
        else
        {
            self->ui_.ignoreHighlights->setEnabled(true);
        }
        self->ui_.block->setChecked(/*is_ignoring=*/false);
        self->ui_.block->setEnabled(true);
        self->ui_.ignoreHighlights->setChecked(isIgnoringHighlights);
        self->ui_.notesAdd->setEnabled(true);
    };

    auto fetchChannelInfo = [self = QPointer(this), onChannelFetched,
                             onChannelFetchFailed](const QString &userName) {
        KickApi::privateChannelInfo(
            userName,
            [self, onChannelFetched, onChannelFetchFailed](const auto &res) {
                if (!self)
                {
                    return;
                }
                if (res)
                {
                    onChannelFetched(self.get(), *res);
                }
                else
                {
                    qCDebug(chatterinoKick)
                        << "Channel fetch failed" << res.error();
                    onChannelFetchFailed(self.get());
                }
            });
    };
    auto fetchUserInChannelInfo = [self = QPointer(this),
                                   channelName =
                                       this->underlyingChannel_->getName()](
                                      const QString &userName) {
        KickApi::privateUserInChannelInfo(
            userName, channelName, [self](const auto &res) {
                if (!self || !res)
                {
                    return;
                }

                self->setUsercardFollowage(res->followingSince);

                if (getSettings()->showUsercardSubage &&
                    res->subscriptionMonths)
                {
                    auto subageText = QString("Subscribed for %1 months")
                                          .arg(*res->subscriptionMonths);
                    if (getSettings()->showUsercardSubageRelativeTime)
                    {
                        subageText +=
                            formatUsercardYearsMonths(*res->subscriptionMonths);
                    }
                    self->ui_.subageLabel->setText(subageText);
                    self->updateUsercardStatusIcons();
                    self->ui_.subageRow->setVisible(true);
                    self->ui_.subageIcon->setVisible(true);
                }
                else if (getSettings()->showUsercardSubage)
                {
                    self->ui_.subageLabel->setText({});
                    self->ui_.subageRow->setVisible(true);
                    self->ui_.subageIcon->setVisible(false);
                }

                self->hideUsercardSubGiftRow();
            });
    };

    if (!this->userId_.isEmpty() && this->userName_.isEmpty())
    {
        std::array ids{static_cast<uint64_t>(this->userId_.toULongLong())};
        getKickApi()->getChannels(
            ids, [self = QPointer(this), onChannelFetchFailed, fetchChannelInfo,
                  fetchUserInChannelInfo](const auto &res) {
                if (!self)
                {
                    return;
                }
                if (!res || res->size() != 1)
                {
                    onChannelFetchFailed(self);
                    return;
                }
                fetchChannelInfo((*res)[0].slug);
                fetchUserInChannelInfo((*res)[0].slug);
            });
    }
    else
    {
        fetchChannelInfo(this->userName_);
        fetchUserInChannelInfo(this->userName_);
    }

    this->ui_.block->setEnabled(false);
    this->ui_.ignoreHighlights->setEnabled(false);
    this->ui_.notesAdd->setEnabled(false);

    bool isMyself = false;  // FIXME: kick account
    this->ui_.block->setVisible(!isMyself);
    this->ui_.ignoreHighlights->setVisible(!isMyself);
}

void UserInfoPopup::onKickProfilePictureClick(Qt::MouseButton button)
{
    assert(this->isKick_);
    auto channelURL = QUrl("https://kick.com/" + this->kickUserSlug_);

    switch (button)
    {
        case Qt::LeftButton: {
            QDesktopServices::openUrl(channelURL);
        }
        break;

        // largely the same as on Twitch
        case Qt::RightButton: {
            if (this->avatarUrl_.isEmpty())
            {
                return;
            }

            auto *menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);

            auto avatarUrl = this->avatarUrl_;

            // add context menu actions
            menu->addAction("Open &avatar in browser", this, [avatarUrl] {
                QDesktopServices::openUrl(QUrl(avatarUrl));
            });

            menu->addAction("Copy a&vatar link", this, [avatarUrl] {
                crossPlatformCopy(avatarUrl);
            });

            // we need to assign login name for msvc compilation
            auto username = this->userName_.toLower();
            menu->addAction(
                "Open channel in a new &popup window", this, [username] {
                    auto *app = getApp();
                    auto *split =
                        app->getWindows()
                            ->createWindow(WindowType::Popup, {.show = true})
                            .getNotebook()
                            .getOrAddSelectedPage()
                            ->appendNewSplit(false);
                    split->setChannel(
                        app->getKickChatServer()->getOrCreate(username));
                });

            menu->addAction("Open channel in a new &tab", this, [username] {
                SplitContainer *container = getApp()
                                                ->getWindows()
                                                ->getMainWindow()
                                                .getNotebook()
                                                .addPage(true);
                auto *split = new Split(container);
                split->setChannel(
                    getApp()->getKickChatServer()->getOrCreate(username));
                container->insertSplit(split);
            });

            menu->addAction("Open channel in &browser", this, [channelURL] {
                QDesktopServices::openUrl(channelURL);
            });

            this->appendCommonProfileActions(menu);

            menu->popup(QCursor::pos());
            menu->raise();
        }
        break;

        default:
            break;
    }
}

QString UserInfoPopup::showProfilePictureContextMenu()
{
    if (this->avatarUrl_.isEmpty())
    {
        return "No avatar is available for this user.";
    }

    if (this->isKick_)
    {
        this->onKickProfilePictureClick(Qt::RightButton);
        return {};
    }

    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    auto avatarUrl = this->avatarUrl_;
    auto channelURL =
        QUrl("https://www.twitch.tv/" + this->userName_.toLower());

    menu->addAction("Open &avatar in browser", this, [avatarUrl] {
        QDesktopServices::openUrl(QUrl(avatarUrl));
    });

    menu->addAction("Copy a&vatar link", this, [avatarUrl] {
        crossPlatformCopy(avatarUrl);
    });

    auto loginName = this->userName_.toLower();
    menu->addAction("Open channel in a new &popup window", this, [loginName] {
        auto *app = getApp();
        auto &window =
            app->getWindows()->createWindow(WindowType::Popup, {.show = true});
        auto *split =
            window.getNotebook().getOrAddSelectedPage()->appendNewSplit(false);
        split->setChannel(app->getTwitch()->getOrAddChannel(loginName));
    });

    menu->addAction("Open channel in a new &tab", this, [loginName] {
        ChannelPtr channel = getApp()->getTwitch()->getOrAddChannel(loginName);
        auto &notebook = getApp()->getWindows()->getMainWindow().getNotebook();
        SplitContainer *container = notebook.addPage(true);
        Split *split = new Split(container);
        split->setChannel(channel);
        container->insertSplit(split);
    });

    menu->addAction("Open channel in &browser", this, [channelURL] {
        QDesktopServices::openUrl(channelURL);
    });

    this->appendCommonProfileActions(menu);

    menu->popup(QCursor::pos());
    menu->raise();
    return {};
}

bool UserInfoPopup::canShowRoleManagementMenu() const
{
    if (!getSettings()->showUsercardRoleManagementMenu || this->isKick_ ||
        this->isYouTube_ || this->isTikTok_ || this->userName_.isEmpty() ||
        !this->underlyingChannel_)
    {
        return false;
    }

    auto *twitchChannel =
        dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
    if (twitchChannel == nullptr || twitchChannel->roomId().isEmpty())
    {
        return false;
    }

    const bool isMyself =
        getApp()->getAccounts()->twitch.getCurrent()->getUserName().compare(
            this->userName_, Qt::CaseInsensitive) == 0;
    const bool isChannelOwner =
        this->userName_.compare(twitchChannel->getName(),
                                Qt::CaseInsensitive) == 0;
    if (isMyself || isChannelOwner || this->isBroadcaster_)
    {
        return false;
    }

    const auto auth = MoltorinoAuth::resolveSavedBroadcasterToken(
        twitchChannel->roomId(), twitchChannel->getName());
    return auth.hasToken();
}

void UserInfoPopup::showRoleManagementMenu()
{
    if (this->ui_.rolesLabel == nullptr || !this->canShowRoleManagementMenu())
    {
        return;
    }

    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    const auto addAction = [this, menu](const QString &title,
                                        const QString &command,
                                        const QString &actionText) {
        menu->addAction(title, this, [this, command, actionText] {
            this->runRoleManagementCommand(command, actionText);
        });
    };

    addAction("Add lead moderator", "/leadmod", "add lead moderator to");
    addAction("Remove lead moderator", "/unleadmod",
              "remove lead moderator from");
    menu->addSeparator();
    addAction("Add editor", "/editor", "add editor to");
    addAction("Remove editor", "/uneditor", "remove editor from");

    menu->popup(this->ui_.rolesLabel->mapToGlobal(
        QPoint(0, this->ui_.rolesLabel->height())));
    menu->raise();
}

void UserInfoPopup::runRoleManagementCommand(const QString &command,
                                             const QString &actionText)
{
    if (!this->underlyingChannel_ || this->userName_.isEmpty())
    {
        return;
    }

    const bool wasPinned = this->ensurePinned();
    auto reply = QMessageBox::warning(
        this, "Confirm role change",
        QString("Are you sure you want to %1 %2 in #%3?")
            .arg(actionText, this->userName_,
                 this->underlyingChannel_->getName()),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (wasPinned)
    {
        this->togglePinned();
    }
    if (reply != QMessageBox::Yes)
    {
        return;
    }

    auto value = command + ' ' + this->userName_;
    value = getApp()->getCommands()->execCommand(
        value, this->underlyingChannel_, false);
    if (!value.isEmpty())
    {
        this->underlyingChannel_->sendMessage(value);
    }
}

void UserInfoPopup::updateUsercardStatusIcons()
{
    const auto boxSize = std::max(1, qRound(15 * this->scale()));
    const auto iconSize = std::max(1, qRound(14 * this->scale()));
    const bool isLight = getApp()->getThemes()->isLightTheme();
    const auto iconScale = this->devicePixelRatioF();

    auto updateIcon = [boxSize, iconScale](QLabel *label, const QString &path,
                                           int iconSize) {
        if (label == nullptr)
        {
            return;
        }

        label->setFixedSize(boxSize, boxSize);
        label->setAlignment(Qt::AlignCenter);
        label->setPixmap(renderUsercardStatusIcon(path, iconSize, iconScale));
    };

    auto updateColorSwatch = [this] {
        if (this->ui_.userColorSwatch == nullptr ||
            this->ui_.userColorRow == nullptr)
        {
            return;
        }

        auto colorText =
            this->ui_.userColorRow->property("copy-color").toString();
        if (colorText.isEmpty())
        {
            colorText =
                this->ui_.userColorRow->property("swatch-color").toString();
        }

        const QColor color(colorText);
        const auto swatchSize = std::max(1, qRound(8 * this->scale()));
        this->ui_.userColorSwatch->setFixedSize(swatchSize, swatchSize);
        if (color.isValid())
        {
            this->ui_.userColorSwatch->setStyleSheet(
                QString("QFrame#UsercardColorSwatch { background: %1; "
                        "border-radius: %2px; }")
                    .arg(color.name(QColor::HexRgb))
                    .arg(std::max(1, qRound(2 * this->scale()))));
        }
        else
        {
            this->ui_.userColorSwatch->setStyleSheet({});
        }
    };

    updateIcon(this->ui_.followageIcon,
               isLight ? ":/buttons/usercardFollow-lightMode.svg"
                       : ":/buttons/usercardFollow-darkMode.svg",
               iconSize);
    updateIcon(this->ui_.subageIcon,
               isLight ? ":/buttons/usercardSub-lightMode.svg"
                       : ":/buttons/usercardSub-darkMode.svg",
               iconSize);
    updateIcon(this->ui_.subGiftIcon,
               isLight ? ":/buttons/usercardGift-lightMode.svg"
                       : ":/buttons/usercardGift-darkMode.svg",
               iconSize);
    updateColorSwatch();
}

void UserInfoPopup::setUsercardFollowage(
    const std::optional<QDateTime> &followedAt)
{
    if (!getSettings()->showUsercardFollowage)
    {
        this->ui_.followageLabel->setText({});
        this->ui_.followageLabel->setToolTip({});
        this->ui_.followageRow->setVisible(false);
        this->ui_.followageIcon->setVisible(false);
        return;
    }

    if (!followedAt || !followedAt->isValid())
    {
        this->ui_.followageLabel->setText({});
        this->ui_.followageLabel->setToolTip({});
        this->ui_.followageRow->setVisible(true);
        this->ui_.followageIcon->setVisible(false);
        return;
    }

    const auto followedDate = followedAt->toLocalTime().date();
    auto relativeTime = QString();
    if (getSettings()->showUsercardFollowageRelativeTime)
    {
        relativeTime = formatUsercardFollowRelativeTime(followedDate);
    }
    this->ui_.followageLabel->setText(
        "Following since " + followedDate.toString(Qt::ISODate) + relativeTime);
    this->ui_.followageLabel->setToolTip(
        formatLongFriendlyDuration(*followedAt,
                                   QDateTime::currentDateTimeUtc()) +
        u" ago"_s);
    this->ui_.followageLabel->setMouseTracking(true);
    this->updateUsercardStatusIcons();
    this->ui_.followageRow->setVisible(true);
    this->ui_.followageIcon->setVisible(true);
}

void UserInfoPopup::updateUsercardSubGiftRow(const IvrSubage &subageInfo)
{
    if (!getSettings()->showUsercardSubGiftGifter || !subageInfo.isSubbed ||
        !subageInfo.isGiftSub())
    {
        this->hideUsercardSubGiftRow();
        return;
    }

    const auto gifterName = subageInfo.giftGifterName();
    this->ui_.subGiftLabel->setText(
        gifterName.isEmpty() ? QString("Gifted by an anonymous user")
                             : QString("Gifted by %1").arg(gifterName));
    this->updateUsercardStatusIcons();
    this->ui_.subGiftRow->setVisible(true);
    this->ui_.subGiftIcon->setVisible(true);
}

void UserInfoPopup::hideUsercardSubGiftRow()
{
    this->ui_.subGiftLabel->setText({});
    this->ui_.subGiftLabel->setToolTip({});
    this->ui_.subGiftRow->setVisible(false);
    this->ui_.subGiftIcon->setVisible(false);
}

void UserInfoPopup::resetUsercardInfoRows()
{
    auto *settings = getSettings();
    const bool showTwitchProfileRows =
        !this->isKick_ && !this->isYouTube_ && !this->isTikTok_;

    this->ui_.followerCountLabel->setText(TEXT_FOLLOWERS.arg(""));
    this->ui_.followerCountLabel->setVisible(
        settings->showUsercardFollowerCount);

    this->ui_.createdDateLabel->setText(TEXT_CREATED.arg(""));
    this->ui_.createdDateLabel->setToolTip({});
    this->ui_.createdDateLabel->setVisible(settings->showUsercardCreatedDate);

    this->ui_.followageLabel->setText({});
    this->ui_.followageLabel->setToolTip({});
    this->ui_.followageRow->setVisible(settings->showUsercardFollowage);
    this->ui_.followageIcon->setVisible(false);

    this->ui_.subageLabel->setText({});
    this->ui_.subageRow->setVisible(settings->showUsercardSubage);
    this->ui_.subageIcon->setVisible(false);

    this->hideUsercardSubGiftRow();

    this->ui_.chatterCountLabel->setText("Chatters: ...");
    this->ui_.chatterCountLabel->setVisible(
        showTwitchProfileRows && settings->showUsercardChatterCount &&
        settings->showUserinfoPopupChatters.getValue());
    this->ui_.lastLiveLabel->setText("Last live: 0000-00-00");
    this->ui_.lastLiveLabel->setToolTip({});
    this->ui_.lastLiveLabel->setVisible(
        showTwitchProfileRows && settings->showUsercardLastLive &&
        settings->showUserinfoPopupLastLive.getValue());
    this->ui_.userColorLabel->setText("Color: #FFFFFF");
    this->ui_.userColorRow->setProperty("copy-color", {});
    this->ui_.userColorRow->setProperty("swatch-color", "#FFFFFF");
    this->ui_.userColorSwatch->setStyleSheet(
        "QFrame#UsercardColorSwatch { background: #FFFFFF; "
        "border-radius: 2px; }");
    this->ui_.userColorRow->setVisible(
        showTwitchProfileRows && settings->showUsercardColor &&
        settings->showUserinfoPopupColor.getValue());
    this->ui_.statusLabel->setText("Status: ...");
    this->ui_.statusLabel->setVisible(showTwitchProfileRows &&
                                      settings->showUsercardStatus);
    this->ui_.bannedAvatarLabel->hide();

    this->isUserLive_ = false;
    this->liveViewerCount_ = 0;
    if (this->ui_.liveIndicator)
    {
        this->ui_.liveIndicator->hide();
    }

    this->updateUsercardStatusIcons();
    this->refreshSeventvPaint();
}

void UserInfoPopup::loadIvrBanner(const QString &bannerUrl)
{
    const auto generation = ++this->ivrBannerRequestGeneration_;
    this->ivrBannerUrl_ = bannerUrl;

    if (this->ui_.ivrBanner == nullptr)
    {
        return;
    }

    this->ui_.ivrBanner->setPixmap(QPixmap{});
    this->ui_.ivrBanner->hide();

    const QUrl url(bannerUrl);
    if (bannerUrl.isEmpty() || !url.isValid() ||
        url.scheme() != QStringLiteral("https") || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.port(443) != 443)
    {
        return;
    }

    // Banners are a few hundred KB; anything far bigger isn't loaded
    constexpr qint64 maxBannerBytes = qint64{5} * 1024 * 1024;

    QNetworkRequest req{url};
    req.setHeader(QNetworkRequest::UserAgentHeader, "Chatterino");
    req.setTransferTimeout(10000);
    static auto *manager = new QNetworkAccessManager();
    auto *reply = manager->get(req);
    QObject::connect(reply, &QNetworkReply::finished, reply,
                     &QObject::deleteLater);
    QObject::connect(this, &QObject::destroyed, reply, &QNetworkReply::abort);
    QObject::connect(
        reply, &QNetworkReply::downloadProgress, reply,
        [reply](qint64 received, qint64 total) {
            if (received > maxBannerBytes || total > maxBannerBytes)
            {
                reply->abort();
            }
        });
    QObject::connect(
        reply, &QNetworkReply::finished, this,
        [this, reply, generation, bannerUrl] {
            if (reply->error() != QNetworkReply::NoError ||
                generation != this->ivrBannerRequestGeneration_ ||
                bannerUrl != this->ivrBannerUrl_ ||
                this->ui_.ivrBanner == nullptr)
            {
                return;
            }

            QPixmap pixmap;
            if (!pixmap.loadFromData(reply->readAll()) || pixmap.isNull())
            {
                return;
            }

            this->ui_.ivrBanner->setPixmap(std::move(pixmap));
            // A JilTV banner wins over the Twitch one
            this->ui_.ivrBanner->setVisible(this->ui_.jiltvBanner == nullptr ||
                                            this->ui_.jiltvBanner->isHidden());
        });
}

void UserInfoPopup::applyIvrUserProfile(const IvrUserProfile &profile)
{
    auto *settings = getSettings();

    this->ui_.bannedAvatarLabel->setVisible(profile.banned);

    this->loadIvrBanner(profile.banner);

    if (settings->showUsercardChatterCount &&
        settings->showUserinfoPopupChatters.getValue())
    {
        this->ui_.chatterCountLabel->setText(
            profile.chatterCount
                ? "Chatters: " + localizeNumbers(*profile.chatterCount)
                : "Chatters: " % TEXT_UNAVAILABLE);
        this->ui_.chatterCountLabel->setVisible(true);
    }

    if (settings->showUsercardLastLive &&
        settings->showUserinfoPopupLastLive.getValue())
    {
        const auto lastLive = formatIvrDate(profile.lastBroadcastStartedAt);
        if (lastLive.isEmpty())
        {
            this->ui_.lastLiveLabel->setText("Last live: " % TEXT_UNAVAILABLE);
            this->ui_.lastLiveLabel->setToolTip({});
        }
        else
        {
            this->ui_.lastLiveLabel->setText("Last live: " + lastLive);
            if (!profile.lastBroadcastTitle.isEmpty())
            {
                this->ui_.lastLiveLabel->setToolTip(profile.lastBroadcastTitle);
                this->ui_.lastLiveLabel->setMouseTracking(true);
            }
        }
        this->ui_.lastLiveLabel->setVisible(true);
    }

    if (settings->showUsercardColor &&
        settings->showUserinfoPopupColor.getValue())
    {
        const QColor color(profile.chatColor);
        if (color.isValid())
        {
            const auto colorHex = color.name(QColor::HexRgb).toUpper();
            this->ui_.userColorRow->setProperty("copy-color", colorHex);
            this->ui_.userColorRow->setProperty("swatch-color", colorHex);
            this->ui_.userColorLabel->setText("Color: " + colorHex);
            this->updateUsercardStatusIcons();
            this->ui_.userColorRow->setVisible(true);
            this->updateSeventvPaintPixmap();
        }
        else
        {
            this->ui_.userColorRow->setProperty("copy-color", {});
            this->ui_.userColorRow->setProperty("swatch-color", {});
            this->ui_.userColorLabel->setText("Color: " % TEXT_UNAVAILABLE);
            this->ui_.userColorRow->setVisible(true);
            this->updateSeventvPaintPixmap();
        }
    }

    if (settings->showUsercardStatus)
    {
        this->ui_.statusLabel->setText("Status: " +
                                       formatUsercardStatus(profile));
        this->ui_.statusLabel->setVisible(true);
    }
}

void UserInfoPopup::refreshSevenTVUserButtonVisibility()
{
    if (this->ui_.sevenTVUserLabel == nullptr)
    {
        return;
    }

    // A JilTV account takes the place of the 7TV profile
    if (!this->jiltvUserID_.isEmpty() && getSettings()->showJiltvUsercardButton)
    {
        this->ui_.sevenTVUserLabel->setText(QStringLiteral("JilTV"));
        this->ui_.sevenTVUserLabel->setVisible(true);
        this->ui_.sevenTVUserLabel->setEnabled(true);
        this->ui_.sevenTVUserLabel->setToolTip("Open JilTV profile");
        return;
    }
    this->ui_.sevenTVUserLabel->setText(QStringLiteral("7TV"));

    const bool settingEnabled = getSettings()->showSevenTVUsercardButton;
    const bool hasSevenTVUser = !this->seventvUserID_.isEmpty();
    const bool lookupPending =
        !this->seventvUserLookupFinished_ && !hasSevenTVUser;
    const bool shouldShow = settingEnabled && (lookupPending || hasSevenTVUser);

    this->ui_.sevenTVUserLabel->setVisible(shouldShow);
    this->ui_.sevenTVUserLabel->setEnabled(settingEnabled && hasSevenTVUser);

    if (hasSevenTVUser)
    {
        this->ui_.sevenTVUserLabel->setToolTip("Open 7TV profile");
    }
    else if (this->seventvUserLookupInFlight_)
    {
        this->ui_.sevenTVUserLabel->setToolTip("Checking 7TV profile...");
    }
    else if (this->seventvUserLookupFinished_)
    {
        this->ui_.sevenTVUserLabel->setToolTip("No 7TV profile found");
    }
    else
    {
        this->ui_.sevenTVUserLabel->setToolTip("7TV profile not loaded yet");
    }
}

void UserInfoPopup::resetNameHistory()
{
    ++this->nameHistoryRequestGeneration_;
    if (this->nameHistoryMenu_ != nullptr)
    {
        this->nameHistoryMenu_->close();
        this->nameHistoryMenu_ = nullptr;
    }
    this->nameHistoryLogin_.clear();
    this->nameHistoryEntries_.clear();
    this->nameHistoryLoading_ = false;
    this->nameHistoryLoaded_ = false;
    this->applyCachedNameHistory();
    this->updateNameHistoryButton();
}

bool UserInfoPopup::applyCachedNameHistory()
{
    if (this->userName_.isEmpty() || this->userId_.isEmpty() || this->isKick_ ||
        this->isYouTube_ || this->isTikTok_)
    {
        return false;
    }

    const auto login = normalizeTwitchNameHistoryLogin(this->userName_);
    if (login.isEmpty())
    {
        return false;
    }

    auto cached = getCachedTwitchNameHistory(this->userId_, login);
    if (!cached)
    {
        return false;
    }

    this->nameHistoryLogin_ = login;
    this->nameHistoryEntries_ = cached->entries;
    this->nameHistoryLoading_ = false;
    this->nameHistoryLoaded_ = true;
    return true;
}

void UserInfoPopup::updateNameHistoryButton()
{
    if (this->ui_.nameHistoryButton == nullptr)
    {
        return;
    }

    const bool canShow = getSettings()->showUsercardNameHistoryButton &&
                         !this->isKick_ && !this->isYouTube_ &&
                         !this->isTikTok_ && !this->userName_.isEmpty();
    this->ui_.nameHistoryButton->setVisible(canShow);
    this->ui_.nameHistoryButton->setEnabled(canShow &&
                                            !this->userId_.isEmpty());
    this->ui_.nameHistoryButton->setText(this->nameHistoryLoading_ ? "..."
                                                                   : "aka");

    if (!canShow)
    {
        if (this->nameHistoryMenu_ != nullptr)
        {
            this->nameHistoryMenu_->close();
            this->nameHistoryMenu_ = nullptr;
        }
        this->ui_.nameHistoryButton->setToolTip({});
        return;
    }
    if (this->userId_.isEmpty())
    {
        this->ui_.nameHistoryButton->setToolTip(
            "Name history loads after Twitch profile data.");
        return;
    }
    if (this->nameHistoryLoading_)
    {
        this->ui_.nameHistoryButton->setToolTip("Fetching name history...");
        return;
    }
    const auto login = normalizeTwitchNameHistoryLogin(this->userName_);
    if (this->nameHistoryLoaded_ && this->nameHistoryLogin_ == login &&
        this->nameHistoryEntries_.empty())
    {
        this->ui_.nameHistoryButton->setToolTip("No name history found");
        return;
    }

    this->ui_.nameHistoryButton->setToolTip("Show name history");
}

void UserInfoPopup::updateUsercardBadges()
{
    auto *strip = this->ui_.badgeStrip;
    if (strip == nullptr || this->ui_.latestMessages == nullptr)
    {
        return;
    }

    // The badges of the user's newest message; without one, the badges that
    // don't depend on a message.
    MessagePtr source;
    if (getSettings()->showUsercardBadges)
    {
        if (this->usercardMessagesChannel_)
        {
            const auto snapshot =
                this->usercardMessagesChannel_->getMessageSnapshot();
            for (const auto &message : std::views::reverse(snapshot))
            {
                if (!message->loginName.isEmpty() &&
                    !message->flags.has(MessageFlag::System))
                {
                    source = message;
                    break;
                }
            }
        }
        if (!source && !this->userId_.isEmpty())
        {
            if (auto *twitchChannel = dynamic_cast<TwitchChannel *>(
                    this->underlyingChannel_.get()))
            {
                source = MessageBuilder::makeSelfBadgePreviewMessage(
                    twitchChannel, this->userId_, this->userName_,
                    this->userName_, std::nullopt, {}, {});
            }
        }
    }

    struct Badge {
        ImagePtr image;
        QString tooltip;
    };
    std::vector<Badge> badges;
    QString key;
    bool loading = false;
    if (source)
    {
        // Like in the chat, only the kinds of badges that are turned on.
        const auto visible = this->ui_.latestMessages->getFlags();
        for (const auto &element : source->elements)
        {
            const auto *badge =
                dynamic_cast<const BadgeElement *>(element.get());
            if (badge == nullptr || !visible.hasAny(badge->getFlags()))
            {
                continue;
            }
            const auto emote = badge->getEmote();
            auto image = emote->images.getImage2();
            if (image->isEmpty())
            {
                image = emote->images.getImage1();
            }
            auto pixmap = image->pixmapOrLoad();
            loading = loading || !pixmap;
            key += emote->name.string;
            key += pixmap ? QStringLiteral("|1;") : QStringLiteral("|0;");
            badges.push_back({image, badge->getTooltip()});
        }
    }
    key += QString::number(this->scale());

    // Images still loading: look again in a moment.
    if (loading && this->usercardBadgeLoadRetries_ < 40)
    {
        ++this->usercardBadgeLoadRetries_;
        QTimer::singleShot(250, this, [this] {
            this->updateUsercardBadges();
        });
    }
    else if (!loading)
    {
        this->usercardBadgeLoadRetries_ = 0;
    }

    if (key == this->usercardBadgesKey_)
    {
        return;
    }
    this->usercardBadgesKey_ = key;

    auto *layout = strip->layout();
    while (auto *item = layout->takeAt(0))
    {
        delete item->widget();
        delete item;
    }

    const int size = std::max(1, qRound(18 * this->scale()));
    // Starts where the text of the labels below does.
    layout->setContentsMargins(qRound(8 * this->scale()), 0, 0, 0);
    this->usercardAnimatedBadges_.clear();
    if (this->usercardBadgeTooltip_ != nullptr)
    {
        this->usercardBadgeTooltip_->hide();
    }
    for (const auto &badge : badges)
    {
        auto *label = new UsercardBadgeLabel(strip);
        label->setFixedSize(size, size);
        label->hovered = [this, tooltip = badge.tooltip](bool hovered) {
            if (!hovered || tooltip.isEmpty())
            {
                if (this->usercardBadgeTooltip_ != nullptr)
                {
                    this->usercardBadgeTooltip_->hide();
                }
                return;
            }
            if (this->usercardBadgeTooltip_ == nullptr)
            {
                this->usercardBadgeTooltip_ = new TooltipWidget(this);
            }
            this->usercardBadgeTooltip_->setOne(TooltipEntry{
                .image = nullptr,
                .text = tooltip,
            });
            this->usercardBadgeTooltip_->moveTo(
                QCursor::pos() + QPoint(16, 16),
                widgets::BoundsChecking::CursorPosition);
            this->usercardBadgeTooltip_->show();
        };
        // Without it the popup takes the label for a place to drag the
        // window at, and no tooltip shows.
        label->setMouseTracking(true);
        this->setUsercardBadgePixmap(label, badge.image);
        if (badge.image->animated())
        {
            this->usercardAnimatedBadges_.emplace_back(label, badge.image);
        }
        layout->addWidget(label);
    }
    layout->addItem(
        new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum));
    strip->setVisible(!badges.empty());
}

void UserInfoPopup::setUsercardBadgePixmap(QLabel *label, const ImagePtr &image)
{
    const auto pixmap = image->pixmapOrLoad();
    if (!pixmap)
    {
        return;
    }
    const auto dpr = this->devicePixelRatioF();
    auto scaled = pixmap->scaled(label->size() * dpr, Qt::KeepAspectRatio,
                                 Qt::SmoothTransformation);
    scaled.setDevicePixelRatio(dpr);
    label->setPixmap(scaled);
}

void UserInfoPopup::updateVanityButton()
{
    if (this->ui_.vanityLabel == nullptr)
    {
        return;
    }

    this->ui_.vanityLabel->setVisible(!this->isKick_ && !this->isYouTube_ &&
                                      !this->isTikTok_ &&
                                      !this->userName_.isEmpty());
}

void UserInfoPopup::updateBadgesButton()
{
    if (this->ui_.badgesLabel == nullptr)
    {
        return;
    }

    // The earned badges are Twitch's, read in the chat of the channel
    bool canShow = !this->isKick_ && !this->isYouTube_ && !this->isTikTok_ &&
                   !this->userName_.isEmpty() && this->underlyingChannel_ &&
                   !this->underlyingChannel_->getName().isEmpty();

    if (canShow && this->channel_)
    {
        const auto type = this->channel_->getType();
        if (type == Channel::Type::TwitchLive ||
            type == Channel::Type::TwitchWhispers ||
            type == Channel::Type::Misc || type == Channel::Type::Kick)
        {
            canShow = false;
        }
    }

    this->ui_.badgesLabel->setVisible(canShow);
    this->ui_.badgesLabel->setEnabled(canShow);
    this->ui_.badgesLabel->setToolTip(canShow ? "View earned Twitch badges"
                                              : QString());
}

void UserInfoPopup::openBadgesDialog()
{
    if (this->isKick_ || this->isYouTube_ || this->isTikTok_ ||
        this->userName_.isEmpty() || !this->underlyingChannel_)
    {
        return;
    }

    const auto channelName = this->underlyingChannel_->getName();
    if (channelName.isEmpty())
    {
        return;
    }

    const auto displayName = this->ui_.nameLabel != nullptr
                                 ? this->ui_.nameLabel->getText()
                                 : this->userName_;
    auto *twitchChannel =
        dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
    UserBadgesDialog::showDialog(this->userName_, channelName, displayName,
                                 twitchChannel, this);
}

void UserInfoPopup::openVanityPage()
{
    if (this->isKick_ || this->isYouTube_ || this->isTikTok_ ||
        this->userName_.isEmpty())
    {
        return;
    }

    QUrl url("https://vanity.zonian.dev/");
    QUrlQuery query;
    query.addQueryItem("u", this->userName_);
    // whispers, mentions etc. aren't real channels the site could look up
    if (auto *twitchChannel =
            dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get());
        twitchChannel && !twitchChannel->isEmpty())
    {
        query.addQueryItem("c", twitchChannel->getName());
    }
    url.setQuery(query);
    QDesktopServices::openUrl(url);
}

void UserInfoPopup::showNameHistoryMenu()
{
    if (this->ui_.nameHistoryButton == nullptr || this->userName_.isEmpty() ||
        this->userId_.isEmpty() || this->isKick_ || this->isYouTube_ ||
        this->isTikTok_)
    {
        return;
    }
    if (this->nameHistoryLoading_)
    {
        this->openNameHistoryMenu("Fetching name history...");
        return;
    }

    if (this->applyCachedNameHistory())
    {
        this->updateNameHistoryButton();
        this->openNameHistoryMenu();
        return;
    }

    const auto login = normalizeTwitchNameHistoryLogin(this->userName_);
    if (this->nameHistoryLoaded_ && this->nameHistoryLogin_ == login)
    {
        this->openNameHistoryMenu();
        return;
    }

    this->requestNameHistory();
}

void UserInfoPopup::openNameHistoryMenu(const QString &statusText)
{
    auto *button = this->ui_.nameHistoryButton;
    if (button == nullptr || !button->isVisible())
    {
        return;
    }

    if (this->nameHistoryMenu_ != nullptr)
    {
        this->nameHistoryMenu_->close();
    }

    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    this->nameHistoryMenu_ = menu;

    if (!statusText.isEmpty())
    {
        auto *status = menu->addAction(statusText);
        status->setEnabled(false);
    }
    else if (this->nameHistoryEntries_.empty())
    {
        auto *empty = menu->addAction("No name history found");
        empty->setEnabled(false);
    }
    else
    {
        for (const auto &entry : this->nameHistoryEntries_)
        {
            auto *action = new QWidgetAction(menu);
            action->setDefaultWidget(new NameHistoryMenuRow(
                entry.login, entry.leftText, entry.rightText, menu));
            menu->addAction(action);
        }

        if (static_cast<int>(this->nameHistoryEntries_.size()) >=
            TWITCH_NAME_HISTORY_LIMIT)
        {
            menu->addSeparator();
            auto *limited =
                menu->addAction(QString("Showing latest %1 names")
                                    .arg(TWITCH_NAME_HISTORY_LIMIT));
            limited->setEnabled(false);
        }
    }

    menu->popup(button->mapToGlobal(QPoint(0, button->height())));
}

void UserInfoPopup::requestNameHistory()
{
    if (this->userName_.isEmpty() || this->userId_.isEmpty() || this->isKick_ ||
        this->isYouTube_ || this->isTikTok_)
    {
        return;
    }

    const auto login = normalizeTwitchNameHistoryLogin(this->userName_);
    if (login.isEmpty())
    {
        return;
    }

    const auto generation = ++this->nameHistoryRequestGeneration_;
    const auto userId = this->userId_;
    this->nameHistoryLogin_ = login;
    this->nameHistoryEntries_.clear();
    this->nameHistoryLoading_ = true;
    this->nameHistoryLoaded_ = false;
    this->updateNameHistoryButton();
    this->openNameHistoryMenu("Fetching name history...");

    const QPointer<UserInfoPopup> self(this);

    fetchTwitchNameHistoryByUserId(
        userId, login,
        [self, generation, userId, login](TwitchNameHistory history) mutable {
            if (!self || generation != self->nameHistoryRequestGeneration_ ||
                self->userId_ != userId ||
                normalizeTwitchNameHistoryLogin(self->userName_) != login)
            {
                return;
            }

            self->nameHistoryLogin_ = login;
            self->nameHistoryEntries_ = std::move(history.entries);
            self->nameHistoryLoading_ = false;
            self->nameHistoryLoaded_ = true;
            self->updateNameHistoryButton();
            self->openNameHistoryMenu();
        },
        [self, generation, userId, login](const QString &error) {
            if (!self || generation != self->nameHistoryRequestGeneration_ ||
                self->userId_ != userId ||
                normalizeTwitchNameHistoryLogin(self->userName_) != login)
            {
                return;
            }

            qCWarning(chatterinoWidget)
                << "Failed to fetch name history:" << error;
            self->nameHistoryEntries_.clear();
            self->nameHistoryLoading_ = false;
            self->nameHistoryLoaded_ = false;
            self->updateNameHistoryButton();
            self->openNameHistoryMenu("Name history unavailable");
        });
}

QStringView UserInfoPopup::platformName() const
{
    if (this->isKick_)
    {
        return u"Kick";
    }
    return u"Twitch";
}

void UserInfoPopup::appendCommonProfileActions(QMenu *menu)
{
    if (!this->isKick_ && !this->userName_.isEmpty())
    {
        menu->addAction("Open profile in &ChatVault", this,
                        [url = chatVaultTwitchChannelUrl(this->userName_)] {
                            QDesktopServices::openUrl(QUrl(url));
                        });

        menu->addAction("Open profile in Lur&kology", this,
                        [url = lurkologyTwitchProfileUrl(this->userName_)] {
                            QDesktopServices::openUrl(QUrl(url));
                        });

        menu->addAction("Open channel &logs in browser", this,
                        [username = this->userName_] {
                            QDesktopServices::openUrl(QUrl(
                                "https://lurkology.com/logs?c=" + username));
                        });
    }

    if (!this->jiltvUserID_.isEmpty())
    {
        menu->addAction(
            "Open &JilTV user in browser", this, [id = this->jiltvUserID_] {
                QDesktopServices::openUrl(
                    QUrl(QStringLiteral("https://jiltv.app/users/") + id));
            });
    }

    if (!this->seventvUserID_.isEmpty())
    {
        menu->addAction(
            "Open &7TV user in browser", this, [id = this->seventvUserID_] {
                QDesktopServices::openUrl(QUrl(SEVENTV_USER_PAGE % id));
            });
    }
}

void UserInfoPopup::executeUsercardModerationAction(
    const UsercardModerationRequest &request)
{
    if (!this->underlyingChannel_)
    {
        return;
    }

    QString value;
    switch (request.action)
    {
        case UsercardModerationAction::Ban: {
            value = appendModerationReason("/ban " + this->userName_,
                                           request.reason);
        }
        break;

        case UsercardModerationAction::Unban: {
            value = "/unban " + this->userName_;
        }
        break;

        case UsercardModerationAction::Timeout: {
            if (request.durationSeconds <= 0)
            {
                return;
            }

            value = appendModerationReason(
                "/timeout " + this->userName_ + " " +
                    QString::number(request.durationSeconds) + 's',
                request.reason);
        }
        break;
    }

    value = getApp()->getCommands()->execCommand(
        value, this->underlyingChannel_, false);
    this->underlyingChannel_->sendMessage(value);
}

void UserInfoPopup::showUsercardModerationReasonPopup(
    const UsercardModerationRequest &request)
{
    if (request.action == UsercardModerationAction::Unban)
    {
        this->executeUsercardModerationAction(request);
        return;
    }

    if (this->moderationReasonPopup_)
    {
        this->moderationReasonPopup_->close();
    }

    const bool wasPinned = this->ensurePinned();

    const auto isBan = request.action == UsercardModerationAction::Ban;
    const auto initialReason =
        getSettings()->timeoutReasonPromptPrefillSavedReason.getValue()
            ? request.reason
            : QString();
    auto *popup = new ModerationReasonPopup(
        isBan ? "Ban reason" : "Timeout reason", "optional reason",
        initialReason,
        getSettings()->timeoutReasonPromptShowSendButton.getValue(),
        [self = QPointer<UserInfoPopup>(this),
         request](QString reason) mutable {
            if (!self)
            {
                return;
            }

            auto updatedRequest = request;
            updatedRequest.reason = reason;
            updatedRequest.promptForReason = false;
            self->executeUsercardModerationAction(updatedRequest);
        },
        this);

    popup->setAttribute(Qt::WA_DeleteOnClose);
    this->moderationReasonPopup_ = popup;
    if (wasPinned)
    {
        auto didRestorePin = std::make_shared<bool>(false);
        auto restorePin = [self = QPointer<UserInfoPopup>(this),
                           didRestorePin] {
            if (*didRestorePin)
            {
                return;
            }
            *didRestorePin = true;

            if (self)
            {
                self->togglePinned();
            }
        };
        std::ignore = popup->closing.connect(restorePin);
        QObject::connect(popup, &QObject::destroyed, this,
                         std::move(restorePin));
    }
    popup->showCenteredAt(QCursor::pos());
    popup->activateWindow();
    popup->raise();
}

//
// TimeoutWidget
//
UserInfoPopup::TimeoutWidget::TimeoutWidget()
    : BaseWidget(nullptr)
{
    auto layout = LayoutCreator<TimeoutWidget>(this)
                      .setLayoutType<QHBoxLayout>()
                      .withoutMargin();

    int buttonWidth = 40;
    int buttonHeight = 32;

    layout->setSpacing(16);

    const auto addColumnTitle = [](auto &column, const QString &text) {
        auto title = column.template emplace<QHBoxLayout>().withoutMargin();
        title->addStretch(1);
        auto label = title.template emplace<Label>(text);
        label->setStyleSheet("color: #BBB");
        label->setPadding(QMargins{});
        title->addStretch(1);
    };

    const auto addButton = [&](UsercardModerationAction action,
                               const QString &title, const QPixmap &pixmap,
                               QWidget **buttonOut, QWidget **crossOut,
                               const QString &crossTooltip, bool crossIsBan) {
        auto column = layout.emplace<QVBoxLayout>().withoutMargin();
        addColumnTitle(column, title);

        auto hbox = column.emplace<QHBoxLayout>().withoutMargin();
        hbox->setSpacing(0);
        auto button = hbox.emplace<PixmapButton>(nullptr);
        button->setPixmap(pixmap);
        button->setScaleIndependentSize(buttonHeight, buttonHeight);
        button->setBorderColor(QColor(255, 255, 255, 127));
        if (action != UsercardModerationAction::Unban)
        {
            button->setToolTip(
                "Use the configured reason prompt shortcut to edit the reason "
                "before sending.");
        }
        *buttonOut = button.getElement();

        QObject::connect(
            button.getElement(), &Button::clicked,
            [this, action](Qt::MouseButton mouseButton) {
                if (!shouldHandleModerationButtonClick(mouseButton))
                {
                    return;
                }

                UsercardModerationRequest request;
                request.action = action;
                if (action == UsercardModerationAction::Ban)
                {
                    request.reason = timeoutBanReason();
                }
                request.promptForReason =
                    action != UsercardModerationAction::Unban &&
                    shouldPromptForModerationReason(mouseButton);

                this->buttonClicked.invoke(request);
            });

        auto crossRow = column.emplace<QHBoxLayout>().withoutMargin();
        crossRow->addStretch(1);
        auto cross = crossRow.emplace<LabelButton>("Cross", this, QSize{2, 0});
        cross->setToolTip(crossTooltip);
        cross->setVisible(false);
        *crossOut = cross.getElement();
        QObject::connect(cross.getElement(), &Button::leftClicked, this,
                         [this, crossIsBan] {
                             this->crossActionClicked.invoke(crossIsBan);
                         });
        crossRow->addStretch(1);
    };

    auto addTimeouts = [&](const QString &title) {
        auto column = layout.emplace<QWidget>().assign(&this->timeoutsColumn_);
        auto columnLayout = column.setLayoutType<QVBoxLayout>().withoutMargin();
        addColumnTitle(columnLayout, title);

        auto hbox = columnLayout.emplace<QHBoxLayout>().withoutMargin();
        hbox->setSpacing(0);

        int index = 0;
        for (const auto &item : getSettings()->timeoutButtons.getValue())
        {
            auto a = hbox.emplace<LabelButton>();
            a->setPadding({0, 0});
            a->setText(QString::number(item.second) + item.first);

            a->setScaleIndependentSize(buttonWidth, buttonHeight);
            a->setBorderColor(borderColor);

            const auto duration = calculateTimeoutDuration(item);
            const auto reason = timeoutButtonReason(index);
            this->timeoutButtons.emplace_back(a.getElement(), duration);

            QObject::connect(a.getElement(), &LabelButton::clicked,
                             [this, duration, reason](Qt::MouseButton button) {
                                 if (!shouldHandleModerationButtonClick(button))
                                 {
                                     return;
                                 }

                                 UsercardModerationRequest request;
                                 request.action =
                                     UsercardModerationAction::Timeout;
                                 request.durationSeconds = duration;
                                 request.reason = reason;
                                 request.promptForReason =
                                     shouldPromptForModerationReason(button);

                                 this->buttonClicked.invoke(request);
                             });
            a->setToolTip(
                "Use the configured reason prompt shortcut to edit the reason "
                "before sending.");
            ++index;
        }
    };

    addButton(UsercardModerationAction::Unban, "Unban",
              modernstyle::resource(getResources().buttons.unban, "unban"),
              &this->unbanButton_, &this->crossUnbanButton_,
              "Unban this user in other channels you moderate", false);
    addTimeouts("Timeouts");
    addButton(UsercardModerationAction::Ban, "Ban",
              modernstyle::resource(getResources().buttons.ban, "ban"),
              &this->banButton_, &this->crossBanButton_,
              "Ban this user in other channels you moderate", true);
}

void UserInfoPopup::TimeoutWidget::paintEvent(QPaintEvent *)
{
    //    QPainter painter(this);

    //    painter.setPen(QColor(255, 255, 255, 63));

    //    painter.drawLine(0, this->height() / 2, this->width(), this->height()
    //    / 2);
}

void UserInfoPopup::TimeoutWidget::setMinTimeout(int minSecs)
{
    this->minTimeoutSecs_ = minSecs;
    this->applyModerationVisibility();
}

void UserInfoPopup::TimeoutWidget::setModerationVisible(bool visible)
{
    this->moderationVisible_ = visible;
    this->applyModerationVisibility();
}

void UserInfoPopup::TimeoutWidget::setCrossVisible(bool visible)
{
    if (this->crossUnbanButton_ != nullptr)
    {
        this->crossUnbanButton_->setVisible(visible);
    }
    if (this->crossBanButton_ != nullptr)
    {
        this->crossBanButton_->setVisible(visible);
    }
}

void UserInfoPopup::TimeoutWidget::applyModerationVisibility()
{
    if (this->unbanButton_ != nullptr)
    {
        this->unbanButton_->setVisible(this->moderationVisible_);
    }
    if (this->banButton_ != nullptr)
    {
        this->banButton_->setVisible(this->moderationVisible_);
    }
    if (this->timeoutsColumn_ != nullptr)
    {
        this->timeoutsColumn_->setVisible(this->moderationVisible_);
    }
    for (auto &[widget, dur] : this->timeoutButtons)
    {
        widget->setVisible(this->moderationVisible_ &&
                           dur >= this->minTimeoutSecs_);
    }
}

void UserInfoPopup::updateAvatarUrl()
{
    if (this->isTwitchAvatarShown_)
    {
        this->avatarUrl_ = this->helixAvatarUrl_;
    }
    else
    {
        this->avatarUrl_ = this->seventvAvatarUrl_;
    }
}

void UserInfoPopup::refreshSeventvPaint()
{
    // With paints turned off, the usercard doesn't show one either
    if (!getSettings()->showUsercardSevenTVPaint || !usernamePaintsEnabled())
    {
        this->seventvPaint_ = nullptr;
        if (this->ui_.seventvPaintRow)
        {
            this->ui_.seventvPaintRow->hide();
        }
        return;
    }

    auto paint = this->isTikTok_
                     ? nullptr
                     : usernamePaint(this->userName_.toLower(), this->isKick_);
    const auto source = getSettings()->usernamePaintSource.getEnum();
    if (!paint && !this->isTikTok_ &&
        (source == UsernamePaintSource::SevenTV ||
         source == UsernamePaintSource::Automatic))
    {
        // A hidden 7TV paint, so it can be unhidden from here
        paint = getApp()->getSeventvPaints()->getPaint(
            this->userName_.toLower(), this->isKick_, true);
    }
    this->seventvPaint_ = paint;

    if (!paint)
    {
        this->ui_.seventvPaintRow->hide();
        return;
    }

    if (auto *prefixLabel = dynamic_cast<Label *>(
            this->ui_.seventvPaintRow->findChild<QWidget *>(
                PAINT_PREFIX_OBJECT_NAME)))
    {
        prefixLabel->setText(TEXT_PAINT.arg(paint->sourceName()));
    }

    // Only 7TV paints can be hidden
    const bool seventv =
        getApp()->getSeventvPaints()->getPaintById(paint->id) == paint;
    this->ui_.seventvPaintHideButton->setVisible(seventv);
    const bool hidden = getApp()->getSeventvPaints()->isPaintHidden(paint->id);
    this->ui_.seventvPaintHideButton->setText(hidden ? "Unhide" : "Hide");
    this->ui_.seventvPaintHideButton->setToolTip(
        hidden ? "Render this paint in chat again"
               : "Stop rendering this paint in chat");

    this->ui_.seventvPaintRow->show();
    this->updateSeventvPaintPixmap();
}

void UserInfoPopup::updateSeventvPaintPixmap()
{
    const auto paint = this->seventvPaint_;
    if (!paint || !this->ui_.seventvPaintPixmapLabel)
    {
        return;
    }

    const auto font =
        getApp()->getFonts()->getFont(FontStyle::UiMedium, this->scale());
    const auto dpr = this->devicePixelRatioF();
    const QString paintName = paint->name.isEmpty() ? paint->id : paint->name;

    const QFontMetricsF metrics(font);
    // Rounded up, with some room: a pixel too few and the name wraps, which
    // hides everything after the first word, or loses its descenders.
    const int lineHeight =
        std::max(1, static_cast<int>(std::ceil(metrics.height())));
    const int paintWidth = std::max(
        1,
        static_cast<int>(std::ceil(metrics.horizontalAdvance(paintName))) + 2);
    // The text is centered in this box and clipped to it; its line can be a
    // bit higher than the font's height, so the box gets some slack.
    const QSizeF size(paintWidth,
                      lineHeight + (2 * std::round(3.0 * this->scale())));

    QColor userColor = Qt::white;
    if (this->ui_.userColorRow)
    {
        const auto colorText =
            this->ui_.userColorRow->property("swatch-color").toString();
        if (!colorText.isEmpty())
        {
            userColor = QColor(colorText);
        }
    }

    // Room around the name for the paint's shadow or glow.
    const qreal padding = std::round(4 * this->scale());
    auto pixmap =
        paint->getPixmap(paintName, font, userColor, size, this->scale(),
                         static_cast<float>(dpr), true, padding);

    const bool hidden = getApp()->getSeventvPaints()->isPaintHidden(paint->id);
    if (hidden)
    {
        // Dim hidden paints so their state is visible at a glance.
        QPixmap dimmed(pixmap.size());
        dimmed.setDevicePixelRatio(pixmap.devicePixelRatio());
        dimmed.fill(Qt::transparent);
        QPainter painter(&dimmed);
        painter.setOpacity(0.4);
        painter.drawPixmap(0, 0, pixmap);
        painter.end();
        pixmap = std::move(dimmed);
    }

    // The room on the left would move the name away from "7TV Paint:". And
    // only a band around the text is shown: some paints have shadows reaching
    // far below, which would push the rows apart and the name off the middle.
    const qreal textCenter = padding + (size.height() / 2);
    // Just the line, so the row is as high as the ones around it.
    const qreal halfBand = std::ceil(lineHeight / 2.0) + 1;
    const QRectF band(padding, std::max(0.0, textCenter - halfBand),
                      pixmap.deviceIndependentSize().width() - padding,
                      2 * halfBand);
    pixmap = pixmap.copy(QRectF(band.topLeft() * dpr, band.size() * dpr)
                             .toRect()
                             .intersected(pixmap.rect()));
    pixmap.setDevicePixelRatio(dpr);

    this->ui_.seventvPaintPixmapLabel->setAlignment(Qt::AlignLeft |
                                                    Qt::AlignVCenter);
    this->ui_.seventvPaintPixmapLabel->setFixedSize(
        pixmap.deviceIndependentSize().toSize());
    this->ui_.seventvPaintPixmapLabel->setPixmap(pixmap);
    this->ui_.seventvPaintPixmapLabel->setToolTip(
        hidden ? paintName + " (hidden)" : paintName);
}

UserInfoPopup::~UserInfoPopup()
{
    unregisterActiveUsercard(this);
}

void UserInfoPopup::notifyFollowMutation(const QString &targetId,
                                         const QString &requestUserId,
                                         const QString &requestLogin,
                                         bool unfollow)
{
    auto current = getApp()->getAccounts()->twitch.getCurrent();
    bool accountMatches = false;
    if (current && !current->isAnon())
    {
        const auto currentUserId = current->getUserId().trimmed();
        const auto normalizedUserId = requestUserId.trimmed();
        if (!currentUserId.isEmpty() && !normalizedUserId.isEmpty())
        {
            accountMatches = normalizedUserId == currentUserId;
        }
        else
        {
            const auto currentLogin =
                current->getUserName().trimmed().toLower();
            const auto normalizedLogin = requestLogin.trimmed().toLower();
            accountMatches = !currentLogin.isEmpty() &&
                             !normalizedLogin.isEmpty() &&
                             normalizedLogin == currentLogin;
        }
    }

    if (!accountMatches)
    {
        return;
    }

    QMutexLocker locker(&activeUsercardsMutex());
    for (const auto &popup : activeUsercards())
    {
        if (!popup || popup->userId_ != targetId)
        {
            continue;
        }

        std::optional<QDateTime> followedAt;
        if (!unfollow)
        {
            followedAt = QDateTime::currentDateTimeUtc();
        }
        popup->setFollowingStatus(!unfollow, followedAt);
    }
}

bool UserInfoPopup::isFollowing() const
{
    return this->following_;
}

bool UserInfoPopup::isFollowingStatusKnown() const
{
    return this->followingStatusKnown_;
}

void UserInfoPopup::setFollowingStatus(bool following,
                                       std::optional<QDateTime> followedAt)
{
    const bool changed = this->followingStatusKnown_ != true ||
                         this->following_ != following ||
                         this->followedAt_ != followedAt;

    this->following_ = following;
    this->followingStatusKnown_ = true;
    this->followedAt_ = std::move(followedAt);
    auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account && !account->isAnon())
    {
        this->followingStatusUserId_ = account->getUserId();
    }

    if (changed)
    {
        this->followingStatusChanged_.invoke();
    }
}

void UserInfoPopup::resetFollowingStatus()
{
    const bool changed = this->followingStatusKnown_ || this->following_;
    this->following_ = false;
    this->followingStatusKnown_ = false;
    this->followedAt_.reset();
    this->followingStatusUserId_.clear();
    this->followingStatusFetchInFlight_.store(false);

    if (changed)
    {
        this->followingStatusChanged_.invoke();
    }
}

void UserInfoPopup::refreshFollowingStatus(bool force)
{
    if (getApp()->isTest())
    {
        return;
    }

    const auto targetUserId = this->userId_;
    auto account = getApp()->getAccounts()->twitch.getCurrent();
    const auto userId =
        account && !account->isAnon() ? account->getUserId() : QString();

    auto clearUnknown = [this] {
        const bool changed = this->followingStatusKnown_ || this->following_;
        this->following_ = false;
        this->followingStatusKnown_ = false;
        this->followedAt_.reset();
        this->followingStatusUserId_.clear();
        if (changed)
        {
            this->followingStatusChanged_.invoke();
        }
    };

    if (targetUserId.isEmpty() || userId.isEmpty())
    {
        clearUnknown();
        return;
    }

    if (userId == targetUserId)
    {
        this->followingStatusUserId_ = userId;
        this->setFollowingStatus(false);
        return;
    }

    if (!force && this->followingStatusKnown_ &&
        this->followingStatusUserId_ == userId)
    {
        return;
    }

    const auto now = QDateTime::currentDateTimeUtc();
    if (!force && this->lastFollowingStatusRefreshAt_.isValid() &&
        this->lastFollowingStatusRefreshAt_.msecsTo(now) <
            FOLLOWING_STATUS_RETRY_INTERVAL_MS)
    {
        return;
    }

    if (this->followingStatusFetchInFlight_.exchange(true))
    {
        return;
    }

    this->lastFollowingStatusRefreshAt_ = now;
    const auto requestUserId = userId;
    const auto requestTargetUserId = targetUserId;
    QPointer<UserInfoPopup> self(this);

    getHelix()->getFollowedChannel(
        requestUserId, requestTargetUserId, this,
        [self, requestUserId, requestTargetUserId](const auto &chan) {
            if (!self)
            {
                return;
            }

            self->followingStatusFetchInFlight_.store(false);

            auto current = getApp()->getAccounts()->twitch.getCurrent();
            const auto currentUserId = current && !current->isAnon()
                                           ? current->getUserId()
                                           : QString();
            if (currentUserId != requestUserId ||
                self->userId_ != requestTargetUserId)
            {
                self->refreshFollowingStatus(true);
                return;
            }

            self->followingStatusUserId_ = requestUserId;
            self->setFollowingStatus(
                chan.has_value(),
                chan ? std::optional<QDateTime>(chan->followedAt)
                     : std::nullopt);
        },
        [self](const QString &error) {
            if (!self)
            {
                return;
            }

            self->followingStatusFetchInFlight_.store(false);
            qCDebug(chatterinoTwitch)
                << "Failed to refresh usercard following status for"
                << self->userName_ << ':' << error;
        });
}

void UserInfoPopup::updateLiveIndicatorDisplay()
{
    if (this->ui_.liveIndicator == nullptr)
    {
        return;
    }

    this->ui_.liveIndicator->setTextMode(
        getSettings()->showUsercardLiveViewerCount);

    if (this->isUserLive_)
    {
        this->ui_.liveIndicator->setViewers(this->liveViewerCount_);
        this->ui_.liveIndicator->show();
    }
    else
    {
        this->ui_.liveIndicator->hide();
    }
}

void UserInfoPopup::updateUsercardFollowButton()
{
    if (this->ui_.followButton == nullptr)
    {
        return;
    }

    if (!getSettings()->showFollowButtonInUsercard || this->isKick_ ||
        this->userId_.isEmpty() ||
        !canUseFollowButtonForUser(this->userId_, this->userName_))
    {
        this->ui_.followButton->hide();
        return;
    }

    const auto following =
        this->isFollowingStatusKnown() && this->isFollowing();
    const auto displayName =
        this->ui_.localizedNameLabel->isVisible() &&
                !this->ui_.localizedNameLabel->getText().isEmpty()
            ? this->ui_.localizedNameLabel->getText()
            : (this->ui_.nameLabel->getText().isEmpty()
                   ? this->userName_
                   : this->ui_.nameLabel->getText());

    this->ui_.followButton->setSource(followButtonSource(following));
    this->ui_.followButton->setToolTip(
        formatFollowButtonToolTip(displayName, following, this->followedAt_));
    const int buttonSize = std::max(1, int(28 * this->scale()));
    this->ui_.followButton->setFixedSize(buttonSize, buttonSize);
    this->ui_.followButton->show();
}

void UserInfoPopup::toggleUsercardFollow()
{
    if (this->isKick_ || this->userId_.isEmpty() || this->userName_.isEmpty())
    {
        return;
    }

    const auto command = this->isFollowingStatusKnown() && this->isFollowing()
                             ? QStringLiteral("/unfollow")
                             : QStringLiteral("/follow");

    if (command == QStringLiteral("/unfollow") &&
        getSettings()->confirmUnfollowFromUsercard)
    {
        const auto displayName =
            this->ui_.localizedNameLabel->isVisible() &&
                    !this->ui_.localizedNameLabel->getText().isEmpty()
                ? this->ui_.localizedNameLabel->getText()
                : (this->ui_.nameLabel->getText().isEmpty()
                       ? this->userName_
                       : this->ui_.nameLabel->getText());

        const bool wasPinned = this->ensurePinned();

        QMessageBox box(this);
        box.setWindowTitle("Unfollow channel?");
        box.setIcon(QMessageBox::Question);
        box.setText(
            QString("Are you sure you want to unfollow %1?").arg(displayName));

        auto *confirmButton =
            box.addButton("Confirm", QMessageBox::DestructiveRole);
        auto *cancelButton = box.addButton("Cancel", QMessageBox::RejectRole);
        box.setDefaultButton(cancelButton);
        box.setEscapeButton(cancelButton);
        box.exec();

        if (wasPinned)
        {
            this->togglePinned();
        }

        if (box.clickedButton() != confirmButton)
        {
            return;
        }
    }

    CommandContext ctx{
        .words = {command, this->userName_},
        .rawText = command % u' ' % this->userName_,
        .channel = this->channel_,
        .twitchChannel =
            dynamic_cast<TwitchChannel *>(this->underlyingChannel_.get()),
        .kickChannel = nullptr,
        .executor = getApp()->getAccounts()->twitch.getCurrent(),
    };
    const auto text = command == QStringLiteral("/unfollow")
                          ? commands::unfollow(ctx)
                          : commands::follow(ctx);
    if (!text.isEmpty())
    {
        this->channel_->sendMessage(text);
    }
}

void UserInfoPopup::loadCurrentAvatar()
{
    auto uid = this->userId_;
    if (uid.startsWith(u"kick:"))
    {
        uid = uid.mid(5);
    }

    if (getApp()->getStreamerMode()->isEnabled() &&
        getSettings()->streamerModeHideUsercardAvatars)
    {
        this->ui_.avatarButton->setPixmap(getResources().streamerMode);
        if (getSettings()->showSevenTVUsercardButton)
        {
            this->loadSevenTVAvatar(uid, this->isKick_, false);
        }
    }
    else
    {
        this->loadAvatar(uid, this->helixAvatarUrl_, this->isKick_);
    }
}

}  // namespace chatterino
