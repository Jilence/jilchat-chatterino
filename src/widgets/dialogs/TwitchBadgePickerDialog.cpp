// SPDX-FileCopyrightText: 2025 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/TwitchBadgePickerDialog.hpp"

#include "Application.hpp"
#include "common/Credentials.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/ImageSet.hpp"
#include "messages/layouts/MessageLayout.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/MessageBuilder.hpp"
#include "providers/badgehq/BadgeHQBadges.hpp"
#include "providers/bluzyrino/BluzyrinoBadges.hpp"
#include "providers/bttv/BttvUsernameEffects.hpp"
#include "providers/chatlee/ChatleeBadges.hpp"
#include "providers/dankchat/DankChatBadges.hpp"
#include "providers/jilchat/JilChatBadges.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "providers/jiltv/JiltvAuth.hpp"
#include "providers/moltorino/MoltorinoAuth.hpp"
#include "providers/moltorino/MoltorinoSupporterBadges.hpp"
#include "providers/sevenoverlay/SevenOverlayBadges.hpp"
#include "providers/seventv/paints/Paint.hpp"
#include "providers/seventv/SeventvPaints.hpp"
#include "providers/solrino/SolrinoBadges.hpp"
#include "providers/twitch/api/Helix.hpp"
#include "providers/twitch/api/TwitchGql.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchBadge.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchUsers.hpp"
#include "providers/wydios/WydiosBadges.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Clipboard.hpp"
#include "util/Helpers.hpp"
#include "util/OwnBadgeLayout.hpp"
#include "util/Twitch.hpp"
#include "widgets/buttons/Button.hpp"
#include "widgets/buttons/SvgButton.hpp"
#include "widgets/dialogs/ColorPickerDialog.hpp"
#include "widgets/dialogs/JiltvSignInDialog.hpp"
#include "widgets/helper/AvatarFrame.hpp"
#include "widgets/helper/color/ColorButton.hpp"
#include "widgets/helper/Line.hpp"
#include "widgets/helper/MessageView.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/TooltipWidget.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QCheckBox>
#include <QColor>
#include <QCursor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLinearGradient>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QShowEvent>
#include <QStyledItemDelegate>
#include <QtGlobal>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <unordered_map>

namespace chatterino {

namespace {

constexpr QSize DEFAULT_DIALOG_SIZE(332, 440);
constexpr int HEADER_SEPARATOR_HEIGHT = 8;
constexpr int BADGE_GRID_SPACING = 4;
constexpr int BADGE_TILE_PADDING = 4;
constexpr QSize BADGE_ICON_SIZE(36, 36);
/// JilTV frames are larger than badges, so their details show
constexpr int FRAME_TILE_SIZE = 56;
constexpr float BADGE_IMAGE_SCALE =
    float(BADGE_ICON_SIZE.width()) / float(BADGE_ICON_SIZE.width() / 2);
QColor badgeSelectedColor()
{
    return modernstyle::enabled()
               ? modernstyle::colors(*getApp()->getThemes()).text
               : QColor("#9146ff");
}

int badgeTileRadius()
{
    return modernstyle::enabled() ? 8 : 3;
}
constexpr auto MOLTORINO_BADGES_URL = "https://api.moltorino.com/v2/badges";
constexpr auto JILCHAT_ALL_BADGES_URL = "https://api.jil.chat/v1/badges";
constexpr auto JILCHAT_USER_BADGES_URL =
    "https://api.jil.chat/v1/badges/user/%1";
constexpr auto JILCHAT_ACTIVE_BADGE_URL =
    "https://api.jil.chat/v1/badges/me/active";
/// The slug of a milestone badge is this and the months it is for.
constexpr QStringView JILCHAT_MILESTONE_PREFIX = u"milestone_";
constexpr auto BTTV_API_URL = "https://api.betterttv.net/3/";
constexpr auto BTTV_BADGE_PATH = "account/subscription/badge";
constexpr auto BTTV_CREDENTIAL_PROVIDER = "bttv";
/// Run in the browser console on betterttv.com: copies the user's own
/// BetterTTV token.
constexpr auto BTTV_TOKEN_COMMAND =
    "(()=>{copy(JSON.parse(localStorage.getItem('USER_TOKEN')));"
    "return 'BetterTTV token copied.'})()";
constexpr auto BTTV_EFFECT_PATH = "account/subscription/username_effect";
/// The account of the dank.chat site, as its own page uses it
constexpr auto DANKCHAT_ACCOUNT_URL = "https://dank.chat/api/me";
constexpr auto DANKCHAT_BADGE_URL = "https://dank.chat/api/me/badge";
constexpr auto DANKCHAT_SITE_URL = "https://dank.chat/account";
constexpr auto DANKCHAT_CREDENTIAL_PROVIDER = "dankchat";
constexpr auto SEVENTV_GQL_URL = "https://api.7tv.app/v4/gql";
/// Has the paint definitions in the format SeventvPaints reads.
constexpr auto SEVENTV_V3_GQL_URL = "https://7tv.io/v3/gql";
constexpr auto SEVENTV_PAINTS_QUERY =
    "query($list: [ObjectID!]) { cosmetics(list: $list) { paints { id name "
    "function color angle shape image_url repeat stops { at color } "
    "shadows { x_offset y_offset radius color } } } }";
constexpr int PAINT_TILE_HEIGHT = 50;
constexpr auto JILTV_INVENTORY_QUERY =
    "{ viewer { user { paint { id } badge { id } decoration { id } "
    "font { id } "
    "ownedPaints { paint { id name } } "
    "ownedBadges { badge { id name imageUrl } } "
    "ownedDecorations { decoration { id name imageUrl } } "
    "ownedFonts { font { id name } } } } }";
constexpr auto JILTV_EQUIP_PAINT_MUTATION =
    "mutation($id: ID) { equipPaint(paintId: $id) { paint { id } } }";
constexpr auto JILTV_EQUIP_BADGE_MUTATION =
    "mutation($id: ID) { equipBadge(badgeId: $id) { badge { id } } }";
constexpr auto JILTV_EQUIP_FRAME_MUTATION =
    "mutation($id: ID) { equipDecoration(decorationId: $id) "
    "{ decoration { id } } }";
constexpr auto JILTV_EQUIP_FONT_MUTATION =
    "mutation($id: ID) { equipFont(fontId: $id) { font { id } } }";
constexpr auto SEVENTV_CREDENTIAL_PROVIDER = "7tv";
/// Run in the browser console on 7tv.app: copies the user's own 7TV token.
constexpr auto SEVENTV_TOKEN_COMMAND =
    "(()=>{copy(localStorage.getItem('7tv-token'));"
    "return '7TV token copied.'})()";
constexpr auto SEVENTV_INVENTORY_QUERY = R"(query LeafyrinoVanityInventory {
  users {
    me {
      id
      connections { platform platformId platformDisplayName }
      style { activeBadgeId activePaintId }
      inventory(includeInaccessible: false) {
        badges { accessible to { badge { id name images { url width height scale } } } }
        paints { accessible to { paint { id name } } }
      }
    }
  }
})";
constexpr auto SEVENTV_SET_BADGE_MUTATION =
    R"(mutation SetActiveBadge($id: Id!, $badgeId: Id) {
  users { user(id: $id) { activeBadge(badgeId: $badgeId) { id } } }
})";
constexpr auto SEVENTV_SET_PAINT_MUTATION =
    R"(mutation SetActivePaint($id: Id!, $paintId: Id) {
  users { user(id: $id) { activePaint(paintId: $paintId) { id } } }
})";
constexpr auto MOLTORINO_PROFILE_URL = "https://api.moltorino.com/v2/badges/me";
constexpr auto SOLRINO_BADGES_URL =
    "https://solrino-badges.solrino-badge-server.workers.dev/v2/badges";
constexpr auto SOLRINO_PROFILE_URL =
    "https://solrino-badges.solrino-badge-server.workers.dev/v2/badges/me";

int scaledSeparatorHeight(float scale)
{
    if (modernstyle::enabled())
    {
        return 0;
    }
    return std::max(1, int(HEADER_SEPARATOR_HEIGHT * scale));
}

int scaledMetric(float scale, int base, int minimum)
{
    return std::max(minimum, int(std::round(base * scale)));
}

int contentHorizontalMargin(float scale)
{
    return scaledMetric(scale, 12, 6);
}

int badgeTileSize()
{
    return BADGE_ICON_SIZE.width() + BADGE_TILE_PADDING * 2;
}

int badgeGridColumnsForWidth(int availableWidth, int tileSize = 0)
{
    if (availableWidth <= 0)
    {
        const int fallbackWidth =
            DEFAULT_DIALOG_SIZE.width() - contentHorizontalMargin(1.0F) * 2;
        availableWidth = fallbackWidth;
    }

    const int stride =
        (tileSize > 0 ? tileSize : badgeTileSize()) + BADGE_GRID_SPACING;
    return std::max(1, (availableWidth + BADGE_GRID_SPACING) / stride);
}

bool badgeMatchesSearch(const GqlBadge &badge, const QString &needle)
{
    if (needle.isEmpty())
    {
        return true;
    }

    return badge.title.contains(needle, Qt::CaseInsensitive) ||
           badge.setID.contains(needle, Qt::CaseInsensitive);
}

QLabel *makeEmptyListLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName("TwitchBadgePickerEmpty");
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return label;
}

ImageSet badgeImages(const GqlBadge &badge)
{
    const auto base = BADGE_ICON_SIZE / 2;

    ImagePtr image1;
    ImagePtr image2;
    ImagePtr image3;

    if (!badge.image1x.isEmpty())
    {
        image1 = Image::fromUrl(Url{badge.image1x}, 2, base);
    }
    if (!badge.image2x.isEmpty())
    {
        image2 = Image::fromUrl(Url{badge.image2x}, 1, BADGE_ICON_SIZE);
    }
    if (!badge.image4x.isEmpty())
    {
        image3 = Image::fromUrl(Url{badge.image4x}, 0.5, BADGE_ICON_SIZE * 2);
    }

    // Fall back to the best available resolution when a slot is missing.
    if (!image2 && image1)
    {
        image2 = image1;
    }
    if (!image3 && image2)
    {
        image3 = image2;
    }
    if (!image1 && image2)
    {
        image1 = image2;
    }
    if (!image2 && image3)
    {
        image2 = image3;
    }
    if (!image1 && image3)
    {
        image1 = image3;
    }

    const auto empty = getEmptyImagePtr();
    return ImageSet{
        image1 ? image1 : empty,
        image2 ? image2 : empty,
        image3 ? image3 : empty,
    };
}

/// `round` draws a circle instead of a rounded square, e.g. for frames
void paintBadgeTileBackground(QPainter &painter, const QRect &rect,
                              bool underMouse, bool isDown, bool round = false)
{
    const auto *theme = getApp()->getThemes();
    auto bg = theme->splits.header.background;
    auto border = theme->splits.header.border;

    if (underMouse)
    {
        bg = theme->isLightTheme() ? bg.darker(105) : bg.lighter(115);
        border = theme->splits.header.focusedBorder;
    }
    if (isDown)
    {
        bg = theme->isLightTheme() ? bg.darker(112) : bg.lighter(125);
    }

    if (modernstyle::enabled())
    {
        const auto colors = modernstyle::colors(*theme);
        bg = isDown       ? colors.thumb
             : underMouse ? colors.surfaceHover
                          : colors.surface;
        border = bg;
    }

    painter.setPen(QPen(border, 1));
    painter.setBrush(bg);
    if (round)
    {
        painter.drawEllipse(rect);
    }
    else
    {
        painter.drawRoundedRect(rect, badgeTileRadius(), badgeTileRadius());
    }
}

void paintBadgeTileFocusRing(QPainter &painter, const QRect &rect,
                             bool round = false)
{
    auto focus = getApp()->getThemes()->window.text;
    focus.setAlpha(200);
    painter.setPen(QPen(focus, 1));
    painter.setBrush(Qt::NoBrush);
    if (round)
    {
        painter.drawEllipse(rect.adjusted(1, 1, -1, -1));
    }
    else
    {
        painter.drawRoundedRect(rect.adjusted(1, 1, -1, -1), badgeTileRadius(),
                                badgeTileRadius());
    }
}

class BadgePickerToggleSwitch final : public QPushButton
{
public:
    BadgePickerToggleSwitch(QWidget *parent)
        : QPushButton(parent)
    {
        this->setObjectName("TwitchBadgePickerToggleSwitch");
        this->setCheckable(true);
        this->setFlat(true);
        this->setCursor(Qt::PointingHandCursor);
        this->setFocusPolicy(Qt::StrongFocus);
        this->setAttribute(Qt::WA_Hover, true);
        this->updateMetrics(1.0F);
    }

    void updateMetrics(float scale)
    {
        this->setFixedSize(scaledMetric(scale, 38, 28),
                           scaledMetric(scale, 20, 14));
        this->update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const auto *theme = getApp()->getThemes();
        const auto track = this->rect().adjusted(0, 0, -1, -1);
        const int knobMargin = 2;
        const int knobDiameter = track.height() - knobMargin * 2;

        auto trackBg = theme->splits.input.background;
        auto trackBorder = theme->splits.header.border;

        if (this->isChecked())
        {
            trackBg = badgeSelectedColor();
            trackBorder = trackBg;
        }
        else if (this->underMouse() && this->isEnabled())
        {
            trackBg = theme->isLightTheme() ? trackBg.darker(104)
                                            : trackBg.lighter(108);
            trackBorder = theme->splits.header.focusedBorder;
        }

        if (!this->isEnabled())
        {
            trackBg.setAlpha(120);
            trackBorder.setAlpha(120);
        }

        const qreal radius = track.height() / 2.0;
        painter.setPen(QPen(trackBorder, 1));
        painter.setBrush(trackBg);
        painter.drawRoundedRect(track, radius, radius);

        const int knobX = this->isChecked()
                              ? track.right() - knobMargin - knobDiameter + 1
                              : track.left() + knobMargin;
        const QRectF knobRect(knobX, track.top() + knobMargin, knobDiameter,
                              knobDiameter);

        auto knobColor = QColor("#ffffff");
        if (modernstyle::enabled() && this->isChecked())
        {
            knobColor = modernstyle::colors(*theme).base;
        }
        if (!this->isEnabled())
        {
            knobColor.setAlpha(180);
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(knobColor);
        painter.drawEllipse(knobRect);

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, track);
        }
    }
};

QWidget *makeSettingRow(const QString &labelText,
                        BadgePickerToggleSwitch *toggle, QWidget *parent,
                        float scale)
{
    auto *row = new QWidget(parent);
    row->setObjectName("TwitchBadgePickerSettingRow");

    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(
        scaledMetric(scale, 8, 4), scaledMetric(scale, 6, 3),
        scaledMetric(scale, 8, 4), scaledMetric(scale, 6, 3));
    rowLayout->setSpacing(scaledMetric(scale, 8, 4));

    auto *label = new QLabel(labelText, row);
    label->setObjectName("TwitchBadgePickerSettingLabel");
    label->setWordWrap(true);
    label->setFont(getApp()->getFonts()->getFont(FontStyle::UiMedium, scale));

    rowLayout->addWidget(label, 1);
    rowLayout->addWidget(toggle, 0, Qt::AlignRight | Qt::AlignVCenter);

    return row;
}

/// The months a JilChat milestone badge is for; -1 for the other badges.
int jilChatMilestoneMonths(QStringView slug)
{
    if (!slug.startsWith(JILCHAT_MILESTONE_PREFIX))
    {
        return -1;
    }
    return slug.mid(JILCHAT_MILESTONE_PREFIX.size()).toInt();
}

/// The tooltip of the tile under the mouse. The pickers share it; it goes
/// away with the picker it was made for and is made again when needed.
QPointer<TooltipWidget> &tileTooltip()
{
    static QPointer<TooltipWidget> tooltip;
    return tooltip;
}

void showTileTooltip(QWidget *tile)
{
    const auto text = tile->toolTip();
    auto *window = dynamic_cast<BaseWidget *>(tile->window());
    if (text.isEmpty() || window == nullptr)
    {
        return;
    }
    auto &tooltip = tileTooltip();
    if (tooltip.isNull())
    {
        tooltip = new TooltipWidget(window);
    }
    tooltip->setOne(TooltipEntry{
        .image = nullptr,
        .text = text,
    });

    // Centered below the tile, wherever the mouse entered it; above the tile
    // if the screen ends below.
    const auto place = [&] {
        constexpr int gap = 4;
        const auto below =
            tile->mapToGlobal(QPoint(tile->width() / 2, tile->height()));
        int y = below.y() + gap;
        if (const auto *screen = QGuiApplication::screenAt(below);
            screen != nullptr &&
            y + tooltip->height() > screen->availableGeometry().bottom())
        {
            y = tile->mapToGlobal(QPoint(0, 0)).y() - gap - tooltip->height();
        }
        tooltip->moveTo({below.x() - (tooltip->width() / 2), y},
                        widgets::BoundsChecking::DesiredPosition);
    };
    place();
    tooltip->show();
    // Showing it can still change its size.
    place();
}

/// Shows a tile's tooltip as soon as the mouse is on it and hides it when
/// the mouse leaves, like the badges in the chat do. Qt's own tooltips come
/// and go with a delay. Returns whether the event is dealt with.
bool handleTileTooltip(QWidget *tile, QEvent *event)
{
    switch (event->type())
    {
        case QEvent::Enter:
            showTileTooltip(tile);
            return false;
        case QEvent::Leave:
        case QEvent::Hide:
            if (auto &tooltip = tileTooltip(); !tooltip.isNull())
            {
                tooltip->hide();
            }
            return false;
        case QEvent::ToolTip:
            // Qt would show its own tooltip now. Ours is there already,
            // unless the tile never heard of the mouse entering it.
            if (tileTooltip().isNull() || !tileTooltip()->isVisible())
            {
                showTileTooltip(tile);
            }
            return true;
        default:
            return false;
    }
}

class NoBadgeTileButton final : public QPushButton
{
public:
    /// `round` for a round tile, next to the round frames
    NoBadgeTileButton(QWidget *parent, bool round = false)
        : QPushButton(parent)
        , round_(round)
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setFocusPolicy(Qt::StrongFocus);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        if (round)
        {
            this->setFixedSize(FRAME_TILE_SIZE, FRAME_TILE_SIZE);
        }
        else
        {
            this->setFixedSize(
                BADGE_ICON_SIZE.width() + BADGE_TILE_PADDING * 2,
                BADGE_ICON_SIZE.height() + BADGE_TILE_PADDING * 2);
        }
        this->setToolTip("No Badge");
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

protected:
    bool event(QEvent *event) override
    {
        return handleTileTooltip(this, event) || QPushButton::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const auto rect = this->rect().adjusted(0, 0, -1, -1);

        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            if (this->round_)
            {
                painter.drawEllipse(selectionRect);
            }
            else
            {
                painter.drawRoundedRect(selectionRect, badgeTileRadius(),
                                        badgeTileRadius());
            }
            const auto innerRect = selectionRect.adjusted(2, 2, -2, -2);
            paintBadgeTileBackground(painter, innerRect, this->underMouse(),
                                     this->isDown(), this->round_);
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown(), this->round_);
        }

        const int pad = BADGE_TILE_PADDING;
        const QRect iconRect(pad, pad, rect.width() - pad * 2,
                             rect.height() - pad * 2);
        // The middle of the background and the selection ring, which leave
        // out the last pixel; QRect::center() would round down
        const auto center = QRectF(rect).center();
        const int radius =
            std::min(iconRect.width(), iconRect.height()) / 2 - 3;

        auto iconColor = getApp()->getThemes()->window.text;
        iconColor.setAlpha(220);
        painter.setPen(QPen(iconColor, 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(center, radius, radius);

        const qreal diagonal = radius * 0.70710678118;
        painter.drawLine(QPointF(center.x() - diagonal, center.y() - diagonal),
                         QPointF(center.x() + diagonal, center.y() + diagonal));

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect, this->round_);
        }
    }

private:
    bool round_ = false;
    bool selected_ = false;
};

class BadgeTileButton final : public QPushButton
{
public:
    BadgeTileButton(const GqlBadge &badge, QWidget *parent)
        : QPushButton(parent)
        , badge_(badge)
        , images_(badgeImages(badge))
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setFocusPolicy(Qt::StrongFocus);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        this->setFixedSize(BADGE_ICON_SIZE.width() + BADGE_TILE_PADDING * 2,
                           BADGE_ICON_SIZE.height() + BADGE_TILE_PADDING * 2);
        this->setToolTip(badge.title);

        this->connections_.managedConnect(
            getApp()->getWindows()->layoutRequested, [this](Channel *) {
                this->refreshImageIfNeeded();
            });
        // Animated badges only move when the tile is painted again.
        this->connections_.managedConnect(
            getApp()->getEmotes()->getGIFTimer()->signal, [this] {
                const auto &image =
                    this->images_.getImageOrLoaded(BADGE_IMAGE_SCALE);
                if (image->animated() && this->isVisible())
                {
                    this->update();
                }
            });
    }

    const GqlBadge &badge() const
    {
        return this->badge_;
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

protected:
    bool event(QEvent *event) override
    {
        return handleTileTooltip(this, event) || QPushButton::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const auto rect = this->rect().adjusted(0, 0, -1, -1);

        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(selectionRect, badgeTileRadius(),
                                    badgeTileRadius());
            const auto innerRect = selectionRect.adjusted(2, 2, -2, -2);
            paintBadgeTileBackground(painter, innerRect, this->underMouse(),
                                     this->isDown());
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown());
        }

        const int pad = BADGE_TILE_PADDING;
        const QRect imgRect(pad, pad, rect.width() - pad * 2,
                            rect.height() - pad * 2);

        const auto &image = this->images_.getImageOrLoaded(BADGE_IMAGE_SCALE);
        if (auto pixmap = image->pixmapOrLoad())
        {
            this->attemptRefresh_ = false;
            painter.drawPixmap(imgRect, *pixmap, pixmap->rect());
        }
        else
        {
            this->attemptRefresh_ = true;
            auto muted = getApp()->getThemes()->window.text;
            muted.setAlpha(50);
            painter.setBrush(muted);
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(imgRect, 2, 2);
        }

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect);
        }
    }

private:
    void refreshImageIfNeeded()
    {
        if (!this->attemptRefresh_)
        {
            return;
        }

        const auto &image = this->images_.getImageOrLoaded(BADGE_IMAGE_SCALE);
        if (image->pixmapOrLoad())
        {
            this->attemptRefresh_ = false;
            this->update();
        }
    }

    GqlBadge badge_;
    ImageSet images_;
    bool selected_ = false;
    bool attemptRefresh_ = false;
    pajlada::Signals::SignalHolder connections_;
};

/// The user's name in a 7TV paint with the paint's name below, like in
/// Moltorino.
class PaintTileButton final : public QPushButton
{
public:
    /// `jiltv` for a JilTV paint, else a 7TV one.
    PaintTileButton(QString paintId, QString paintName, QString userName,
                    const QColor &userColor, QWidget *parent,
                    bool jiltv = false)
        : QPushButton(parent)
        , jiltv_(jiltv)
        , paintId_(std::move(paintId))
        , paintName_(std::move(paintName))
        , userName_(std::move(userName))
        , userColor_(userColor)
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        this->setFixedHeight(PAINT_TILE_HEIGHT);
        this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        // Animated paints only move when the tile is painted again.
        this->connections_.managedConnect(
            getApp()->getEmotes()->getGIFTimer()->signal, [this] {
                const auto paint = this->paint();
                if (paint && paint->animated() && this->isVisible())
                {
                    this->update();
                }
            });
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const auto rect = this->rect().adjusted(0, 0, -1, -1);
        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(selectionRect, badgeTileRadius(),
                                    badgeTileRadius());
            paintBadgeTileBackground(painter,
                                     selectionRect.adjusted(2, 2, -2, -2),
                                     this->underMouse(), this->isDown());
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown());
        }

        // The name, in the paint if there is one.
        auto nameFont = this->font();
        nameFont.setBold(true);
        nameFont.setPointSizeF(nameFont.pointSizeF() * 1.15);
        const QFontMetricsF nameMetrics(nameFont);
        const auto nameText = nameMetrics.elidedText(
            this->userName_, Qt::ElideRight, rect.width() - 8);
        const QSizeF nameSize(nameMetrics.horizontalAdvance(nameText) + 2,
                              nameMetrics.height());
        const QPointF namePos((rect.width() - nameSize.width()) / 2, 5);

        const auto paint = this->paint();
        if (paint)
        {
            const auto pixmap =
                paint->getPixmap(nameText, nameFont, this->userColor_, nameSize,
                                 1.0F, float(this->devicePixelRatioF()));
            painter.drawPixmap(namePos, pixmap);
        }
        else
        {
            painter.setFont(nameFont);
            painter.setPen(this->userColor_);
            painter.drawText(QRectF(namePos, nameSize), Qt::AlignLeft,
                             nameText);
        }

        // The paint's name below.
        auto label = getApp()->getThemes()->window.text;
        label.setAlpha(180);
        painter.setFont(this->font());
        painter.setPen(label);
        const QRectF labelRect(
            4, rect.height() - QFontMetricsF(this->font()).height() - 5,
            rect.width() - 8, QFontMetricsF(this->font()).height());
        painter.drawText(labelRect, Qt::AlignHCenter,
                         QFontMetricsF(this->font())
                             .elidedText(this->paintName_, Qt::ElideRight,
                                         labelRect.width()));

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect);
        }
    }

private:
    std::shared_ptr<Paint> paint() const
    {
        if (this->paintId_.isEmpty())
        {
            return nullptr;
        }
        return this->jiltv_
                   ? Jiltv::instance().paintById(this->paintId_)
                   : getApp()->getSeventvPaints()->getPaintById(this->paintId_);
    }

    bool jiltv_ = false;
    QString paintId_;
    QString paintName_;
    QString userName_;
    QColor userColor_;
    bool selected_ = false;
    pajlada::Signals::SignalHolder connections_;
};

/// The user's name in a JilTV name font (and the JilTV paint worn now) with
/// the font's name below.
class FontTileButton final : public QPushButton
{
public:
    /// An empty `fontId` shows the default font.
    FontTileButton(QString fontId, QString fontName, QString paintId,
                   QString userName, const QColor &userColor, QWidget *parent)
        : QPushButton(parent)
        , fontId_(std::move(fontId))
        , fontName_(std::move(fontName))
        , paintId_(std::move(paintId))
        , userName_(std::move(userName))
        , userColor_(userColor)
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        this->setFixedHeight(PAINT_TILE_HEIGHT);
        this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        // Paint again while the font file loads, and for animated paints.
        this->connections_.managedConnect(
            getApp()->getEmotes()->getGIFTimer()->signal, [this] {
                if (!this->isVisible())
                {
                    return;
                }
                const auto paint = this->paint();
                if ((!this->fontId_.isEmpty() && !this->fontLoaded_) ||
                    (paint && paint->animated()))
                {
                    this->update();
                }
            });
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const auto rect = this->rect().adjusted(0, 0, -1, -1);
        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(selectionRect, badgeTileRadius(),
                                    badgeTileRadius());
            paintBadgeTileBackground(painter,
                                     selectionRect.adjusted(2, 2, -2, -2),
                                     this->underMouse(), this->isDown());
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown());
        }

        // The name in the font; the default font until its file is there.
        auto baseFont = this->font();
        baseFont.setBold(true);
        baseFont.setPointSizeF(baseFont.pointSizeF() * 1.15);
        auto nameFont = baseFont;
        qreal shift = 0;
        if (!this->fontId_.isEmpty())
        {
            const auto font =
                Jiltv::instance().fontById(this->fontId_, baseFont);
            this->fontLoaded_ = font.has_value();
            if (font)
            {
                nameFont = font->font;
                shift = font->shift;
            }
        }
        const QFontMetricsF nameMetrics(nameFont);
        const auto nameText = nameMetrics.elidedText(
            this->userName_, Qt::ElideRight, rect.width() - 8);
        const QSizeF nameSize(nameMetrics.horizontalAdvance(nameText) + 2,
                              nameMetrics.height());
        const QPointF namePos((rect.width() - nameSize.width()) / 2, 5 + shift);

        const auto paint = this->paint();
        if (paint)
        {
            const auto pixmap =
                paint->getPixmap(nameText, nameFont, this->userColor_, nameSize,
                                 1.0F, float(this->devicePixelRatioF()));
            painter.drawPixmap(namePos, pixmap);
        }
        else
        {
            painter.setFont(nameFont);
            painter.setPen(this->userColor_);
            painter.drawText(QRectF(namePos, nameSize), Qt::AlignLeft,
                             nameText);
        }

        // The font's name below.
        auto label = getApp()->getThemes()->window.text;
        label.setAlpha(180);
        painter.setFont(this->font());
        painter.setPen(label);
        const QRectF labelRect(
            4, rect.height() - QFontMetricsF(this->font()).height() - 5,
            rect.width() - 8, QFontMetricsF(this->font()).height());
        painter.drawText(labelRect, Qt::AlignHCenter,
                         QFontMetricsF(this->font())
                             .elidedText(this->fontName_, Qt::ElideRight,
                                         labelRect.width()));

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect);
        }
    }

private:
    std::shared_ptr<Paint> paint() const
    {
        if (this->paintId_.isEmpty())
        {
            return nullptr;
        }
        return Jiltv::instance().paintById(this->paintId_);
    }

    QString fontId_;
    QString fontName_;
    QString paintId_;
    QString userName_;
    QColor userColor_;
    bool selected_ = false;
    bool fontLoaded_ = false;
    pajlada::Signals::SignalHolder connections_;
};

/// Draws a profile picture with a frame around it; the picture and frame
/// come from functions, asked whenever it is painted.
class AvatarWithFrame : public QWidget
{
public:
    AvatarWithFrame(std::function<ImagePtr()> avatar,
                    std::function<ImagePtr()> frame, QWidget *parent)
        : QWidget(parent)
        , avatar_(std::move(avatar))
        , frame_(std::move(frame))
    {
        this->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        // Repaint while images load, and for animated frames
        this->connections_.managedConnect(
            getApp()->getEmotes()->getGIFTimer()->signal, [this] {
                if (this->isVisible() && this->needsRepaint())
                {
                    this->update();
                }
            });
        this->connections_.managedConnect(
            getApp()->getWindows()->layoutRequested, [this](Channel *) {
                if (this->isVisible() && this->needsRepaint())
                {
                    this->update();
                }
            });
    }

    void paintInto(QPainter &painter, const QRectF &rect)
    {
        const auto avatar = this->avatar_ ? this->avatar_() : nullptr;
        const auto frame = this->frame_ ? this->frame_() : nullptr;
        QPixmap avatarPixmap;
        bool loading = false;
        if (avatar)
        {
            if (auto pixmap = avatar->pixmapOrLoad())
            {
                avatarPixmap = *pixmap;
            }
            else
            {
                loading = true;
            }
        }
        if (!paintAvatarWithFrame(painter, rect, avatarPixmap, frame))
        {
            loading = true;
        }
        this->loading_ = loading;
        this->animated_ = frame && frame->animated();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        const auto side = std::min(this->width(), this->height());
        this->paintInto(painter,
                        QRectF((this->width() - side) / 2.0,
                               (this->height() - side) / 2.0, side, side));
    }

private:
    bool needsRepaint() const
    {
        return this->loading_ || this->animated_;
    }

    std::function<ImagePtr()> avatar_;
    std::function<ImagePtr()> frame_;
    bool loading_ = true;
    bool animated_ = false;
    pajlada::Signals::SignalHolder connections_;
};

/// A JilTV frame around the own profile picture, to pick it.
class FrameTileButton final : public QPushButton
{
public:
    FrameTileButton(const GqlBadge &frame, std::function<ImagePtr()> avatar,
                    const ImagePtr &frameImage, QWidget *parent)
        : QPushButton(parent)
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setFocusPolicy(Qt::StrongFocus);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        this->setFixedSize(FRAME_TILE_SIZE, FRAME_TILE_SIZE);
        this->setToolTip(frame.title);
        this->picture_ = new AvatarWithFrame(
            std::move(avatar),
            [frameImage] {
                return frameImage;
            },
            this);
        this->picture_->hide();
        // The hidden picture doesn't repaint itself, so the tile does
        this->connections_.managedConnect(
            getApp()->getEmotes()->getGIFTimer()->signal, [this] {
                if (this->isVisible())
                {
                    this->update();
                }
            });
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

protected:
    bool event(QEvent *event) override
    {
        return handleTileTooltip(this, event) || QPushButton::event(event);
    }

    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const auto rect = this->rect().adjusted(0, 0, -1, -1);
        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(selectionRect);
            paintBadgeTileBackground(painter,
                                     selectionRect.adjusted(2, 2, -2, -2),
                                     this->underMouse(), this->isDown(), true);
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown(), true);
        }

        // A gap to the round edge, like badges have to theirs
        const int pad = BADGE_TILE_PADDING;
        const auto side = std::min(rect.width(), rect.height()) - (pad * 2);
        this->picture_->paintInto(
            painter, QRectF((rect.width() - side) / 2.0,
                            (rect.height() - side) / 2.0, side, side));

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect, true);
        }
    }

private:
    AvatarWithFrame *picture_{};
    bool selected_ = false;
    pajlada::Signals::SignalHolder connections_;
};

/// The user's name with a BetterTTV username effect and the effect's name
/// below, like the 7TV paints.
class BttvEffectTileButton final : public QPushButton
{
public:
    /// `effect` is null for no effect.
    BttvEffectTileButton(const BttvUsernameEffect *effect, QString userName,
                         const QColor &userColor, QWidget *parent)
        : QPushButton(parent)
        , effectId_(effect == nullptr ? QString{} : effect->id)
        , label_(effect == nullptr ? QStringLiteral("No effect")
                                   : effect->label)
        , userName_(std::move(userName))
        , userColor_(userColor)
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        this->setFixedHeight(PAINT_TILE_HEIGHT);
        this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        if (effect != nullptr && !effect->texture.isEmpty())
        {
            this->texture_ = Image::fromUrl(Url{effect->texture});
            this->outline_ = QColor(effect->outline);
        }

        // The effects move; the texture also has to be loaded first.
        this->connections_.managedConnect(
            getApp()->getEmotes()->getGIFTimer()->signal, [this] {
                if (!this->isVisible())
                {
                    return;
                }
                if (this->texture_ != nullptr)
                {
                    // The texture moves by a fraction of a pixel per frame;
                    // a new picture every half pixel looks the same.
                    const auto step = int(textureOffset() * 2);
                    if (step != this->paintedStep_)
                    {
                        this->update();
                    }
                }
                else if (this->effectId_ == u"flare")
                {
                    // The light is only there half of the time.
                    const bool lit = flarePhase() < 1.0;
                    if (lit || this->flareLit_)
                    {
                        this->flareLit_ = lit;
                        this->update();
                    }
                }
            });
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

    /// Draws the tile dimmed. An opacity effect on the widget would do the
    /// same, but draws every frame of the moving name twice.
    void setLocked(bool locked)
    {
        this->locked_ = locked;
        this->update();
    }

protected:
    bool event(QEvent *event) override
    {
        return handleTileTooltip(this, event) || QPushButton::event(event);
    }

    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (this->locked_)
        {
            painter.setOpacity(0.35);
        }

        const auto rect = this->rect().adjusted(0, 0, -1, -1);
        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(selectionRect, badgeTileRadius(),
                                    badgeTileRadius());
            paintBadgeTileBackground(painter,
                                     selectionRect.adjusted(2, 2, -2, -2),
                                     this->underMouse(), this->isDown());
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown());
        }

        auto nameFont = this->font();
        nameFont.setBold(true);
        nameFont.setPointSizeF(nameFont.pointSizeF() * 1.15);
        const QFontMetricsF nameMetrics(nameFont);
        const auto nameText = nameMetrics.elidedText(
            this->userName_, Qt::ElideRight, rect.width() - 12);
        const auto nameWidth = nameMetrics.horizontalAdvance(nameText);
        const QPointF namePos((rect.width() - nameWidth) / 2, 5);
        QPainterPath name;
        name.addText(namePos.x(), namePos.y() + nameMetrics.ascent(), nameFont,
                     nameText);

        painter.setPen(Qt::NoPen);
        if (this->texture_ != nullptr)
        {
            // An outline that is thicker below, then the moving texture.
            painter.setPen(QPen(this->outline_, 2, Qt::SolidLine, Qt::RoundCap,
                                Qt::RoundJoin));
            painter.setBrush(this->outline_);
            painter.drawPath(name.translated(0, 2));
            painter.drawPath(name);
            painter.setPen(Qt::NoPen);

            const auto pixmap = this->texture_->pixmapOrLoad();
            if (pixmap)
            {
                this->paintedStep_ = int(textureOffset() * 2);
                const auto offset = this->paintedStep_ / 2.0;
                QBrush brush(*pixmap);
                brush.setTransform(QTransform::fromTranslate(-offset, -offset));
                painter.setBrush(brush);
            }
            else
            {
                painter.setBrush(this->userColor_);
            }
            painter.drawPath(name);
        }
        else if (this->effectId_ == u"glow")
        {
            // A soft light around the name in its color.
            auto light = this->userColor_;
            light.setAlpha(22);
            painter.setBrush(Qt::NoBrush);
            for (const int width : {12, 9, 6, 3})
            {
                painter.setPen(QPen(light, width, Qt::SolidLine, Qt::RoundCap,
                                    Qt::RoundJoin));
                painter.drawPath(name);
            }
            painter.setPen(Qt::NoPen);
            painter.setBrush(this->userColor_);
            painter.drawPath(name);
        }
        else
        {
            painter.setBrush(this->userColor_);
            painter.drawPath(name);
            if (this->effectId_ == u"flare")
            {
                // A light that crosses the name in the first half of every
                // eight seconds.
                const auto phase = flarePhase();
                if (phase < 1.0)
                {
                    const auto center =
                        namePos.x() - nameWidth + (4 * nameWidth * phase);
                    const auto reach = 0.2 * nameWidth;
                    QColor shine((this->userColor_.red() + (4 * 255)) / 5,
                                 (this->userColor_.green() + (4 * 255)) / 5,
                                 (this->userColor_.blue() + (4 * 255)) / 5);
                    auto clear = shine;
                    clear.setAlpha(0);
                    QLinearGradient gradient(center - reach, 0, center + reach,
                                             0);
                    gradient.setColorAt(0, clear);
                    gradient.setColorAt(0.5, shine);
                    gradient.setColorAt(1, clear);
                    painter.setBrush(gradient);
                    painter.drawPath(name);
                }
            }
        }

        // The effect's name below.
        auto label = getApp()->getThemes()->window.text;
        label.setAlpha(180);
        painter.setFont(this->font());
        painter.setPen(label);
        const QRectF labelRect(
            4, rect.height() - QFontMetricsF(this->font()).height() - 5,
            rect.width() - 8, QFontMetricsF(this->font()).height());
        painter.drawText(
            labelRect, Qt::AlignHCenter,
            QFontMetricsF(this->font())
                .elidedText(this->label_, Qt::ElideRight, labelRect.width()));

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect);
        }
    }

private:
    /// Below 1 while the light of the flare crosses the name: the first
    /// half of every eight seconds.
    static double flarePhase()
    {
        return double(QDateTime::currentMSecsSinceEpoch() % 8000) / 4000.0;
    }

    /// How far the 96 pixel texture has moved; once around in 16 seconds.
    static double textureOffset()
    {
        return double(QDateTime::currentMSecsSinceEpoch() % 16000) * 96.0 /
               16000.0;
    }

    QString effectId_;
    QString label_;
    QString userName_;
    QColor userColor_;
    ImagePtr texture_;
    QColor outline_;
    /// The texture's position at the last paint, in half pixels.
    int paintedStep_ = -1;
    bool flareLit_ = false;
    bool locked_ = false;
    bool selected_ = false;
    pajlada::Signals::SignalHolder connections_;
};

constexpr int ORDER_KEY_ROLE = Qt::UserRole;
constexpr int ORDER_VISIBLE_ROLE = Qt::UserRole + 1;

/// Where the eye of a row of the badge order is
QRect orderEyeRect(QRect row, qreal scale)
{
    const int width = qRound(34 * scale);
    return {row.right() - width, row.top(), width, row.height()};
}

/// A row of the badge order: a grip, the name of the badge and an eye that
/// shows and hides it. Taken from Moltorino.
class BadgeOrderDelegate final : public QStyledItemDelegate
{
public:
    explicit BadgeOrderDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    std::function<void(const QString &, bool)> visibilityChanged;
    float uiScale = 1.F;

    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex & /*index*/) const override
    {
        // No width of its own: the row is as wide as the list
        return QSize{0, std::max(qRound(32 * this->uiScale),
                                 option.fontMetrics.height() + 8)};
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        auto background = getTheme()->splits.input.background;
        if (selected)
        {
            background = getTheme()->tabs.selected.backgrounds.regular;
        }
        else if (hovered)
        {
            background = getTheme()->splits.header.background;
        }
        painter->fillRect(option.rect, background);

        auto text =
            selected ? getTheme()->tabs.selected.text : getTheme()->window.text;
        auto muted = text;
        muted.setAlpha(155);

        painter->setPen(Qt::NoPen);
        painter->setBrush(muted);
        const int gripX = option.rect.left() + qRound(10 * this->uiScale);
        const int centerY = option.rect.center().y();
        for (int xOffset : {0, 5})
        {
            for (int yOffset : {-5, 0, 5})
            {
                painter->drawEllipse(QPoint{gripX + xOffset, centerY + yOffset},
                                     1, 1);
            }
        }

        painter->setPen(text);
        painter->setFont(option.font);
        const QRect textRect = option.rect.adjusted(
            qRound(30 * this->uiScale), 0, -qRound(42 * this->uiScale), 0);
        painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                          index.data(Qt::DisplayRole).toString());

        const bool visible = index.data(ORDER_VISIBLE_ROLE).toBool();
        const auto eyeRect =
            orderEyeRect(option.rect, this->uiScale)
                .adjusted(qRound(7 * this->uiScale), qRound(8 * this->uiScale),
                          -qRound(7 * this->uiScale),
                          -qRound(8 * this->uiScale));
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(visible ? text : muted, 1.5));
        QPainterPath eye;
        eye.moveTo(eyeRect.left(), eyeRect.center().y());
        eye.cubicTo(eyeRect.left() + 5, eyeRect.top(), eyeRect.right() - 5,
                    eyeRect.top(), eyeRect.right(), eyeRect.center().y());
        eye.cubicTo(eyeRect.right() - 5, eyeRect.bottom(), eyeRect.left() + 5,
                    eyeRect.bottom(), eyeRect.left(), eyeRect.center().y());
        painter->drawPath(eye);
        if (visible)
        {
            painter->setBrush(text);
            painter->drawEllipse(eyeRect.center(), 2, 2);
        }
        else
        {
            painter->drawLine(eyeRect.topLeft(), eyeRect.bottomRight());
        }
        painter->restore();
    }

    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option,
                     const QModelIndex &index) override
    {
        if (event->type() != QEvent::MouseButtonRelease)
        {
            return false;
        }
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton ||
            !orderEyeRect(option.rect, this->uiScale).contains(mouse->pos()))
        {
            return false;
        }
        const bool visible = index.data(ORDER_VISIBLE_ROLE).toBool();
        const auto key = index.data(ORDER_KEY_ROLE).toString();
        const bool changed =
            model->setData(index, !visible, ORDER_VISIBLE_ROLE);
        if (changed)
        {
            model->setData(index,
                           visible ? QStringLiteral("Hidden in chat")
                                   : QStringLiteral("Visible in chat"),
                           Qt::ToolTipRole);
            if (this->visibilityChanged)
            {
                this->visibilityChanged(key, !visible);
            }
        }
        return changed;
    }
};

/// A field for saturation and value with a bar for the hue beneath.
/// Taken from Moltorino.
class InlineColorPicker final : public QWidget
{
public:
    explicit InlineColorPicker(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        this->setObjectName(QStringLiteral("InlineColorPicker"));
        this->setMinimumHeight(108);
        this->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

        this->setMouseTracking(true);
        this->setCursor(Qt::CrossCursor);
        this->setColor(QColor(QStringLiteral("#FF7F50")));
    }

    void setColor(const QColor &color)
    {
        if (!color.isValid())
        {
            return;
        }
        const auto hue = color.hsvHueF();
        if (hue >= 0.0F)
        {
            this->hue_ = hue;
        }
        this->saturation_ = color.hsvSaturationF();
        this->value_ = color.valueF();
        this->update();
    }

    /// Whether the color is being changed with the mouse right now
    bool dragging() const
    {
        return this->dragging_;
    }

    /// Called while the color is changed with the mouse
    std::function<void(const QColor &)> colorChanged;

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto field = this->fieldRect();
        const auto hueBar = this->hueRect();

        QLinearGradient saturation(field.topLeft(), field.topRight());
        saturation.setColorAt(0.0, Qt::white);
        saturation.setColorAt(
            1.0, QColor::fromHsvF(static_cast<float>(this->hue_), 1.0F, 1.0F));
        painter.fillRect(field, saturation);
        QLinearGradient value(field.topLeft(), field.bottomLeft());
        value.setColorAt(0.0, QColor(0, 0, 0, 0));
        value.setColorAt(1.0, Qt::black);
        painter.fillRect(field, value);

        QLinearGradient hues(hueBar.topLeft(), hueBar.topRight());
        for (int i = 0; i <= 6; ++i)
        {
            hues.setColorAt(
                i / 6.0,
                QColor::fromHsvF(static_cast<float>(i) / 6.0F, 1.0F, 1.0F));
        }
        painter.fillRect(hueBar, hues);

        auto border = getTheme()->splits.header.border;
        painter.setPen(border);
        painter.drawRect(field.adjusted(0, 0, -1, -1));
        painter.drawRect(hueBar.adjusted(0, 0, -1, -1));

        const QPointF fieldPoint{
            field.left() + (this->saturation_ * (field.width() - 1)),
            field.top() + ((1.0 - this->value_) * (field.height() - 1))};
        painter.setPen(QPen(Qt::black, 3));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(fieldPoint, 5, 5);
        painter.setPen(QPen(Qt::white, 1));
        painter.drawEllipse(fieldPoint, 5, 5);

        const auto hueX = hueBar.left() + (this->hue_ * (hueBar.width() - 1));
        painter.setPen(QPen(Qt::black, 3));
        painter.drawLine(QPointF{hueX, qreal(hueBar.top() - 1)},
                         QPointF{hueX, qreal(hueBar.bottom() + 1)});
        painter.setPen(QPen(Qt::white, 1));
        painter.drawLine(QPointF{hueX, qreal(hueBar.top() - 1)},
                         QPointF{hueX, qreal(hueBar.bottom() + 1)});
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton)
        {
            return;
        }
        const auto point = event->position().toPoint();
        const bool huePressed =
            this->hueRect().adjusted(0, -4, 0, 4).contains(point);
        if (!huePressed && !this->fieldRect().contains(point))
        {
            this->dragging_ = false;
            event->accept();
            return;
        }
        this->dragging_ = true;
        this->draggingHue_ = huePressed;
        this->updateFromPoint(point);
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (this->dragging_ && event->buttons().testFlag(Qt::LeftButton))
        {
            this->updateFromPoint(event->position().toPoint());
            event->accept();
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
        {
            this->dragging_ = false;
            this->draggingHue_ = false;
            event->accept();
        }
    }

private:
    QRect fieldRect() const
    {
        return QRect{0, 0, this->width(), this->height() - 25};
    }

    QRect hueRect() const
    {
        return QRect{0, this->height() - 17, this->width(), 13};
    }

    void updateFromPoint(QPoint point)
    {
        if (this->draggingHue_)
        {
            const auto rect = this->hueRect();
            this->hue_ = std::clamp((point.x() - rect.left()) /
                                        double(std::max(1, rect.width() - 1)),
                                    0.0, 1.0);
        }
        else
        {
            const auto rect = this->fieldRect();
            this->saturation_ =
                std::clamp((point.x() - rect.left()) /
                               double(std::max(1, rect.width() - 1)),
                           0.0, 1.0);
            this->value_ =
                1.0 - std::clamp((point.y() - rect.top()) /
                                     double(std::max(1, rect.height() - 1)),
                                 0.0, 1.0);
        }
        const auto color =
            QColor::fromHsvF(static_cast<float>(this->hue_),
                             static_cast<float>(this->saturation_),
                             static_cast<float>(this->value_));
        this->update();
        if (this->colorChanged)
        {
            this->colorChanged(color);
        }
    }

    double hue_ = 0.0;
    double saturation_ = 1.0;
    double value_ = 1.0;
    bool dragging_ = false;
    bool draggingHue_ = false;
};

class ColorTileButton final : public QPushButton
{
public:
    ColorTileButton(const QColor &color, const QString &label, QWidget *parent)
        : QPushButton(parent)
        , color_(color)
        , label_(label)
    {
        this->setCursor(Qt::PointingHandCursor);
        this->setFocusPolicy(Qt::StrongFocus);
        this->setAttribute(Qt::WA_Hover, true);
        this->setFlat(true);
        this->setFixedSize(BADGE_ICON_SIZE.width() + BADGE_TILE_PADDING * 2,
                           BADGE_ICON_SIZE.height() + BADGE_TILE_PADDING * 2);
        this->setToolTip(label);
    }

    void setSelected(bool selected)
    {
        this->selected_ = selected;
        this->update();
    }

protected:
    bool event(QEvent *event) override
    {
        return handleTileTooltip(this, event) || QPushButton::event(event);
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const auto rect = this->rect().adjusted(0, 0, -1, -1);

        if (this->selected_)
        {
            const auto selectionRect = this->rect().adjusted(1, 1, -2, -2);
            painter.setPen(QPen(badgeSelectedColor(), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(selectionRect, badgeTileRadius(),
                                    badgeTileRadius());
            const auto innerRect = selectionRect.adjusted(2, 2, -2, -2);
            paintBadgeTileBackground(painter, innerRect, this->underMouse(),
                                     this->isDown());
        }
        else
        {
            paintBadgeTileBackground(painter, rect, this->underMouse(),
                                     this->isDown());
        }

        const int pad = BADGE_TILE_PADDING;
        const QRect colorRect(pad, pad, rect.width() - pad * 2,
                              rect.height() - pad * 2);

        painter.setPen(QPen(getApp()->getThemes()->splits.header.border, 1));
        painter.setBrush(this->color_);
        painter.drawRoundedRect(colorRect, 2, 2);

        if (this->hasFocus())
        {
            paintBadgeTileFocusRing(painter, rect);
        }
    }

private:
    QColor color_;
    QString label_;
    bool selected_ = false;
};

bool isValidCustomHexColor(const QString &text)
{
    static const QRegularExpression re(QStringLiteral("^#[0-9A-Fa-f]{6}$"));
    return re.match(text.trimmed()).hasMatch();
}

QString normalizeCustomHexInput(const QString &text)
{
    const auto trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.startsWith('#'))
    {
        return trimmed;
    }

    static const QRegularExpression hexOnly(
        QStringLiteral("^[0-9A-Fa-f]{1,6}$"));
    if (hexOnly.match(trimmed).hasMatch())
    {
        return '#' + trimmed;
    }

    return trimmed;
}

std::vector<BadgePreviewFallback> toBadgePreviewFallbacks(
    const std::unordered_map<QString, GqlBadge> &lookup)
{
    std::vector<BadgePreviewFallback> result;
    result.reserve(lookup.size());

    for (const auto &[setID, badge] : lookup)
    {
        std::ignore = setID;
        result.push_back({
            .setID = badge.setID,
            .version = badge.version,
            .title = badge.title,
            .image1x = badge.image1x,
            .image2x = badge.image2x,
            .image4x = badge.image4x,
        });
    }

    return result;
}

const GqlBadge *findAuthorityBadge(const QVector<GqlBadge> &badges,
                                   const QString &setID)
{
    for (const auto &badge : badges)
    {
        if (badge.setID.compare(setID, Qt::CaseInsensitive) == 0)
        {
            return &badge;
        }
    }

    return nullptr;
}

bool isLeadModeratorSet(const QString &setID)
{
    return setID.compare(QStringLiteral("lead_moderator"),
                         Qt::CaseInsensitive) == 0;
}

bool hasLeadModeratorChoice(const GqlChatSettingsBadges &badgeState)
{
    return findAuthorityBadge(badgeState.authorityBadges,
                              QStringLiteral("lead_moderator")) != nullptr &&
           findAuthorityBadge(badgeState.authorityBadges,
                              QStringLiteral("moderator")) != nullptr;
}

bool usesLeadModeratorBadge(const GqlChatSettingsBadges &badgeState)
{
    if (!badgeState.selectedAuthorityBadge.setID.isEmpty())
    {
        return isLeadModeratorSet(badgeState.selectedAuthorityBadge.setID);
    }

    // Twitch defaults lead mods to the hammer badge.
    return findAuthorityBadge(badgeState.authorityBadges,
                              QStringLiteral("lead_moderator")) != nullptr;
}

std::vector<TwitchBadge> collectPreviewBadges(
    const GqlChatSettingsBadges &badgeState, TwitchChannel *channel,
    const QString &userId)
{
    std::vector<TwitchBadge> badges;
    QSet<QString> addedSetIds;

    const auto addBadge = [&](const QString &setID, const QString &version) {
        if (setID.isEmpty() || addedSetIds.contains(setID))
        {
            return;
        }
        addedSetIds.insert(setID);
        badges.emplace_back(setID, version);
    };

    if (!badgeState.selectedAuthorityBadge.setID.isEmpty())
    {
        addBadge(badgeState.selectedAuthorityBadge.setID,
                 badgeState.selectedAuthorityBadge.version);
    }
    else
    {
        const auto *leadBadge = findAuthorityBadge(
            badgeState.authorityBadges, QStringLiteral("lead_moderator"));
        if (leadBadge != nullptr)
        {
            addBadge(leadBadge->setID, leadBadge->version);
        }
        else
        {
            for (const auto &badge : badgeState.authorityBadges)
            {
                addBadge(badge.setID, badge.version);
            }
        }
    }

    if (channel != nullptr)
    {
        const auto snapshot = channel->getMessageSnapshot(100);
        for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it)
        {
            if ((*it)->userID != userId)
            {
                continue;
            }

            for (const auto &tb : (*it)->twitchBadges)
            {
                if (tb.flag_ == MessageElementFlag::BadgeSubscription)
                {
                    addBadge(tb.key_, tb.value_);
                }
            }
            break;
        }
    }

    // Custom channel badges replace the global vanity badge, not the sub badge.
    if (badgeState.useCustomChannelBadge)
    {
        addBadge(badgeState.selectedChannelBadge.setID,
                 badgeState.selectedChannelBadge.version);
    }
    else
    {
        addBadge(badgeState.selectedGlobalBadge.setID,
                 badgeState.selectedGlobalBadge.version);
    }

    return badges;
}

std::unordered_map<QString, GqlBadge> gqlBadgeLookup(
    const GqlChatSettingsBadges &badgeState)
{
    std::unordered_map<QString, GqlBadge> lookup;

    const auto add = [&](const GqlBadge &badge) {
        if (!badge.setID.isEmpty())
        {
            lookup[badge.setID] = badge;
        }
    };

    for (const auto &badge : badgeState.authorityBadges)
    {
        add(badge);
    }
    add(badgeState.selectedAuthorityBadge);
    add(badgeState.selectedGlobalBadge);
    add(badgeState.selectedChannelBadge);

    for (const auto &badge : badgeState.availableGlobal)
    {
        add(badge);
    }
    for (const auto &badge : badgeState.availableChannel)
    {
        add(badge);
    }

    return lookup;
}

QString resolveSelfDisplayName(const QString &userId, const QString &loginName,
                               TwitchChannel *channel)
{
    if (auto twitchUser = getApp()->getTwitchUsers()->resolveID({userId});
        twitchUser && !twitchUser->displayName.isEmpty())
    {
        return twitchUser->displayName;
    }

    if (channel != nullptr)
    {
        const auto snapshot = channel->getMessageSnapshot(100);
        for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it)
        {
            if ((*it)->userID != userId)
            {
                continue;
            }

            if (!(*it)->displayName.isEmpty())
            {
                return (*it)->displayName;
            }

            if (!(*it)->localizedName.isEmpty())
            {
                return (*it)->localizedName;
            }
            break;
        }
    }

    return loginName;
}

int contentHorizontalChrome(float scale)
{
    return contentHorizontalMargin(scale) * 2 + scaledMetric(scale, 12, 8);
}

int measureMessageContentWidth(const MessagePtr &message, float scale,
                               float dpr)
{
    if (message == nullptr)
    {
        return 0;
    }

    MessageLayout layout(message);
    MessageColors colors;
    colors.applyTheme(getApp()->getThemes(), false, 255);

    constexpr int PROBE_WIDTH = 10000;
    layout.layout(
        {
            .messageColors = colors,
            .flags = getApp()->getWindows()->getWordFlags(),
            .width = PROBE_WIDTH,
            .scale = scale,
            .imageScale = scale * dpr,
            .selectedChannel = nullptr,
            .message = *message,
        },
        false);

    return layout.getLayoutContentWidth();
}

}  // namespace

std::vector<QPointer<TwitchBadgePickerDialog>>
    TwitchBadgePickerDialog::activeDialogs_;

TwitchBadgePickerDialog::TwitchBadgePickerDialog(TwitchChannel *channel,
                                                 QWidget *parent)
    : DraggablePopup(true, parent)
    , channel_(channel)
{
    this->setAttribute(Qt::WA_DeleteOnClose);
    this->setObjectName("TwitchBadgePickerDialog");
    this->setWindowTitle("Select Badge");
    this->setScaleIndependentSize(DEFAULT_DIALOG_SIZE);

    auto *container = this->getLayoutContainer();
    container->setObjectName("TwitchBadgePickerDialogRoot");
    container->setMouseTracking(true);
    this->mainLayout_ = new QVBoxLayout(container);
    this->mainLayout_->setSpacing(0);

    // Header
    this->headerWidget_ = new QWidget(container);
    this->headerWidget_->setObjectName("TwitchBadgePickerHeader");
    auto *headerLayout = new QHBoxLayout(this->headerWidget_);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(4);

    this->headerTitleLabel_ = new QLabel("Select Badge", this->headerWidget_);
    this->headerTitleLabel_->setObjectName("TwitchBadgePickerTitle");
    headerLayout->addWidget(this->headerTitleLabel_);
    headerLayout->addStretch(1);

    this->pinButton_ = this->createPinButton();
    headerLayout->addWidget(this->pinButton_);

    this->closeButton_ = new SvgButton(
        {.dark = ":/buttons/cancel.svg", .light = ":/buttons/cancelDark.svg"},
        this, QSize{3, 3});
    this->closeButton_->setScaleIndependentSize(18, 18);
    this->closeButton_->setToolTip("Close");
    this->closeButton_->setCursor(Qt::PointingHandCursor);
    this->closeButton_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    QObject::connect(this->closeButton_, &Button::leftClicked, this,
                     &QWidget::close);
    headerLayout->addWidget(this->closeButton_);
    this->mainLayout_->addWidget(this->headerWidget_);

    auto *separator = new Line(false);
    separator->setObjectName("TwitchBadgePickerDialogSeparator");
    separator->setFixedHeight(scaledSeparatorHeight(this->scale()));
    this->mainLayout_->addWidget(separator);

    this->previewWidget_ = new QWidget(container);
    this->previewWidget_->setObjectName("TwitchBadgePickerPreview");
    auto *previewLayout = new QVBoxLayout(this->previewWidget_);
    previewLayout->setContentsMargins(0, scaledMetric(this->scale(), 4, 2), 0,
                                      scaledMetric(this->scale(), 4, 2));
    previewLayout->setSpacing(0);
    auto *previewRow = new QHBoxLayout();
    previewRow->setContentsMargins(0, 0, 0, 0);
    previewRow->setSpacing(scaledMetric(this->scale(), 6, 3));
    this->previewAvatar_ = new AvatarWithFrame(
        [this] {
            return this->ownAvatar_;
        },
        [this] {
            return this->previewFrame();
        },
        this->previewWidget_);
    const int avatarSide = scaledMetric(this->scale(), 40, 24);
    this->previewAvatar_->setFixedSize(avatarSide, avatarSide);
    previewRow->addWidget(this->previewAvatar_, 0, Qt::AlignVCenter);
    this->previewView_ = new MessageView(this->previewWidget_);
    previewRow->addWidget(this->previewView_, 1);
    previewLayout->addLayout(previewRow);
    this->loadOwnAvatar();
    this->mainLayout_->addWidget(this->previewWidget_);

    // Tab rows
    const int tabSpacing = 4;
    const int tabTopMargin = scaledMetric(this->scale(), 4, 2);
    auto *tabRows = new QVBoxLayout();
    tabRows->setSpacing(tabSpacing);
    tabRows->setContentsMargins(0, tabTopMargin, 0, 0);

    auto *badgeTabRow = new QHBoxLayout();
    badgeTabRow->setSpacing(tabSpacing);

    this->globalTabButton_ = new QPushButton("Global Badge", container);
    this->globalTabButton_->setObjectName("TwitchBadgePickerTab");
    this->globalTabButton_->setCheckable(true);
    this->globalTabButton_->setChecked(true);
    this->globalTabButton_->setCursor(Qt::PointingHandCursor);
    this->globalTabButton_->setSizePolicy(QSizePolicy::Expanding,
                                          QSizePolicy::Fixed);
    QObject::connect(this->globalTabButton_, &QPushButton::clicked, this,
                     [this] {
                         this->switchView(View::GlobalBadges);
                     });

    this->channelTabButton_ = new QPushButton("Channel Badge", container);
    this->channelTabButton_->setObjectName("TwitchBadgePickerTab");
    this->channelTabButton_->setCheckable(true);
    this->channelTabButton_->setChecked(false);
    this->channelTabButton_->setCursor(Qt::PointingHandCursor);
    this->channelTabButton_->setSizePolicy(QSizePolicy::Expanding,
                                           QSizePolicy::Fixed);
    QObject::connect(this->channelTabButton_, &QPushButton::clicked, this,
                     [this] {
                         this->switchView(View::ChannelBadges);
                     });

    badgeTabRow->addWidget(this->globalTabButton_, 1);
    badgeTabRow->addWidget(this->channelTabButton_, 1);
    tabRows->addLayout(badgeTabRow);

    auto *otherTabRow = new QHBoxLayout();
    otherTabRow->setSpacing(tabSpacing);

    this->colorTabButton_ = new QPushButton("Color", container);
    this->colorTabButton_->setObjectName("TwitchBadgePickerTab");
    this->colorTabButton_->setCheckable(true);
    this->colorTabButton_->setChecked(false);
    this->colorTabButton_->setCursor(Qt::PointingHandCursor);
    this->colorTabButton_->setSizePolicy(QSizePolicy::Expanding,
                                         QSizePolicy::Fixed);
    QObject::connect(this->colorTabButton_, &QPushButton::clicked, this,
                     [this] {
                         this->switchView(View::Color);
                     });

    this->eventTabButton_ = new QPushButton("Missing / Soon", container);
    this->eventTabButton_->setObjectName("TwitchBadgePickerTab");
    this->eventTabButton_->setCheckable(true);
    this->eventTabButton_->setChecked(false);
    this->eventTabButton_->setCursor(Qt::PointingHandCursor);
    this->eventTabButton_->setSizePolicy(QSizePolicy::Expanding,
                                         QSizePolicy::Fixed);
    QObject::connect(this->eventTabButton_, &QPushButton::clicked, this,
                     [this] {
                         this->switchView(View::EventBadges);
                     });

    this->moltorinoTabButton_ = new QPushButton("Moltorino", container);
    this->moltorinoTabButton_->setObjectName("TwitchBadgePickerTab");
    this->moltorinoTabButton_->setCheckable(true);
    this->moltorinoTabButton_->setChecked(false);
    this->moltorinoTabButton_->setCursor(Qt::PointingHandCursor);
    this->moltorinoTabButton_->setSizePolicy(QSizePolicy::Expanding,
                                             QSizePolicy::Fixed);
    QObject::connect(this->moltorinoTabButton_, &QPushButton::clicked, this,
                     [this] {
                         this->switchView(View::Moltorino);
                     });

    // Roughly in the order the badges have in the chat, each paint before
    // the badge of the same service; the rest comes last.
    tabRows->addLayout(otherTabRow);

    auto *extraTabRow = new QHBoxLayout();
    extraTabRow->setSpacing(tabSpacing);
    const auto makeTab = [&](QHBoxLayout *tabRow, const QString &text,
                             View view) {
        auto *button = new QPushButton(text, container);
        button->setObjectName("TwitchBadgePickerTab");
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        QObject::connect(button, &QPushButton::clicked, this, [this, view] {
            this->switchView(view);
        });
        tabRow->addWidget(button, 1);
        return button;
    };
    this->bttvEffectTabButton_ =
        makeTab(otherTabRow, "BTTV Paint", View::BttvEffects);
    this->bttvTabButton_ = makeTab(otherTabRow, "BTTV Badge", View::Bttv);
    otherTabRow->addWidget(this->moltorinoTabButton_, 1);
    this->solrinoTabButton_ = makeTab(otherTabRow, "Solrino", View::Solrino);
    this->chatleeTabButton_ = makeTab(otherTabRow, "Chatlee", View::Chatlee);
    auto *paintTabRow = new QHBoxLayout();
    paintTabRow->setSpacing(tabSpacing);
    this->bluzyrinoTabButton_ =
        makeTab(paintTabRow, "Bluzyrino", View::Bluzyrino);
    this->jilChatTabButton_ = makeTab(paintTabRow, "JilChat", View::JilChat);
    this->dankChatTabButton_ = makeTab(paintTabRow, "DankChat", View::DankChat);
    this->badgeHQTabButton_ = makeTab(paintTabRow, "BadgeHQ", View::BadgeHQ);
    this->sevenOverlayTabButton_ =
        makeTab(paintTabRow, "7Overlay", View::SevenOverlay);
    this->wydiosTabButton_ = makeTab(paintTabRow, "Wydios", View::Wydios);
    this->sevenTvPaintTabButton_ =
        makeTab(paintTabRow, "7TV Paint", View::SevenTvPaints);
    tabRows->addLayout(paintTabRow);
    auto *jiltvTabRow = new QHBoxLayout();
    jiltvTabRow->setSpacing(tabSpacing);
    this->jiltvPaintTabButton_ =
        makeTab(jiltvTabRow, "JilTV Paint", View::JiltvPaints);
    this->jiltvBadgeTabButton_ =
        makeTab(jiltvTabRow, "JilTV Badge", View::JiltvBadges);
    this->jiltvFrameTabButton_ =
        makeTab(jiltvTabRow, "JilTV Frame", View::JiltvFrames);
    this->jiltvFontTabButton_ =
        makeTab(jiltvTabRow, "JilTV Font", View::JiltvFonts);
    // Right after the Twitch badges
    tabRows->insertLayout(1, jiltvTabRow);
    this->sevenTvBadgeTabButton_ =
        makeTab(extraTabRow, "7TV Badge", View::SevenTvBadges);
    extraTabRow->addWidget(this->colorTabButton_, 1);
    extraTabRow->addWidget(this->eventTabButton_, 1);
    this->orderTabButton_ = makeTab(extraTabRow, "Order", View::Order);
    tabRows->addLayout(extraTabRow);
    this->mainLayout_->addLayout(tabRows);
    this->tabRows_ = tabRows;

    this->searchInput_ = new QLineEdit(container);
    this->searchInput_->setObjectName("TwitchBadgePickerSearch");
    this->searchInput_->setPlaceholderText("Search...");
    this->searchInput_->setClearButtonEnabled(true);
    QObject::connect(this->searchInput_, &QLineEdit::textChanged, this,
                     [this](const QString &text) {
                         this->searchQuery_ = text;
                         this->rebuildContent();
                         if (this->searchInput_ != nullptr)
                         {
                             this->searchInput_->setFocus(Qt::OtherFocusReason);
                             this->searchInput_->setCursorPosition(
                                 this->searchQuery_.size());
                         }
                     });
    this->searchRowWidget_ = new QWidget(container);
    auto *searchRow = new QHBoxLayout(this->searchRowWidget_);
    searchRow->setContentsMargins(0, scaledMetric(this->scale(), 4, 2), 0,
                                  scaledMetric(this->scale(), 4, 2));
    searchRow->addWidget(this->searchInput_);
    this->mainLayout_->addWidget(this->searchRowWidget_);

    // Scroll area
    this->scrollArea_ = new QScrollArea(container);
    this->scrollArea_->setObjectName("TwitchBadgePickerScrollArea");
    this->scrollArea_->setFrameShape(QFrame::NoFrame);
    this->scrollArea_->setWidgetResizable(true);
    this->scrollArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    this->scrollArea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    this->scrollArea_->viewport()->setAutoFillBackground(false);
    this->mainLayout_->addWidget(this->scrollArea_, 1);

    this->contentWidget_ = new QWidget();
    this->contentWidget_->setObjectName("TwitchBadgePickerDialogContent");
    this->contentWidget_->setMinimumWidth(0);
    this->contentWidget_->setSizePolicy(QSizePolicy::Ignored,
                                        QSizePolicy::Preferred);
    this->contentLayout_ = new QVBoxLayout(this->contentWidget_);
    this->contentLayout_->setContentsMargins(
        0, scaledMetric(this->scale(), 7, 4), 0,
        scaledMetric(this->scale(), 8, 4));
    this->contentLayout_->setSpacing(scaledMetric(this->scale(), 7, 4));
    this->scrollArea_->setWidget(this->contentWidget_);

    // The preview shows the badges of other providers too; they change when
    // one is picked here.
    this->signalHolder_.managedConnect(
        getApp()->getWindows()->badgesUpdated, [this](const QString &) {
            // The Bluzyrino tab shows what
            // the registry lists.
            if (this->view_ == View::Bluzyrino && !this->actionInFlight_)
            {
                this->rebuildContent();
                return;
            }
            this->updatePreview();
        });

    this->signalHolder_.managedConnect(
        BttvUsernameEffects::instance().effectsUpdated, [this] {
            if (this->view_ == View::BttvEffects && !this->actionInFlight_)
            {
                this->rebuildContent();
            }
        });

    this->refreshStyle();
    this->rebuildContent();
}

void TwitchBadgePickerDialog::showDialog(TwitchChannel *channel,
                                         QWidget *parent)
{
    if (!channel)
        return;

    for (auto it = activeDialogs_.begin(); it != activeDialogs_.end();)
    {
        if (it->isNull())
        {
            it = activeDialogs_.erase(it);
            continue;
        }
        if ((*it)->channel_ == channel)
        {
            (*it)->raise();
            (*it)->activateWindow();
            (*it)->loadBadges(true);
            return;
        }
        ++it;
    }

    auto *dialog = new TwitchBadgePickerDialog(channel, parent);
    activeDialogs_.push_back(dialog);

    QPoint center = QCursor::pos();
    if (parent && parent->window())
        center = parent->window()->geometry().center();

    dialog->show();
    const auto size = dialog->size();
    dialog->showAndMoveTo(center - QPoint(size.width() / 2, size.height() / 2),
                          widgets::BoundsChecking::DesiredPosition);
    dialog->raise();
    dialog->activateWindow();
    dialog->loadBadges(false);
}

void TwitchBadgePickerDialog::themeChangedEvent()
{
    DraggablePopup::themeChangedEvent();
    this->refreshStyle();
}

void TwitchBadgePickerDialog::scaleChangedEvent(float scale)
{
    DraggablePopup::scaleChangedEvent(scale);
    this->refreshStyle();
    this->applySizeConstraints();
    this->updatePreview();
    if (this->badgeGridColumns() != this->lastBadgeGridColumns_)
    {
        this->rebuildContent();
    }
}

int TwitchBadgePickerDialog::badgeGridColumns(int tileSize) const
{
    int availableWidth = 0;
    if (this->scrollArea_ != nullptr)
    {
        availableWidth = this->scrollArea_->viewport()->width();
    }

    if (availableWidth <= 0)
    {
        const float scale = this->scale();
        availableWidth =
            int(std::round(float(this->scaleIndependentWidth()) * scale)) -
            contentHorizontalMargin(scale) * 2;
    }

    return badgeGridColumnsForWidth(availableWidth, tileSize);
}

void TwitchBadgePickerDialog::resizeEvent(QResizeEvent *event)
{
    DraggablePopup::resizeEvent(event);

    const int minW = this->minimumWidth();
    const int minH = this->minimumHeight();
    if (this->width() < minW || this->height() < minH)
    {
        this->resize(std::max(this->width(), minW),
                     std::max(this->height(), minH));
    }

    if (this->badgeGridColumns() != this->lastBadgeGridColumns_)
    {
        this->rebuildContent();
    }

    if (this->scrollArea_ != nullptr)
    {
        this->scrollArea_->horizontalScrollBar()->setValue(0);
    }
}

void TwitchBadgePickerDialog::showEvent(QShowEvent *event)
{
    DraggablePopup::showEvent(event);
    if (!this->initialFetchDone_)
    {
        QTimer::singleShot(0, this, [this] {
            if (!this->initialFetchDone_)
                this->loadBadges(false);
        });
    }
}

void TwitchBadgePickerDialog::loadBadges(bool force)
{
    if (this->badgesLoading_ && !force)
        return;

    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
    {
        this->initialFetchDone_ = true;
        this->rebuildContent();
        return;
    }

    this->initialFetchDone_ = true;
    this->badgesLoading_ = true;
    this->setStatus("Loading badges...");
    this->rebuildContent();

    QPointer<TwitchBadgePickerDialog> self = this;
    const auto channelLogin = this->channel_->getName();

    TwitchGql::getChatSettingsBadges(
        channelLogin, token,
        [self](GqlChatSettingsBadges badges) {
            if (!self)
                return;
            self->badgesLoading_ = false;
            self->badgesLoaded_ = true;
            self->badges_ = std::move(badges);
            self->setStatus({});
            self->rebuildContent();
        },
        [self](const QString &error) {
            if (!self)
                return;
            self->badgesLoading_ = false;
            self->setStatus(
                MoltorinoAuth::normalizeAuthError("loading badges", error),
                true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::rebuildContent()
{
    this->clearContent();

    this->statusLabel_ = new QLabel(this->contentWidget_);
    this->statusLabel_->setObjectName("TwitchBadgePickerStatus");
    this->statusLabel_->setWordWrap(true);
    this->statusLabel_->setAlignment(Qt::AlignCenter);
    this->statusLabel_->hide();
    this->contentLayout_->addWidget(this->statusLabel_);
    this->setStatus(this->statusText_, this->statusIsError_);

    if (this->badgesLoading_ && this->view_ != View::Color &&
        this->view_ != View::Bttv && this->view_ != View::BttvEffects &&
        this->view_ != View::Moltorino && this->view_ != View::Solrino &&
        this->view_ != View::Chatlee && this->view_ != View::JilChat &&
        this->view_ != View::Bluzyrino && this->view_ != View::DankChat &&
        this->view_ != View::BadgeHQ && this->view_ != View::SevenOverlay &&
        this->view_ != View::Wydios && this->view_ != View::SevenTvBadges &&
        this->view_ != View::SevenTvPaints && this->view_ != View::Order &&
        this->view_ != View::JiltvPaints && this->view_ != View::JiltvBadges &&
        this->view_ != View::JiltvFrames && this->view_ != View::JiltvFonts)
    {
        this->setStatus("Loading badges...");
        this->contentLayout_->addStretch(1);
        return;
    }

    if (this->view_ == View::GlobalBadges)
    {
        this->rebuildGlobalBadges();
    }
    else if (this->view_ == View::ChannelBadges)
    {
        this->rebuildChannelBadges();
    }
    else if (this->view_ == View::EventBadges)
    {
        this->rebuildEventBadges();
    }
    else if (this->view_ == View::Moltorino)
    {
        this->rebuildMoltorinoBadges();
    }
    else if (this->view_ == View::Solrino)
    {
        this->rebuildSolrinoBadges();
    }
    else if (this->view_ == View::Chatlee)
    {
        this->rebuildChatleeBadges();
    }
    else if (this->view_ == View::JilChat)
    {
        this->rebuildJilChatBadges();
    }
    else if (this->view_ == View::DankChat)
    {
        this->rebuildDankChat();
    }
    else if (this->view_ == View::BadgeHQ)
    {
        this->rebuildBadgeHQBadges();
    }
    else if (this->view_ == View::SevenOverlay)
    {
        this->rebuildSevenOverlayBadges();
    }
    else if (this->view_ == View::Wydios)
    {
        this->rebuildWydiosBadges();
    }
    else if (this->view_ == View::Bluzyrino)
    {
        this->rebuildBluzyrinoBadges();
    }
    else if (this->view_ == View::Bttv || this->view_ == View::BttvEffects)
    {
        this->rebuildBttv();
    }
    else if (this->view_ == View::SevenTvBadges ||
             this->view_ == View::SevenTvPaints)
    {
        this->rebuildSevenTv();
    }
    else if (this->view_ == View::JiltvPaints ||
             this->view_ == View::JiltvBadges ||
             this->view_ == View::JiltvFrames ||
             this->view_ == View::JiltvFonts)
    {
        this->rebuildJiltv();
    }
    else if (this->view_ == View::Order)
    {
        this->rebuildOrder();
    }
    else
    {
        this->rebuildColors();
    }

    this->contentLayout_->addStretch(1);
    this->lastBadgeGridColumns_ = this->badgeGridColumns();
    this->applySizeConstraints();
    this->updatePreview();

    if (this->scrollArea_ != nullptr)
    {
        this->scrollArea_->horizontalScrollBar()->setValue(0);
    }
}

void TwitchBadgePickerDialog::rebuildGlobalBadges()
{
    const auto &available = this->badges_.availableGlobal;
    const auto &selected = this->badges_.selectedGlobalBadge;
    const auto needle = this->searchQuery_.trimmed();

    if (available.isEmpty())
    {
        if (!(this->statusIsError_ && !this->statusText_.isEmpty()))
            this->setStatus("No global badges available.");
        return;
    }

    int badgeCount = 0;
    for (const auto &badge : available)
    {
        if (badgeMatchesSearch(badge, needle))
        {
            ++badgeCount;
        }
    }

    const auto labelText =
        badgeCount > 0 ? QStringLiteral("Your Badges (%1)").arg(badgeCount)
                       : QStringLiteral("Your Badges");
    auto *label = new QLabel(labelText, this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();

    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip(QStringLiteral("No Twitch badge"));
        noBadgeTile->setEnabled(!this->actionInFlight_);
        if (selected.setID.isEmpty())
            noBadgeTile->setSelected(true);
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
            this->deselectGlobal();
        });
        grid->addWidget(noBadgeTile, row, col);
        col = 1;
    }

    int shown = 0;
    for (const auto &badge : available)
    {
        if (!badgeMatchesSearch(badge, needle))
        {
            continue;
        }

        auto *tile = new BadgeTileButton(badge, gridWidget);
        tile->setEnabled(!this->actionInFlight_);

        if (!selected.setID.isEmpty() && badge.setID == selected.setID &&
            badge.version == selected.version)
            tile->setSelected(true);

        QObject::connect(tile, &QPushButton::clicked, this, [this, badge] {
            this->selectGlobal(badge);
        });
        grid->addWidget(tile, row, col);
        ++shown;
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    }

    if (shown == 0 && !needle.isEmpty())
    {
        if (!this->statusIsError_)
        {
            this->setStatus({});
        }
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("No matching badges."), this->contentWidget_));
        return;
    }

    if (!this->statusIsError_)
    {
        this->setStatus({});
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::rebuildChannelBadges()
{
    const auto &available = this->badges_.availableChannel;
    const auto &selected = this->badges_.selectedChannelBadge;
    const auto needle = this->searchQuery_.trimmed();
    const auto scale = this->scale();

    auto *toggleButton = new BadgePickerToggleSwitch(this->contentWidget_);
    toggleButton->setChecked(this->badges_.useCustomChannelBadge);
    toggleButton->setEnabled(!this->actionInFlight_);
    toggleButton->updateMetrics(scale);

    QObject::connect(
        toggleButton, &QPushButton::clicked, this, [this](bool checked) {
            if (checked)
            {
                if (!this->badges_.selectedChannelBadge.setID.isEmpty())
                {
                    this->selectChannel(this->badges_.selectedChannelBadge);
                }
                else
                {
                    this->badges_.useCustomChannelBadge = true;
                    this->rebuildContent();
                }
            }
            else
            {
                this->deselectChannel();
            }
        });

    this->contentLayout_->addWidget(
        makeSettingRow("Use Custom Badge for This Channel", toggleButton,
                       this->contentWidget_, scale));

    if (this->badges_.subscriptionTier >= 2000)
    {
        auto *flairButton = new BadgePickerToggleSwitch(this->contentWidget_);
        flairButton->setChecked(!this->badges_.isBadgeModifierHidden);
        flairButton->setEnabled(!this->actionInFlight_);
        flairButton->updateMetrics(scale);

        QObject::connect(flairButton, &QPushButton::clicked, this,
                         [this](bool checked) {
                             this->setFlairHidden(!checked);
                         });

        this->contentLayout_->addWidget(
            makeSettingRow("Badge Flair for Tier 2 and 3 Subscriptions",
                           flairButton, this->contentWidget_, scale));
    }

    if (hasLeadModeratorChoice(this->badges_))
    {
        auto *leadModButton = new BadgePickerToggleSwitch(this->contentWidget_);
        leadModButton->setChecked(usesLeadModeratorBadge(this->badges_));
        leadModButton->setEnabled(!this->actionInFlight_);
        leadModButton->updateMetrics(scale);

        QObject::connect(leadModButton, &QPushButton::clicked, this,
                         [this](bool checked) {
                             const auto *badge = findAuthorityBadge(
                                 this->badges_.authorityBadges,
                                 checked ? QStringLiteral("lead_moderator")
                                         : QStringLiteral("moderator"));
                             if (badge == nullptr)
                             {
                                 return;
                             }
                             this->selectRole(*badge);
                         });

        this->contentLayout_->addWidget(
            makeSettingRow("Lead Moderator Badge", leadModButton,
                           this->contentWidget_, scale));
    }

    if (available.isEmpty())
    {
        if (!(this->statusIsError_ && !this->statusText_.isEmpty()))
            this->setStatus("No channel-specific badges available.");
        return;
    }

    auto *label = new QLabel(
        QStringLiteral("Badges for #%1").arg(this->channel_->getName()),
        this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();

    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    int shown = 0;
    for (const auto &badge : available)
    {
        if (!badgeMatchesSearch(badge, needle))
        {
            continue;
        }

        auto *tile = new BadgeTileButton(badge, gridWidget);
        tile->setEnabled(!this->actionInFlight_ &&
                         this->badges_.useCustomChannelBadge);

        if (!selected.setID.isEmpty() && badge.setID == selected.setID &&
            badge.version == selected.version &&
            this->badges_.useCustomChannelBadge)
            tile->setSelected(true);

        QObject::connect(tile, &QPushButton::clicked, this, [this, badge] {
            this->selectChannel(badge);
        });
        grid->addWidget(tile, row, col);
        ++shown;
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    }

    if (shown == 0)
    {
        if (needle.isEmpty())
        {
            this->setStatus("No channel-specific badges available.");
        }
        else
        {
            if (!this->statusIsError_)
            {
                this->setStatus({});
            }
            this->contentLayout_->addWidget(makeEmptyListLabel(
                QStringLiteral("No matching badges."), this->contentWidget_));
        }
        return;
    }

    if (!this->statusIsError_)
    {
        this->setStatus({});
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::loadEventBadges(bool force)
{
    if (this->eventBadgesLoading_)
        return;

    // cache de 10 minutos
    if (!force && this->eventBadgesLoaded_ &&
        this->eventBadgesCacheTime_.secsTo(QDateTime::currentDateTimeUtc()) <
            600)
        return;

    this->eventBadgesLoading_ = true;
    this->rebuildContent();

    QPointer<TwitchBadgePickerDialog> self = this;

    NetworkRequest("https://api.catquery.com/eventBadges")
        .onSuccess([self](const NetworkResult &result) {
            if (!self)
                return;
            self->eventBadgesLoading_ = false;
            self->eventBadgesLoaded_ = true;
            self->eventBadgesCacheTime_ = QDateTime::currentDateTimeUtc();
            self->eventBadgesCache_.clear();

            const auto arr =
                result.parseJsonValue().toObject().value("badges").toArray();
            for (const auto &val : arr)
            {
                const auto obj = val.toObject();
                EventBadge b;
                b.id = obj.value("id").toString();
                b.name = obj.value("name").toString();
                b.imageUrl = obj.value("imageUrl").toString();
                b.streamDatabaseUrl = obj.value("streamdatabaseUrl").toString();
                b.startAt = QDateTime::fromString(
                    obj.value("startAt").toString(), Qt::ISODate);
                b.endAt = QDateTime::fromString(obj.value("endAt").toString(),
                                                Qt::ISODate);
                if (!obj.value("free").isNull())
                    b.free = obj.value("free").toBool();
                self->eventBadgesCache_.push_back(b);
            }
            self->setStatus({});
            self->rebuildContent();
        })
        .onError([self](const NetworkResult &) {
            if (!self)
                return;
            self->eventBadgesLoading_ = false;
            self->setStatus("Failed to load event badges.", true);
            self->rebuildContent();
        })
        .execute();
}

void TwitchBadgePickerDialog::rebuildEventBadges()
{
    if (this->eventBadgesLoading_)
    {
        this->setStatus("Loading event badges...");
        return;
    }

    if (!this->eventBadgesLoaded_)
    {
        this->setStatus("No data loaded.");
        return;
    }

    const auto now = QDateTime::currentDateTimeUtc();
    const auto needle = this->searchQuery_.trimmed();

    // set de IDs que o usuário já tem
    QSet<QString> ownedIds;
    for (const auto &b : this->badges_.availableGlobal)
        ownedIds.insert(b.setID);

    QVector<EventBadge> missing, comingSoon;
    for (const auto &b : this->eventBadgesCache_)
    {
        if (!needle.isEmpty() &&
            !b.name.contains(needle, Qt::CaseInsensitive) &&
            !b.id.contains(needle, Qt::CaseInsensitive))
            continue;

        if (b.startAt > now)
            comingSoon.push_back(b);
        else if (b.endAt > now && !ownedIds.contains(b.id))
            missing.push_back(b);
    }

    // The one that ends next first; coming ones by start, then end
    std::ranges::stable_sort(missing, {}, &EventBadge::endAt);
    std::ranges::stable_sort(comingSoon, [](const auto &a, const auto &b) {
        return std::tie(a.startAt, a.endAt) < std::tie(b.startAt, b.endAt);
    });

    auto makeTile = [&](const EventBadge &badge, bool showPriceLabel,
                        QWidget *parent) -> QWidget * {
        GqlBadge gql;
        gql.setID = badge.id;
        gql.title = badge.name;
        gql.image2x = badge.imageUrl;
        BadgeTileButton *tile = nullptr;

        // tooltip com info da badge
        QString tip = badge.name;
        if (badge.endAt.isValid())
            tip += QStringLiteral("\nEnds: %1")
                       .arg(badge.endAt.toLocalTime().toString(
                           "MMM d, yyyy hh:mm"));
        if (badge.startAt.isValid() && badge.startAt > now)
            tip += QStringLiteral("\nStarts: %1")
                       .arg(badge.startAt.toLocalTime().toString(
                           "MMM d, yyyy hh:mm"));
        if (badge.free.has_value())
            tip += badge.free.value() ? "\nFree" : "\nPaid";
        if (!showPriceLabel)
        {
            tile = new BadgeTileButton(gql, parent);
            tile->setToolTip(tip);
            if (!badge.streamDatabaseUrl.isEmpty())
            {
                const auto url = badge.streamDatabaseUrl;
                QObject::connect(tile, &QPushButton::clicked, this, [url] {
                    openWebUrl(QUrl(url));
                });
            }
            return tile;
        }

        auto *cell = new QWidget(parent);
        auto *layout = new QVBoxLayout(cell);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(2);

        tile = new BadgeTileButton(gql, cell);
        tile->setToolTip(tip);
        if (!badge.streamDatabaseUrl.isEmpty())
        {
            const auto url = badge.streamDatabaseUrl;
            QObject::connect(tile, &QPushButton::clicked, this, [url] {
                openWebUrl(QUrl(url));
            });
        }
        layout->addWidget(tile, 0, Qt::AlignHCenter);

        auto *priceLabel = new QLabel(cell);
        priceLabel->setObjectName("TwitchBadgePickerEventBadgePrice");
        priceLabel->setAlignment(Qt::AlignHCenter);
        priceLabel->setText(badge.free.has_value()
                                ? (badge.free.value() ? "Free" : "Paid")
                                : QString());
        priceLabel->setFixedHeight(
            scaledMetric(this->scale(), /*base*/ 14, /*minimum*/ 10));
        layout->addWidget(priceLabel);

        return cell;
    };

    const int gridColumns = this->badgeGridColumns();

    auto makeGrid = [&](const QVector<EventBadge> &badges,
                        bool showPriceLabel) {
        auto *gridWidget = new QWidget(this->contentWidget_);
        auto *grid = new QGridLayout(gridWidget);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(BADGE_GRID_SPACING);
        int row = 0;
        int col = 0;
        for (const auto &badge : badges)
        {
            auto *tile = makeTile(badge, showPriceLabel, gridWidget);
            grid->addWidget(tile, row, col);
            if (++col >= gridColumns)
            {
                col = 0;
                ++row;
            }
        }
        this->contentLayout_->addWidget(gridWidget);
    };

    if (!missing.isEmpty())
    {
        auto *label =
            new QLabel("Missing (Available Now)", this->contentWidget_);
        label->setObjectName("TwitchBadgePickerSectionLabel");
        this->contentLayout_->addWidget(label);
        makeGrid(missing, true);
    }

    if (!comingSoon.isEmpty())
    {
        auto *label = new QLabel("Coming Soon", this->contentWidget_);
        label->setObjectName("TwitchBadgePickerSectionLabel");
        this->contentLayout_->addWidget(label);
        makeGrid(comingSoon, true);
    }

    if (missing.isEmpty() && comingSoon.isEmpty())
    {
        if (needle.isEmpty())
            this->setStatus("You already have all available event badges!");
        else
            this->setStatus("No event badges match your search.");
    }
    else if (!this->statusIsError_)
    {
        this->setStatus({});
    }
}

void TwitchBadgePickerDialog::switchView(View view)
{
    this->view_ = view;
    this->globalTabButton_->setChecked(view == View::GlobalBadges);
    this->channelTabButton_->setChecked(view == View::ChannelBadges);
    this->eventTabButton_->setChecked(view == View::EventBadges);
    this->colorTabButton_->setChecked(view == View::Color);
    this->orderTabButton_->setChecked(view == View::Order);
    this->bttvTabButton_->setChecked(view == View::Bttv);
    this->bttvEffectTabButton_->setChecked(view == View::BttvEffects);
    this->moltorinoTabButton_->setChecked(view == View::Moltorino);
    this->solrinoTabButton_->setChecked(view == View::Solrino);
    this->chatleeTabButton_->setChecked(view == View::Chatlee);
    this->jilChatTabButton_->setChecked(view == View::JilChat);
    this->bluzyrinoTabButton_->setChecked(view == View::Bluzyrino);
    this->dankChatTabButton_->setChecked(view == View::DankChat);
    this->badgeHQTabButton_->setChecked(view == View::BadgeHQ);
    this->sevenOverlayTabButton_->setChecked(view == View::SevenOverlay);
    this->wydiosTabButton_->setChecked(view == View::Wydios);
    this->sevenTvBadgeTabButton_->setChecked(view == View::SevenTvBadges);
    this->sevenTvPaintTabButton_->setChecked(view == View::SevenTvPaints);
    this->jiltvPaintTabButton_->setChecked(view == View::JiltvPaints);
    this->jiltvBadgeTabButton_->setChecked(view == View::JiltvBadges);
    this->jiltvFrameTabButton_->setChecked(view == View::JiltvFrames);
    this->jiltvFontTabButton_->setChecked(view == View::JiltvFonts);
    this->updateSearchVisibility();

    if (view == View::EventBadges)
    {
        this->loadEventBadges(false);
    }
    else if (view == View::Moltorino)
    {
        this->loadMoltorinoBadges(false);
    }
    else if (view == View::Solrino)
    {
        this->loadSolrinoBadges(false);
    }
    else if (view == View::Chatlee)
    {
        this->loadChatleeBadges(false);
    }
    else if (view == View::JilChat)
    {
        this->loadJilChatBadges(false);
    }
    else if (view == View::Bttv || view == View::BttvEffects)
    {
        this->loadBttv(false);
    }
    else if (view == View::DankChat)
    {
        this->loadDankChat(false);
    }
    else if (view == View::BadgeHQ)
    {
        this->loadBadgeHQBadges(false);
    }
    else if (view == View::SevenOverlay)
    {
        this->loadSevenOverlayBadges(false);
    }
    else if (view == View::Wydios)
    {
        this->loadWydiosBadges(false);
    }
    else if (view == View::SevenTvBadges || view == View::SevenTvPaints)
    {
        this->loadSevenTv(false);
    }
    else if (view == View::JiltvPaints || view == View::JiltvBadges ||
             view == View::JiltvFrames || view == View::JiltvFonts)
    {
        this->loadJiltv(false);
    }

    this->rebuildContent();
}

void TwitchBadgePickerDialog::updateSearchVisibility()
{
    if (this->searchRowWidget_ != nullptr)
    {
        this->searchRowWidget_->setVisible(
            this->view_ != View::Color && this->view_ != View::Bttv &&
            this->view_ != View::DankChat && this->view_ != View::Order);
    }
}

void TwitchBadgePickerDialog::rebuildOrder()
{
    const auto scale = this->scale();

    auto *header = new QWidget(this->contentWidget_);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    auto *hint =
        new QLabel("Drag badges into place. Use the eye to hide one.", header);
    hint->setObjectName("TwitchBadgePickerSectionLabel");
    auto *reset = new QPushButton("Reset", header);
    reset->setObjectName("TwitchBadgePickerApplyButton");
    reset->setCursor(Qt::PointingHandCursor);
    reset->setToolTip("Restore the usual badge order and show every badge");
    reset->setEnabled(ownbadges::isCustomized());
    headerLayout->addWidget(hint, 1);
    headerLayout->addWidget(reset);
    this->contentLayout_->addWidget(header);

    QObject::connect(reset, &QPushButton::clicked, this, [this] {
        ownbadges::reset();
        this->rebuildContent();
    });

    // Twitch's badges as the user has them in this channel
    const auto entries = ownbadges::entries(
        this->channel_ != nullptr ? this->channel_->getName() : QString{});
    auto *list = new QListWidget(this->contentWidget_);
    list->setObjectName("TwitchBadgePickerOrderList");
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setDefaultDropAction(Qt::MoveAction);
    list->setDragDropOverwriteMode(false);
    list->setMouseTracking(true);
    auto *delegate = new BadgeOrderDelegate(list);
    delegate->uiScale = scale;
    list->setItemDelegate(delegate);

    for (const auto &entry : entries)
    {
        auto *item = new QListWidgetItem(entry.label, list);
        item->setData(ORDER_KEY_ROLE, entry.key);
        item->setData(ORDER_VISIBLE_ROLE, entry.visible);
        item->setToolTip(entry.visible ? "Visible in chat" : "Hidden in chat");
        item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled |
                       Qt::ItemIsDragEnabled);
        // kept in the list so its place is saved with the others
        item->setHidden(!entry.available);
    }
    // All rows without scrollbars of its own: the page scrolls, and long
    // names are cut off at the side instead of scrolling sideways
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    int rowsHeight = 0;
    for (int row = 0; row < list->count(); ++row)
    {
        if (!list->item(row)->isHidden())
        {
            rowsHeight += list->sizeHintForRow(row);
        }
    }
    list->setFixedHeight(rowsHeight + (2 * list->frameWidth()));
    this->contentLayout_->addWidget(list);

    // The list is what is saved: its rows in their order
    const auto saveRows = [list, reset] {
        std::vector<ownbadges::Entry> rows;
        rows.reserve(static_cast<size_t>(list->count()));
        for (int row = 0; row < list->count(); ++row)
        {
            const auto *item = list->item(row);
            rows.push_back({
                .key = item->data(ORDER_KEY_ROLE).toString(),
                .label = item->text(),
                .visible = item->data(ORDER_VISIBLE_ROLE).toBool(),
            });
        }
        ownbadges::save(rows);
        reset->setEnabled(true);
    };
    delegate->visibilityChanged = [saveRows](const QString &, bool) {
        saveRows();
    };
    QObject::connect(list->model(), &QAbstractItemModel::rowsMoved, list,
                     saveRows);

    auto *everyone = new QCheckBox("Use this order for everyone's badges",
                                   this->contentWidget_);
    everyone->setToolTip(
        "Sorts the badges of other users' messages like yours too. Hidden "
        "badges stay hidden only on your own messages.");
    everyone->setChecked(getSettings()->ownBadgeOrderForEveryone);
    QObject::connect(everyone, &QCheckBox::toggled, this, [](bool checked) {
        getSettings()->ownBadgeOrderForEveryone = checked;
        // the messages already there are sorted again
        getApp()->getWindows()->forceLayoutChannelViews();
    });
    this->contentLayout_->addWidget(everyone);

    auto *note = new QLabel(
        "This only changes how you see the badges, others still see them in "
        "their usual order.",
        this->contentWidget_);
    note->setWordWrap(true);
    this->contentLayout_->addWidget(note);
}

void TwitchBadgePickerDialog::rebuildColors()
{
    const auto user = getApp()->getAccounts()->twitch.getCurrent();
    if (user->isAnon())
    {
        this->setStatus("You must be logged in to change your color.", true);
        return;
    }

    const auto currentColor = user->color();
    const auto currentHex = currentColor.isValid()
                                ? currentColor.name(QColor::HexRgb).toUpper()
                                : QString{};
    const auto selectedPreset = helixColorNameFromDisplayHex(currentHex);

    auto *label = new QLabel("Twitch color", this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");

    const int gridColumns = this->badgeGridColumns();

    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    for (const auto &name : VALID_HELIX_COLORS)
    {
        const auto hex = helixColorDisplayHex(name);
        if (hex.isEmpty())
        {
            continue;
        }

        auto *tile = new ColorTileButton(
            QColor(hex), formatHelixColorLabel(name), gridWidget);
        tile->setEnabled(!this->actionInFlight_);
        if (selectedPreset && *selectedPreset == name)
        {
            tile->setSelected(true);
        }

        QObject::connect(tile, &QPushButton::clicked, this, [this, name] {
            this->selectColor(name);
        });

        grid->addWidget(tile, row, col);
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    }

    auto *customRow = new QWidget(this->contentWidget_);
    customRow->setObjectName("TwitchBadgePickerCustomColorRow");
    auto *customLayout = new QHBoxLayout(customRow);
    customLayout->setContentsMargins(0, 0, 0, 0);
    customLayout->setSpacing(scaledMetric(this->scale(), 6, 4));

    const int controlHeight = scaledMetric(this->scale(), 28, 22);
    const auto scale = this->scale();

    auto *hexInput = new QLineEdit(customRow);
    hexInput->setObjectName("TwitchBadgePickerHexInput");
    hexInput->setPlaceholderText("#RRGGBB");
    hexInput->setToolTip("A color of your own needs Twitch Turbo or Prime. "
                         "The colors beneath work for everyone.");
    hexInput->setFixedWidth(scaledMetric(this->scale(), 96, 72));
    hexInput->setMaxLength(7);
    hexInput->setFixedHeight(controlHeight);
    hexInput->setFont(
        getApp()->getFonts()->getFont(FontStyle::ChatMediumMono, scale));
    hexInput->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("^#?[0-9A-Fa-f]{0,6}$")), hexInput));
    if (!selectedPreset && !currentHex.isEmpty())
    {
        hexInput->setText(currentHex);
    }

    QColor swatchColor(QStringLiteral("#808080"));
    if (!selectedPreset && !currentHex.isEmpty())
    {
        swatchColor = QColor(currentHex);
    }

    auto *colorButton = new ColorButton(swatchColor, customRow);
    colorButton->setFixedSize(controlHeight, controlHeight);
    // only shows the color: it is chosen in the field beneath
    colorButton->setEnabled(false);

    auto updatePreview = [colorButton, hexInput] {
        const auto text = normalizeCustomHexInput(hexInput->text());
        if (isValidCustomHexColor(text))
        {
            colorButton->setColor(QColor(text));
        }
        else
        {
            colorButton->setColor(QColor(0, 0, 0, 0));
        }
    };
    updatePreview();

    auto *applyButton = new QPushButton("Apply", customRow);
    applyButton->setObjectName("TwitchBadgePickerApplyButton");
    applyButton->setCursor(Qt::PointingHandCursor);
    applyButton->setFixedHeight(controlHeight);
    applyButton->setFont(
        getApp()->getFonts()->getFont(FontStyle::UiMedium, scale));

    auto updateApplyState = [this, applyButton, hexInput] {
        applyButton->setEnabled(
            !this->actionInFlight_ &&
            isValidCustomHexColor(normalizeCustomHexInput(hexInput->text())));
    };
    updateApplyState();

    auto *picker = new InlineColorPicker(this->contentWidget_);
    picker->setFixedHeight(scaledMetric(this->scale(), 190, 130));
    picker->setEnabled(!this->actionInFlight_);
    picker->setColor(swatchColor);
    picker->colorChanged = [hexInput](const QColor &color) {
        hexInput->setText(color.name(QColor::HexRgb).toUpper());
    };
    QObject::connect(
        hexInput, &QLineEdit::textChanged, customRow,
        [hexInput, picker, updatePreview, updateApplyState] {
            const auto raw = hexInput->text();
            const auto normalized = normalizeCustomHexInput(raw);
            // a color that was typed moves the picker; one that comes from
            // the picker doesn't, or it would jump while being dragged
            if (!picker->dragging() && isValidCustomHexColor(normalized))
            {
                picker->setColor(QColor(normalized));
            }
            if (normalized != raw)
            {
                const auto cursor = hexInput->cursorPosition();
                const auto addedPrefix =
                    !raw.startsWith('#') && normalized.startsWith('#');
                hexInput->blockSignals(true);
                hexInput->setText(normalized);
                hexInput->setCursorPosition(cursor + (addedPrefix ? 1 : 0));
                hexInput->blockSignals(false);
            }
            updatePreview();
            updateApplyState();
        });
    QObject::connect(
        applyButton, &QPushButton::clicked, this, [this, hexInput] {
            const auto text = normalizeCustomHexInput(hexInput->text());
            if (!isValidCustomHexColor(text))
            {
                this->setStatus("Enter a valid hex color (#RRGGBB).", true);
                this->rebuildContent();
                return;
            }
            this->selectColor(text);
        });

    customLayout->addWidget(label, 1);
    customLayout->addWidget(colorButton, 0, Qt::AlignVCenter);
    customLayout->addWidget(hexInput, 0);
    customLayout->addWidget(applyButton, 0, Qt::AlignVCenter);
    this->contentLayout_->addWidget(customRow);
    this->contentLayout_->addWidget(picker);
    // the colors everyone can use
    this->contentLayout_->addWidget(gridWidget);

    if (!selectedPreset && !currentHex.isEmpty() && !this->statusIsError_)
    {
        this->setStatus({});
    }
}

void TwitchBadgePickerDialog::selectColor(const QString &color)
{
    const auto user = getApp()->getAccounts()->twitch.getCurrent();
    if (user->isAnon())
    {
        this->setStatus("You must be logged in to change your color.", true);
        this->rebuildContent();
        return;
    }

    auto colorString = color.trimmed();
    if (colorString.isEmpty())
    {
        return;
    }

    cleanHelixColorName(colorString);

    this->actionInFlight_ = true;
    this->rebuildContent();

    QPointer<TwitchBadgePickerDialog> self = this;
    getHelix()->updateUserChatColor(
        user->getUserId(), colorString,
        [self, colorString, user, channel{this->channel_}] {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->setStatus({});

            if (colorString.startsWith('#'))
            {
                user->setColor(QColor(colorString));
            }
            else
            {
                const auto hex = helixColorDisplayHex(colorString);
                if (!hex.isEmpty())
                {
                    user->setColor(QColor(hex));
                }
            }

            channel->addSystemMessage(
                QStringLiteral("Your color has been changed to %1.")
                    .arg(colorString));
            self->rebuildContent();
        },
        [self, colorString](auto error, auto message) {
            if (!self)
                return;
            self->actionInFlight_ = false;

            QString errorMessage =
                QStringLiteral("Failed to change color to %1 - ")
                    .arg(colorString);

            switch (error)
            {
                case HelixUpdateUserChatColorError::UserMissingScope: {
                    errorMessage +=
                        "Missing required scope. Re-login with your "
                        "account and try again.";
                }
                break;

                case HelixUpdateUserChatColorError::InvalidColor: {
                    errorMessage +=
                        QStringLiteral("Color must be one of Twitch's "
                                       "supported colors (%1) or a "
                                       "hex code (#000000) if you "
                                       "have Turbo or Prime.")
                            .arg(VALID_HELIX_COLORS.join(", "));
                }
                break;

                case HelixUpdateUserChatColorError::Forwarded: {
                    errorMessage += message + ".";
                }
                break;

                case HelixUpdateUserChatColorError::Unknown:
                default: {
                    errorMessage += "An unknown error has occurred.";
                }
                break;
            }

            self->setStatus(errorMessage, true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::clearContent()
{
    // Its tile is about to go away.
    if (auto &tooltip = tileTooltip(); !tooltip.isNull())
    {
        tooltip->hide();
    }
    this->statusLabel_ = nullptr;
    while (auto *item = this->contentLayout_->takeAt(0))
    {
        if (auto *widget = item->widget())
        {
            widget->hide();
            widget->setParent(nullptr);
            widget->deleteLater();
        }
        delete item;
    }
}

void TwitchBadgePickerDialog::setStatus(const QString &text, bool error)
{
    this->statusText_ = text;
    this->statusIsError_ = error;
    if (!this->statusLabel_)
        return;
    this->statusLabel_->setText(text);
    this->statusLabel_->setVisible(!text.isEmpty());
    auto muted = this->theme->window.text;
    muted.setAlpha(150);
    const auto color =
        error ? QStringLiteral("#ff9e9e") : muted.name(QColor::HexArgb);
    this->statusLabel_->setStyleSheet(QStringLiteral("color: %1;").arg(color));
}

void TwitchBadgePickerDialog::applyPreviewDialogWidth(int contentPixelWidth)
{
    const auto scale = this->scale();
    const int chrome = contentHorizontalChrome(scale);
    // Wide enough for the preview and for every tab label
    int targetPixelWidth =
        std::max({int(DEFAULT_DIALOG_SIZE.width() * scale),
                  contentPixelWidth + chrome, this->tabRowsWidth()});

    if (const auto *screen = QGuiApplication::primaryScreen())
    {
        const int maxWidth = screen->availableGeometry().width() * 9 / 10;
        targetPixelWidth = std::min(targetPixelWidth, maxWidth);
    }

    const int scaleIndependentWidth =
        std::max(this->scaleIndependentWidth(),
                 std::max(DEFAULT_DIALOG_SIZE.width(),
                          int(std::ceil(float(targetPixelWidth) / scale))));

    if (this->scaleIndependentWidth() != scaleIndependentWidth)
    {
        this->setScaleIndependentWidth(scaleIndependentWidth);
    }

    this->applySizeConstraints();
}

void TwitchBadgePickerDialog::updatePreview()
{
    if (this->previewView_ == nullptr || this->previewWidget_ == nullptr)
    {
        return;
    }

    const auto user = getApp()->getAccounts()->twitch.getCurrent();
    const bool showPreview = user && !user->isAnon();
    this->previewWidget_->setVisible(showPreview);

    if (!showPreview)
    {
        this->previewView_->clearMessage();
        return;
    }

    const auto message = this->buildPreviewMessage();
    const int contentWidth = measureMessageContentWidth(
        message, this->scale(), float(this->devicePixelRatioF()));
    // Room for the profile picture next to the message
    const int avatarWidth =
        this->previewAvatar_ == nullptr
            ? 0
            : this->previewAvatar_->width() + scaledMetric(this->scale(), 6, 3);
    this->applyPreviewDialogWidth(contentWidth + avatarWidth);
    this->previewView_->setWidth(contentWidth);
    if (this->previewAvatar_ != nullptr)
    {
        this->previewAvatar_->update();
    }
    this->previewView_->setFullMessage(message);
}

MessagePtr TwitchBadgePickerDialog::buildPreviewMessage() const
{
    if (this->channel_ == nullptr)
    {
        return nullptr;
    }

    const auto user = getApp()->getAccounts()->twitch.getCurrent();
    if (user->isAnon())
    {
        return nullptr;
    }

    const QString userId = user->getUserId();
    const QString loginName = user->getUserName();
    const QString displayName =
        resolveSelfDisplayName(userId, loginName, this->channel_);
    const QColor userColor = user->color();
    const std::optional<QColor> color =
        userColor.isValid() ? std::optional(userColor) : std::nullopt;

    return MessageBuilder::makeSelfBadgePreviewMessage(
        this->channel_, userId, loginName, displayName, color,
        collectPreviewBadges(this->badges_, this->channel_, userId),
        toBadgePreviewFallbacks(gqlBadgeLookup(this->badges_)));
}

void TwitchBadgePickerDialog::selectGlobal(const GqlBadge &badge)
{
    if (badge.setID.isEmpty())
    {
        this->deselectGlobal();
        return;
    }

    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
        return;

    const auto previous = this->badges_.selectedGlobalBadge;
    this->badges_.selectedGlobalBadge = badge;
    this->actionInFlight_ = true;
    this->rebuildContent();
    this->updatePreview();

    QPointer<TwitchBadgePickerDialog> self = this;
    TwitchGql::selectGlobalBadge(
        badge.setID, badge.version, token,
        [self, badge] {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.selectedGlobalBadge = badge;
            self->channel_->addSystemMessage(
                QStringLiteral("Global badge set to: %1").arg(badge.title));
            self->rebuildContent();
        },
        [self, previous](const QString &error) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.selectedGlobalBadge = previous;
            self->setStatus(
                MoltorinoAuth::normalizeAuthError("selecting badge", error),
                true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::deselectGlobal()
{
    if (this->badges_.selectedGlobalBadge.setID.isEmpty())
        return;

    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
        return;

    const auto previous = this->badges_.selectedGlobalBadge;
    this->badges_.selectedGlobalBadge = {};
    this->actionInFlight_ = true;
    this->rebuildContent();
    this->updatePreview();

    QPointer<TwitchBadgePickerDialog> self = this;
    TwitchGql::deselectGlobalBadge(
        token,
        [self] {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.selectedGlobalBadge = {};
            self->channel_->addSystemMessage(
                QStringLiteral("Global badge cleared."));
            self->rebuildContent();
        },
        [self, previous](const QString &error) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.selectedGlobalBadge = previous;
            self->setStatus(
                MoltorinoAuth::normalizeAuthError("deselecting badge", error),
                true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::selectChannel(const GqlBadge &badge)
{
    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
        return;

    this->badges_.selectedChannelBadge = badge;
    this->badges_.useCustomChannelBadge = true;
    this->actionInFlight_ = true;
    this->rebuildContent();
    this->updatePreview();

    QPointer<TwitchBadgePickerDialog> self = this;
    const auto channelId = this->channel_->roomId();

    TwitchGql::selectChannelBadge(
        badge.setID, badge.version, channelId, token,
        [self, badge] {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.selectedChannelBadge = badge;
            self->badges_.useCustomChannelBadge = true;
            self->channel_->addSystemMessage(
                QStringLiteral("Channel badge set to: %1").arg(badge.title));
            self->rebuildContent();
        },
        [self](const QString &error) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->setStatus(
                MoltorinoAuth::normalizeAuthError("selecting badge", error),
                true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::selectRole(const GqlBadge &badge)
{
    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
        return;

    this->badges_.selectedAuthorityBadge = badge;
    this->actionInFlight_ = true;
    this->rebuildContent();
    this->updatePreview();

    QPointer<TwitchBadgePickerDialog> self = this;
    const auto channelId = this->channel_->roomId();

    TwitchGql::selectRoleBadge(
        badge.setID, badge.version, channelId, token,
        [self, badge] {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.selectedAuthorityBadge = badge;
            self->channel_->addSystemMessage(
                QStringLiteral("Role badge set to: %1").arg(badge.title));
            self->rebuildContent();
        },
        [self](const QString &error) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->setStatus(MoltorinoAuth::normalizeAuthError(
                                "selecting role badge", error),
                            true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::deselectChannel()
{
    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
        return;

    this->badges_.useCustomChannelBadge = false;
    this->actionInFlight_ = true;
    this->rebuildContent();
    this->updatePreview();

    QPointer<TwitchBadgePickerDialog> self = this;
    const auto channelId = this->channel_->roomId();

    TwitchGql::deselectChannelBadge(
        channelId, token,
        [self] {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.useCustomChannelBadge = false;
            self->channel_->addSystemMessage(
                QStringLiteral("Channel badge disabled."));
            self->rebuildContent();
        },
        [self](const QString &error) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->setStatus(
                MoltorinoAuth::normalizeAuthError("deselecting badge", error),
                true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::setFlairHidden(bool hidden)
{
    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
        return;

    this->badges_.isBadgeModifierHidden = hidden;
    this->actionInFlight_ = true;
    this->rebuildContent();
    this->updatePreview();

    QPointer<TwitchBadgePickerDialog> self = this;

    TwitchGql::setBadgeModifierHidden(
        hidden, token,
        [self](bool actual) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->badges_.isBadgeModifierHidden = actual;
            self->channel_->addSystemMessage(
                actual ? QStringLiteral("Badge flair hidden.")
                       : QStringLiteral("Badge flair shown."));
            self->rebuildContent();
        },
        [self](const QString &error) {
            if (!self)
                return;
            self->actionInFlight_ = false;
            self->setStatus(MoltorinoAuth::normalizeAuthError(
                                "updating badge flair", error),
                            true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::refreshStyle()
{
    auto *fonts = getApp()->getFonts();
    const auto rawScale = this->scale();
    const auto effectiveScale = rawScale;
    const int radius = modernstyle::controlRadius(rawScale);
    const int inputPaddingX = std::max(4, int(5 * effectiveScale));
    const int inputMinHeight = std::max(14, int(20 * effectiveScale));
    const int scrollbarWidth = std::max(3, int(4 * effectiveScale));
    const int scrollbarRadius = std::max(1, int(2 * effectiveScale));
    const int scrollbarMinHeight = std::max(12, int(16 * effectiveScale));

    this->headerTitleLabel_->setFont(
        fonts->getFont(FontStyle::UiMediumBold, rawScale * 1.2F));
    this->globalTabButton_->setFont(
        fonts->getFont(FontStyle::UiMedium, effectiveScale));
    this->channelTabButton_->setFont(
        fonts->getFont(FontStyle::UiMedium, effectiveScale));
    this->eventTabButton_->setFont(
        fonts->getFont(FontStyle::UiMedium, effectiveScale));
    this->colorTabButton_->setFont(
        fonts->getFont(FontStyle::UiMedium, effectiveScale));
    if (this->searchInput_ != nullptr)
    {
        this->searchInput_->setFont(
            fonts->getFont(FontStyle::UiMedium, effectiveScale));
    }
    const int customColorHeight = scaledMetric(effectiveScale, 28, 22);
    for (auto *hexInput : this->contentWidget_->findChildren<QLineEdit *>(
             "TwitchBadgePickerHexInput"))
    {
        hexInput->setFixedHeight(customColorHeight);
        hexInput->setFont(
            fonts->getFont(FontStyle::ChatMediumMono, effectiveScale));
    }
    for (auto *applyButton : this->contentWidget_->findChildren<QPushButton *>(
             "TwitchBadgePickerApplyButton"))
    {
        applyButton->setFixedHeight(customColorHeight);
        applyButton->setFont(
            fonts->getFont(FontStyle::UiMedium, effectiveScale));
    }
    for (auto *colorButton :
         this->contentWidget_->findChildren<ColorButton *>(QString()))
    {
        if (colorButton->parent() &&
            colorButton->parent()->objectName() ==
                QStringLiteral("TwitchBadgePickerCustomColorRow"))
        {
            colorButton->setFixedSize(customColorHeight, customColorHeight);
        }
    }

    const int rowPaddingX = scaledMetric(effectiveScale, 8, 4);
    const int rowPaddingY = scaledMetric(effectiveScale, 6, 3);
    const int rowSpacing = scaledMetric(effectiveScale, 8, 4);
    for (auto *row : this->contentWidget_->findChildren<QWidget *>(
             "TwitchBadgePickerSettingRow"))
    {
        if (auto *rowLayout = qobject_cast<QHBoxLayout *>(row->layout()))
        {
            rowLayout->setContentsMargins(rowPaddingX, rowPaddingY, rowPaddingX,
                                          rowPaddingY);
            rowLayout->setSpacing(rowSpacing);
        }
    }
    for (auto *label : this->contentWidget_->findChildren<QLabel *>(
             "TwitchBadgePickerSettingLabel"))
    {
        label->setFont(fonts->getFont(FontStyle::UiMedium, effectiveScale));
    }
    for (auto *button : this->contentWidget_->findChildren<QPushButton *>(
             "TwitchBadgePickerToggleSwitch"))
    {
        static_cast<BadgePickerToggleSwitch *>(button)->updateMetrics(rawScale);
    }

    const int hMargin = contentHorizontalMargin(rawScale);
    const int vMargin = std::max(3, int(5 * rawScale));
    this->headerWidget_->layout()->setContentsMargins(0, 0, 0, 0);
    this->mainLayout_->setContentsMargins(hMargin, vMargin, hMargin, vMargin);
    this->contentLayout_->setContentsMargins(
        0, scaledMetric(effectiveScale, 7, 4), 0,
        scaledMetric(effectiveScale, 8, 4));
    this->contentLayout_->setSpacing(scaledMetric(effectiveScale, 7, 4));
    if (auto *sep = this->findChild<QWidget *>(
            QStringLiteral("TwitchBadgePickerDialogSeparator")))
    {
        sep->setFixedHeight(scaledSeparatorHeight(rawScale));
    }

    const auto *theme = this->theme;
    auto textColor = theme->window.text;
    auto mutedColor = textColor;
    mutedColor.setAlpha(160);
    const auto bg = theme->window.background.name();
    const auto text = textColor.name(QColor::HexArgb);
    const auto border = theme->splits.header.border.name();
    const auto muted = mutedColor.name(QColor::HexArgb);
    const auto inputBg = theme->splits.input.background.name();
    const auto focusedBorder = theme->splits.header.focusedBorder.name();
    const auto hoverBg =
        theme->isLightTheme()
            ? theme->splits.input.background.darker(104).name()
            : theme->splits.input.background.lighter(108).name();

    this->closeButton_->setColor(textColor);

    auto style =
        QStringLiteral(R"(
        QWidget#TwitchBadgePickerDialogRoot {
            background: %1;
            color: %2;
        }
        QWidget#TwitchBadgePickerHeader {
            background: transparent;
        }
        QWidget#TwitchBadgePickerPreview {
            background: %5;
            border: 1px solid %3;
            border-radius: %6px;
            padding: 4px 6px;
        }
        QFrame#TwitchBadgePickerDialogSeparator,
        QWidget#TwitchBadgePickerDialogSeparator {
            background: %3;
        }
        QScrollArea#TwitchBadgePickerScrollArea {
            background: transparent;
            border: 0;
        }
        QWidget#TwitchBadgePickerDialogContent {
            background: transparent;
            color: %2;
        }
        QLabel#TwitchBadgePickerTitle {
            color: %2;
            font-weight: 700;
        }
        QLabel#TwitchBadgePickerSectionLabel {
            color: %2;
            font-weight: 600;
            padding-top: 4px;
        }
        QLabel#TwitchBadgePickerEventBadgePrice {
            color: %4;
            font-size: 10px;
            font-weight: 600;
        }
        QLabel#TwitchBadgePickerStatus,
        QLabel#TwitchBadgePickerEmpty {
            color: %4;
        }
        QScrollBar:vertical {
            width: %10px;
            background: transparent;
            margin: 0;
        }
        QScrollBar::handle:vertical {
            background: %3;
            min-height: %12px;
            border-radius: %11px;
        }
        QScrollBar::add-line:vertical,
        QScrollBar::sub-line:vertical,
        QScrollBar::add-page:vertical,
        QScrollBar::sub-page:vertical {
            background: transparent;
            height: 0;
        }
        QPushButton#TwitchBadgePickerTab {
            background: %5;
            color: %2;
            border: 1px solid %3;
            border-radius: %6px;
            padding: 3px 10px;
        }
        QPushButton#TwitchBadgePickerTab:checked {
            background: #9146ff;
            color: #ffffff;
            border-color: #9146ff;
        }
        QPushButton#TwitchBadgePickerTab:hover:!checked {
            background: %8;
            border-color: %7;
        }
        QLineEdit#TwitchBadgePickerSearch {
            background: %5;
            color: %2;
            border: 1px solid %3;
            border-radius: %6px;
            padding: 0 %9px;
            min-height: %13px;
        }
        QLineEdit#TwitchBadgePickerSearch:focus {
            border-color: %7;
        }
        QLineEdit#TwitchBadgePickerHexInput {
            background: %5;
            color: %2;
            border: 1px solid %3;
            border-radius: %6px;
            padding: 0 %9px;
            min-height: %13px;
        }
        QLineEdit#TwitchBadgePickerHexInput:focus {
            border-color: %7;
        }
        QPushButton#TwitchBadgePickerApplyButton {
            background: #9146ff;
            color: #ffffff;
            border: 1px solid #9146ff;
            border-radius: %6px;
            padding: 0 14px;
            min-height: %13px;
            font-weight: 600;
        }
        QPushButton#TwitchBadgePickerApplyButton:hover:enabled {
            background: #a970ff;
            border-color: #a970ff;
        }
        QPushButton#TwitchBadgePickerApplyButton:disabled {
            background: %5;
            color: %4;
            border-color: %3;
            font-weight: 400;
        }
        QWidget#TwitchBadgePickerCustomColorRow {
            background: transparent;
        }
        QWidget#TwitchBadgePickerSettingRow {
            background: %5;
            border: 1px solid %3;
            border-radius: %6px;
        }
        QLabel#TwitchBadgePickerSettingLabel {
            color: %2;
        }
    )")
            .arg(bg, text, border, muted, inputBg, QString::number(radius),
                 focusedBorder, hoverBg, QString::number(inputPaddingX),
                 QString::number(scrollbarWidth),
                 QString::number(scrollbarRadius),
                 QString::number(scrollbarMinHeight),
                 QString::number(inputMinHeight));
    if (modernstyle::enabled())
    {
        const auto colors = modernstyle::colors(*theme);
        style += QStringLiteral(R"(
        QPushButton#TwitchBadgePickerTab {
            background: %1; border-color: %1; padding: 4px 10px;
        }
        QPushButton#TwitchBadgePickerTab:hover:!checked {
            background: %2; border-color: %2;
        }
        QPushButton#TwitchBadgePickerTab:checked,
        QPushButton#TwitchBadgePickerApplyButton {
            background: %3; color: %4; border-color: %3;
        }
        QPushButton#TwitchBadgePickerApplyButton:hover:enabled {
            background: %3; border-color: %3;
        }
        QWidget#TwitchBadgePickerSettingRow {
            background: %1; border-color: %1;
        }
        QWidget#TwitchBadgePickerPreview {
            background: %5; border-color: %5;
        }
    )")
                     .arg(colors.surface.name(), colors.surfaceHover.name(),
                          colors.text.name(), colors.base.name(),
                          theme->messages.backgrounds.regular.name());
    }
    this->setStyleSheet(style);
}

int TwitchBadgePickerDialog::tabRowsWidth() const
{
    if (this->tabRows_ == nullptr)
    {
        return 0;
    }
    int widest = 0;
    for (int i = 0; i < this->tabRows_->count(); ++i)
    {
        const auto *row = this->tabRows_->itemAt(i)->layout();
        if (row == nullptr)
        {
            continue;
        }
        int width = 0;
        int buttons = 0;
        for (int j = 0; j < row->count(); ++j)
        {
            if (const auto *button = row->itemAt(j)->widget())
            {
                width += button->sizeHint().width();
                ++buttons;
            }
        }
        width += std::max(0, buttons - 1) * row->spacing();
        widest = std::max(widest, width);
    }
    const auto margins = this->mainLayout_->contentsMargins();
    return widest + margins.left() + margins.right();
}

void TwitchBadgePickerDialog::applySizeConstraints()
{
    const int requiredW =
        std::max(1, int(this->scaleIndependentWidth() * this->scale()));
    const int requiredH =
        std::max(1, int(this->scaleIndependentHeight() * this->scale()));

    const int minW = std::max(this->minimumWidth(), requiredW);
    const int minH = std::max(this->minimumHeight(), requiredH);

    this->setMinimumSize(minW, minH);
    this->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);

    if (this->width() < minW || this->height() < minH)
    {
        this->resize(std::max(this->width(), minW),
                     std::max(this->height(), minH));
    }
}

void TwitchBadgePickerDialog::loadMoltorinoBadges(bool force)
{
    if (this->moltorinoLoading_ || (this->moltorinoLoaded_ && !force))
    {
        return;
    }

    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
    {
        this->rebuildContent();
        return;
    }

    this->moltorinoLoading_ = true;
    this->setStatus("Loading Moltorino badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto fail = [self](const NetworkResult &result) {
        if (!self)
        {
            return;
        }
        self->moltorinoLoading_ = false;
        self->setStatus(QStringLiteral("Could not load Moltorino badges: %1")
                            .arg(result.formatError()),
                        true);
        self->rebuildContent();
    };

    // All badges first, then which ones the user owns and picked.
    NetworkRequest(QString::fromLatin1(MOLTORINO_BADGES_URL))
        .timeout(15000)
        .onSuccess([self, token, fail](const NetworkResult &list) {
            if (!self)
            {
                return;
            }
            const auto badges = list.parseJson().value("badges").toArray();

            NetworkRequest(QString::fromLatin1(MOLTORINO_PROFILE_URL))
                .header("Authorization", "OAuth " + token.toUtf8())
                .header("Accept", "application/json")
                .timeout(15000)
                .onSuccess([self, badges](const NetworkResult &result) {
                    if (!self)
                    {
                        return;
                    }
                    const auto root = result.parseJson();
                    auto profile = root.value("profile").toObject();
                    if (profile.isEmpty())
                    {
                        profile = root;
                    }

                    // Owned badges, as ids or objects with an id.
                    auto assigned = profile.value("assignedBadges").toArray();
                    if (assigned.isEmpty())
                    {
                        assigned = root.value("assignedBadges").toArray();
                    }
                    QSet<QString> owned;
                    for (const auto &value : std::as_const(assigned))
                    {
                        owned.insert(
                            value.isObject()
                                ? value.toObject().value("id").toString()
                                : value.toString());
                    }

                    self->moltorinoBadges_.clear();
                    for (const auto &value : badges)
                    {
                        const auto badge = value.toObject();
                        const auto id = badge.value("id").toString();
                        const auto images = badge.value("images").toObject();
                        if (id.isEmpty())
                        {
                            continue;
                        }
                        const bool isOwned = owned.contains(id);
                        // Unlisted badges only show up for people who own them.
                        if (!isOwned && !badge.value("listed").toBool(true))
                        {
                            continue;
                        }
                        self->moltorinoBadges_.push_back({
                            .badge =
                                {
                                    .id = id,
                                    .setID = id,
                                    .title =
                                        badge.value("tooltip").toString(id),
                                    .description =
                                        badge.value("description").toString(),
                                    .image1x = images.value("1x").toString(),
                                    .image2x = images.value("2x").toString(),
                                    .image4x = images.value("3x").toString(),
                                },
                            .owned = isOwned,
                        });
                    }
                    // Owned badges first, like in Moltorino.
                    std::ranges::stable_partition(self->moltorinoBadges_,
                                                  [](const auto &option) {
                                                      return option.owned;
                                                  });

                    self->moltorinoProfile_ = profile;
                    self->moltorinoSelected_ =
                        profile.value("selectedBadge").toString();
                    self->moltorinoLoading_ = false;
                    self->moltorinoLoaded_ = true;
                    self->setStatus({});
                    self->rebuildContent();
                })
                .onError(fail)
                .execute();
        })
        .onError(fail)
        .execute();
}

void TwitchBadgePickerDialog::rebuildMoltorinoBadges()
{
    if (this->moltorinoLoading_ || !this->moltorinoLoaded_)
    {
        return;
    }

    const auto needle = this->searchQuery_.trimmed();
    auto *label = new QLabel("Moltorino badge", this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip(QStringLiteral("No Moltorino badge"));
        noBadgeTile->setEnabled(!this->actionInFlight_);
        noBadgeTile->setSelected(this->moltorinoSelected_.isEmpty());
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
            this->selectMoltorino({});
        });
        grid->addWidget(noBadgeTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &option : std::as_const(this->moltorinoBadges_))
    {
        if (!badgeMatchesSearch(option.badge, needle))
        {
            continue;
        }

        auto *tile = new BadgeTileButton(option.badge, gridWidget);
        tile->setSelected(option.badge.id == this->moltorinoSelected_);
        if (option.owned)
        {
            tile->setEnabled(!this->actionInFlight_);
            QObject::connect(tile, &QPushButton::clicked, this,
                             [this, id = option.badge.id] {
                                 this->selectMoltorino(id);
                             });
        }
        else
        {
            // Not unlocked: shown dimmed for a preview, like in Moltorino.
            tile->setEnabled(false);
            tile->setToolTip(option.badge.title + QStringLiteral(" (locked)"));
            auto *dim = new QGraphicsOpacityEffect(tile);
            dim->setOpacity(0.35);
            tile->setGraphicsEffect(dim);
        }
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0 && !needle.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("No matching badges."), this->contentWidget_));
        return;
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::rebuildSolrinoBadges()
{
    if (this->solrinoLoading_ || !this->solrinoLoaded_)
    {
        return;
    }

    const auto needle = this->searchQuery_.trimmed();
    auto *label = new QLabel("Solrino badge", this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip(QStringLiteral("No Solrino badge"));
        noBadgeTile->setEnabled(!this->actionInFlight_);
        noBadgeTile->setSelected(this->solrinoSelected_.isEmpty());
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
            this->selectSolrino({});
        });
        grid->addWidget(noBadgeTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &option : std::as_const(this->solrinoBadges_))
    {
        if (!badgeMatchesSearch(option.badge, needle))
        {
            continue;
        }

        auto *tile = new BadgeTileButton(option.badge, gridWidget);
        tile->setSelected(option.badge.id == this->solrinoSelected_);
        if (option.owned)
        {
            tile->setEnabled(!this->actionInFlight_);
            QObject::connect(tile, &QPushButton::clicked, this,
                             [this, id = option.badge.id] {
                                 this->selectSolrino(id);
                             });
        }
        else
        {
            // Not unlocked: shown dimmed for a preview, like in Solrino.
            tile->setEnabled(false);
            tile->setToolTip(option.badge.title + QStringLiteral(" (locked)"));
            auto *dim = new QGraphicsOpacityEffect(tile);
            dim->setOpacity(0.35);
            tile->setGraphicsEffect(dim);
        }
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0 && !needle.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("No matching badges."), this->contentWidget_));
        return;
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::loadSolrinoBadges(bool force)
{
    if (this->solrinoLoading_ || (this->solrinoLoaded_ && !force))
    {
        return;
    }

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        this->setStatus(QStringLiteral("Log in with Twitch to pick a Solrino "
                                       "badge."),
                        true);
        this->rebuildContent();
        return;
    }

    this->solrinoLoading_ = true;
    this->setStatus("Loading Solrino badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto fail = [self](const NetworkResult &result) {
        if (!self)
        {
            return;
        }
        self->solrinoLoading_ = false;
        self->setStatus(QStringLiteral("Could not load Solrino badges: %1")
                            .arg(result.formatError()),
                        true);
        self->rebuildContent();
    };

    QUrl profileUrl(QString::fromLatin1(SOLRINO_PROFILE_URL));
    profileUrl.setQuery(QUrlQuery{{"userId", account->getUserId()}});

    // All badges first, then which ones the user owns and picked.
    NetworkRequest(QString::fromLatin1(SOLRINO_BADGES_URL))
        .timeout(15000)
        .onSuccess([self, profileUrl, fail](const NetworkResult &list) {
            if (!self)
            {
                return;
            }
            const auto badges = list.parseJson().value("badges").toArray();

            NetworkRequest(profileUrl)
                .header("Accept", "application/json")
                .timeout(15000)
                .onSuccess([self, badges](const NetworkResult &result) {
                    if (!self)
                    {
                        return;
                    }
                    const auto root = result.parseJson();
                    const auto profile = root.value("profile").toObject();

                    QSet<QString> owned;
                    const auto assigned =
                        root.value("assignedBadges").toArray();
                    for (const auto &value : assigned)
                    {
                        owned.insert(
                            value.isObject()
                                ? value.toObject().value("id").toString()
                                : value.toString());
                    }

                    self->solrinoBadges_.clear();
                    for (const auto &value : badges)
                    {
                        const auto badge = value.toObject();
                        const auto id = badge.value("id").toString();
                        const auto images = badge.value("images").toObject();
                        if (id.isEmpty())
                        {
                            continue;
                        }
                        const bool isOwned = owned.contains(id);
                        // Unlisted badges only show up for people who own them.
                        if (!isOwned && !badge.value("listed").toBool(true))
                        {
                            continue;
                        }
                        self->solrinoBadges_.push_back({
                            .badge =
                                {
                                    .id = id,
                                    .setID = id,
                                    .title =
                                        badge.value("tooltip").toString(id),
                                    .description =
                                        badge.value("description").toString(),
                                    .image1x = images.value("1x").toString(),
                                    .image2x = images.value("2x").toString(),
                                    .image4x = images.value("3x").toString(),
                                },
                            .owned = isOwned,
                        });
                    }
                    std::ranges::stable_partition(self->solrinoBadges_,
                                                  [](const auto &option) {
                                                      return option.owned;
                                                  });

                    self->solrinoProfile_ = profile;
                    self->solrinoSelected_ =
                        profile.value("selectedBadge").toString();
                    self->solrinoLoading_ = false;
                    self->solrinoLoaded_ = true;
                    self->setStatus({});
                    self->rebuildContent();
                })
                .onError(fail)
                .execute();
        })
        .onError(fail)
        .execute();
}

void TwitchBadgePickerDialog::rebuildChatleeBadges()
{
    if (this->chatleeLoading_ || !this->chatleeLoaded_)
    {
        return;
    }

    const auto needle = this->searchQuery_.trimmed();
    auto *label = new QLabel("Chatlee badge", this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip(QStringLiteral("No Chatlee badge"));
        noBadgeTile->setEnabled(!this->actionInFlight_);
        noBadgeTile->setSelected(this->chatleeSelected_.isEmpty());
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
            this->selectChatlee({});
        });
        grid->addWidget(noBadgeTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &option : std::as_const(this->chatleeBadges_))
    {
        if (!badgeMatchesSearch(option.badge, needle))
        {
            continue;
        }
        auto *tile = new BadgeTileButton(option.badge, gridWidget);
        tile->setSelected(option.badge.id == this->chatleeSelected_);
        tile->setEnabled(!this->actionInFlight_);
        QObject::connect(tile, &QPushButton::clicked, this,
                         [this, id = option.badge.id] {
                             this->selectChatlee(id);
                         });
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0)
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            needle.isEmpty()
                ? QStringLiteral("You don't have any Chatlee badges yet. Get "
                                 "them on chatlee.lol.")
                : QStringLiteral("No matching badges."),
            this->contentWidget_));
        if (!needle.isEmpty())
        {
            return;
        }
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::loadChatleeBadges(bool force)
{
    if (this->chatleeLoading_ || (this->chatleeLoaded_ && !force))
    {
        return;
    }

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        this->setStatus(QStringLiteral("Log in with Twitch to pick a Chatlee "
                                       "badge."),
                        true);
        this->rebuildContent();
        return;
    }

    this->chatleeLoading_ = true;
    this->setStatus("Loading Chatlee badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    // Every badge the account owns, and which one it wears
    NetworkRequest(QStringLiteral("https://api.chatlee.lol/api/chatlee/badges/"
                                  "user/") +
                   account->getUserId())
        .header("Accept", "application/json")
        .header("User-Agent", ChatleeBadges::userAgent())
        .timeout(15000)
        .onSuccess([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->chatleeBadges_.clear();
            self->chatleeSelected_.clear();
            const auto badges = result.parseJsonArray();
            for (const auto &value : badges)
            {
                const auto badge = value.toObject();
                const auto slug = badge.value("badge_id").toString();
                const auto image = badge.value("image_url").toString();
                if (slug.isEmpty() || image.isEmpty())
                {
                    continue;
                }
                if (badge.value("active").toBool())
                {
                    self->chatleeSelected_ = slug;
                }
                self->chatleeBadges_.push_back({
                    .badge =
                        {
                            .id = slug,
                            .setID = slug,
                            .title = badge.value("name").toString(slug),
                            .description = {},
                            .image1x = image,
                            .image2x = image,
                            .image4x = image,
                        },
                    .owned = true,
                });
            }
            self->chatleeLoading_ = false;
            self->chatleeLoaded_ = true;
            self->setStatus({});
            self->rebuildContent();
        })
        .onError([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->chatleeLoading_ = false;
            self->setStatus(QStringLiteral("Could not load Chatlee badges: %1")
                                .arg(result.formatError()),
                            true);
            self->rebuildContent();
        })
        .execute();
}

void TwitchBadgePickerDialog::selectChatlee(const QString &slug)
{
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        return;
    }

    const auto previous = this->chatleeSelected_;
    this->chatleeSelected_ = slug;
    this->actionInFlight_ = true;
    this->rebuildContent();

    // Chatlee asks Twitch who the token belongs to, so it can only change
    // the user's own badge
    const QJsonObject body =
        slug.isEmpty() ? QJsonObject{{"type", "none"}}
                       : QJsonObject{{"type", "custom"}, {"badge_id", slug}};

    const QPointer<TwitchBadgePickerDialog> self = this;
    NetworkRequest(QStringLiteral("https://api.chatlee.lol/api/chatlee/badges/"
                                  "me/active"),
                   NetworkRequestType::Put)
        .header("Authorization", "Bearer " + account->getOAuthToken().toUtf8())
        .header("Accept", "application/json")
        .header("User-Agent", ChatleeBadges::userAgent())
        .json(body)
        .timeout(15000)
        .onSuccess([self, slug](const NetworkResult &) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->channel_->addSystemMessage(
                slug.isEmpty()
                    ? QStringLiteral("Chatlee badge cleared.")
                    : QStringLiteral("Chatlee badge set to: %1").arg(slug));
            self->rebuildContent();
            // So the chat shows it right away, not with the next minute
            getApp()->getChatleeBadges()->load();
        })
        .onError([self, previous](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->chatleeSelected_ = previous;
            self->setStatus(
                QStringLiteral("Could not change the Chatlee badge: %1")
                    .arg(result.formatError()),
                true);
            self->chatleeLoaded_ = false;
            self->loadChatleeBadges(true);
        })
        .execute();
}

namespace {

/// The badges of a BadgeHQ slot ("badge" or "staff"): what is owned and
/// which one is worn.
QVector<GqlBadge> parseBadgeHQSlot(const QJsonObject &slot, QString &selected)
{
    QVector<GqlBadge> options;
    selected = slot.value("selected").toString();
    for (const auto &value : slot.value("owned").toArray())
    {
        const auto owned = value.toObject();
        const auto id = owned.value("id").toString();
        const auto image = owned.value("image").toString();
        if (id.isEmpty() || !image.startsWith(u"https://"))
        {
            continue;
        }
        options.push_back({
            .id = id,
            .setID = id,
            .title = owned.value("title").toString(id),
            .description = owned.value("description").toString(),
            .image1x = image,
            .image2x = image,
            .image4x = image,
        });
    }
    return options;
}

}  // namespace

void TwitchBadgePickerDialog::addBadgeHQSlot(
    const QString &title, const QString &noneTooltip,
    const QVector<GqlBadge> &options, const QString &selected,
    const std::function<void(const QString &)> &select)
{
    const auto needle = this->searchQuery_.trimmed();
    auto *label = new QLabel(title, this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip(noneTooltip);
        noBadgeTile->setEnabled(!this->actionInFlight_);
        noBadgeTile->setSelected(selected.isEmpty());
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [select] {
            select({});
        });
        grid->addWidget(noBadgeTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &badge : options)
    {
        if (!badgeMatchesSearch(badge, needle))
        {
            continue;
        }
        auto *tile = new BadgeTileButton(badge, gridWidget);
        tile->setSelected(badge.id == selected);
        tile->setEnabled(!this->actionInFlight_);
        QObject::connect(tile, &QPushButton::clicked, this,
                         [select, id = badge.id] {
                             select(id);
                         });
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0 && !needle.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("No matching badges."), this->contentWidget_));
        return;
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::rebuildBadgeHQBadges()
{
    if (this->badgeHQLoading_ || !this->badgeHQLoaded_)
    {
        return;
    }

    if (this->badgeHQBadges_.isEmpty() && this->badgeHQStaff_.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("You don't have any BadgeHQ badges yet. Get them "
                           "on badgehq.xyz."),
            this->contentWidget_));
        return;
    }

    if (!this->badgeHQBadges_.isEmpty())
    {
        this->addBadgeHQSlot(QStringLiteral("BadgeHQ badge"),
                             QStringLiteral("No BadgeHQ badge"),
                             this->badgeHQBadges_, this->badgeHQSelected_,
                             [this](const QString &id) {
                                 this->selectBadgeHQ(id);
                             });
    }

    // Developers and contributors wear their staff badge in a slot of its own
    if (!this->badgeHQStaff_.isEmpty())
    {
        this->addBadgeHQSlot(QStringLiteral("BadgeHQ staff badge"),
                             QStringLiteral("No staff badge"),
                             this->badgeHQStaff_, this->badgeHQStaffSelected_,
                             [this](const QString &id) {
                                 this->selectBadgeHQStaff(id);
                             });
    }

    // Mega Supporters pick which of their supporter badges move
    if (!this->badgeHQAnimated_.isEmpty())
    {
        auto *label =
            new QLabel(QStringLiteral("Animated badges"), this->contentWidget_);
        label->setObjectName("TwitchBadgePickerSectionLabel");
        this->contentLayout_->addWidget(label);
        for (auto it = this->badgeHQAnimated_.cbegin();
             it != this->badgeHQAnimated_.cend(); ++it)
        {
            QString title = it.key();
            for (const auto &badge : std::as_const(this->badgeHQBadges_))
            {
                if (badge.id == it.key())
                {
                    title = badge.title;
                    break;
                }
            }
            auto *check = new QCheckBox(title, this->contentWidget_);
            check->setChecked(it.value());
            check->setEnabled(!this->actionInFlight_);
            QObject::connect(check, &QCheckBox::toggled, this,
                             [this, id = it.key()](bool on) {
                                 this->setBadgeHQAnimated(id, on);
                             });
            this->contentLayout_->addWidget(check);
        }
    }
}

void TwitchBadgePickerDialog::loadBadgeHQBadges(bool force)
{
    if (this->badgeHQLoading_ || (this->badgeHQLoaded_ && !force))
    {
        return;
    }

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        this->setStatus(QStringLiteral("Log in with Twitch to pick a BadgeHQ "
                                       "badge."),
                        true);
        this->rebuildContent();
        return;
    }

    this->badgeHQLoading_ = true;
    this->setStatus("Loading BadgeHQ badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    // Every badge the account owns, and which ones it wears
    NetworkRequest(
        QStringLiteral("https://www.badgehq.xyz/api/v1/users/twitch/") +
        account->getUserId())
        .header("Accept", "application/json")
        .timeout(15000)
        .onSuccess([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->applyBadgeHQUser(result.parseJson());
            self->badgeHQLoading_ = false;
            self->badgeHQLoaded_ = true;
            self->setStatus({});
            self->rebuildContent();
        })
        .onError([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->badgeHQLoading_ = false;
            self->setStatus(QStringLiteral("Could not load BadgeHQ badges: %1")
                                .arg(result.formatError()),
                            true);
            self->rebuildContent();
        })
        .execute();
}

void TwitchBadgePickerDialog::applyBadgeHQUser(const QJsonObject &user)
{
    this->badgeHQBadges_ = parseBadgeHQSlot(user.value("badge").toObject(),
                                            this->badgeHQSelected_);
    this->badgeHQStaff_ = parseBadgeHQSlot(user.value("staff").toObject(),
                                           this->badgeHQStaffSelected_);
    this->badgeHQAnimated_.clear();
    const auto animated = user.value("animated").toObject();
    for (auto it = animated.begin(); it != animated.end(); ++it)
    {
        this->badgeHQAnimated_.insert(it.key(), it.value().toBool());
    }
}

void TwitchBadgePickerDialog::putBadgeHQ(const QJsonObject &body,
                                         const QString &doneMessage)
{
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        return;
    }

    this->actionInFlight_ = true;
    this->rebuildContent();

    // BadgeHQ asks Twitch who the token belongs to, so it can only change
    // the user's own badges
    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto userId = account->getUserId();
    NetworkRequest(QStringLiteral("https://www.badgehq.xyz/api/v1/users/"
                                  "twitch/") +
                       userId + QStringLiteral("/badge"),
                   NetworkRequestType::Put)
        .header("Authorization", "Bearer " + account->getOAuthToken().toUtf8())
        .header("Accept", "application/json")
        .json(body)
        .timeout(15000)
        .onSuccess([self, doneMessage, userId](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            // The answer is the user as it is now
            self->applyBadgeHQUser(result.parseJson());
            self->channel_->addSystemMessage(doneMessage);
            self->rebuildContent();
            // BadgeHQ caches its list for a few minutes, so the chat shows
            // the pick right away from here
            if (auto *badgeHQ = getApp()->getBadgeHQBadges())
            {
                badgeHQ->setWornBadges(userId, self->badgeHQStaffSelected_,
                                       self->badgeHQSelected_);
            }
        })
        .onError([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            const auto code = result.parseJson().value("error").toString();
            self->setStatus(
                QStringLiteral("Could not change the BadgeHQ badge: %1")
                    .arg(code.isEmpty() ? result.formatError() : code),
                true);
            self->badgeHQLoaded_ = false;
            self->loadBadgeHQBadges(true);
        })
        .execute();
}

void TwitchBadgePickerDialog::selectBadgeHQ(const QString &badgeId)
{
    this->badgeHQSelected_ = badgeId;
    this->putBadgeHQ(
        {{"badge", badgeId.isEmpty() ? QJsonValue(QJsonValue::Null)
                                     : QJsonValue(badgeId)}},
        badgeId.isEmpty()
            ? QStringLiteral("BadgeHQ badge cleared.")
            : QStringLiteral("BadgeHQ badge set to: %1").arg(badgeId));
}

void TwitchBadgePickerDialog::selectBadgeHQStaff(const QString &badgeId)
{
    this->badgeHQStaffSelected_ = badgeId;
    this->putBadgeHQ(
        {{"staff", badgeId.isEmpty() ? QJsonValue(QJsonValue::Null)
                                     : QJsonValue(badgeId)}},
        badgeId.isEmpty()
            ? QStringLiteral("BadgeHQ staff badge cleared.")
            : QStringLiteral("BadgeHQ staff badge set to: %1").arg(badgeId));
}

void TwitchBadgePickerDialog::setBadgeHQAnimated(const QString &badgeId,
                                                 bool on)
{
    this->badgeHQAnimated_.insert(badgeId, on);
    this->putBadgeHQ(
        {{"animated", QJsonObject{{"badge", badgeId}, {"on", on}}}},
        on ? QStringLiteral("BadgeHQ badge %1 is animated now.").arg(badgeId)
           : QStringLiteral("BadgeHQ badge %1 is still now.").arg(badgeId));
}

namespace {

constexpr auto SEVEN_OVERLAY_API = "https://7overlay.com/api/public";
constexpr auto WYDIOS_COSMETICS = "https://api.wydios.de/user/cosmetics";

/// A 7Overlay badge image at `size` pixels, with the version digest
QString sevenOverlayImage(const QString &id, const QJsonObject &badge, int size)
{
    const auto images = badge.value("images").toObject();
    const auto format = images.contains("webp") ? QStringLiteral("webp")
                                                : QStringLiteral("png");
    QUrl url(QString::fromLatin1(SEVEN_OVERLAY_API) +
             QStringLiteral("/badges/") + id + QStringLiteral("/image.") +
             format);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("size"), QString::number(size));
    const auto version = badge.value("image_version").toString();
    if (!version.isEmpty())
    {
        query.addQueryItem(QStringLiteral("v"), version);
    }
    url.setQuery(query);
    return url.toString();
}

}  // namespace

void TwitchBadgePickerDialog::rebuildSevenOverlayBadges()
{
    if (this->sevenOverlayLoading_ || !this->sevenOverlayLoaded_)
    {
        return;
    }

    if (this->sevenOverlayBadges_.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("You don't have any 7Overlay badges you can show "
                           "yet. Pro badges are earned on 7overlay.com."),
            this->contentWidget_));
        return;
    }

    this->addBadgeHQSlot(QStringLiteral("7Overlay badge"),
                         QStringLiteral("No 7Overlay badge"),
                         this->sevenOverlayBadges_, this->sevenOverlaySelected_,
                         [this](const QString &id) {
                             this->selectSevenOverlay(id);
                         });
}

void TwitchBadgePickerDialog::loadSevenOverlayBadges(bool force)
{
    if (this->sevenOverlayLoading_ || (this->sevenOverlayLoaded_ && !force))
    {
        return;
    }

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        this->setStatus(QStringLiteral("Log in with Twitch to pick a 7Overlay "
                                       "badge."),
                        true);
        this->rebuildContent();
        return;
    }

    this->sevenOverlayLoading_ = true;
    this->setStatus("Loading 7Overlay badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto fail = [self](const NetworkResult &result) {
        if (!self)
        {
            return;
        }
        self->sevenOverlayLoading_ = false;
        self->setStatus(
            result.status() == 404
                ? QStringLiteral("You don't have a 7Overlay account yet.")
                : QStringLiteral("Could not load 7Overlay badges: %1")
                      .arg(result.formatError()),
            true);
        self->rebuildContent();
    };

    // The badges the user owns, then the catalog for their names and art
    NetworkRequest(QString::fromLatin1(SEVEN_OVERLAY_API) +
                   QStringLiteral("/users/") + account->getUserId() +
                   QStringLiteral("/badges"))
        .header("Accept", "application/json")
        .timeout(15000)
        .onSuccess([self, fail](const NetworkResult &userResult) {
            if (!self)
            {
                return;
            }
            const auto user = userResult.parseJson();
            NetworkRequest(QString::fromLatin1(SEVEN_OVERLAY_API) +
                           QStringLiteral("/badges"))
                .header("Accept", "application/json")
                .timeout(15000)
                .onSuccess([self, user](const NetworkResult &result) {
                    if (!self)
                    {
                        return;
                    }
                    QHash<QString, QJsonObject> catalog;
                    const auto catalogList =
                        result.parseJson().value("badges").toArray();
                    for (const auto &value : catalogList)
                    {
                        const auto badge = value.toObject();
                        catalog.insert(badge.value("id").toString(), badge);
                    }

                    self->sevenOverlayBadges_.clear();
                    self->sevenOverlaySelected_.clear();
                    const auto ownedList = user.value("badges").toArray();
                    for (const auto &value : ownedList)
                    {
                        const auto owned = value.toObject();
                        const auto id = owned.value("id").toString();
                        const auto badge = catalog.value(id);
                        // Pro-only badges stay listed while Pro is paused,
                        // but can't be shown
                        if (id.isEmpty() || badge.isEmpty() ||
                            !owned.value("usable").toBool())
                        {
                            continue;
                        }
                        if (owned.value("active").toBool())
                        {
                            self->sevenOverlaySelected_ = id;
                        }
                        self->sevenOverlayBadges_.push_back({
                            .id = id,
                            .setID = id,
                            .title = badge.value("name").toString(id),
                            .description =
                                badge.value("description").toString(),
                            .image1x = sevenOverlayImage(id, badge, 32),
                            .image2x = sevenOverlayImage(id, badge, 64),
                            .image4x = sevenOverlayImage(id, badge, 128),
                        });
                    }
                    self->sevenOverlayLoading_ = false;
                    self->sevenOverlayLoaded_ = true;
                    self->setStatus({});
                    self->rebuildContent();
                })
                .onError(fail)
                .execute();
        })
        .onError(fail)
        .execute();
}

void TwitchBadgePickerDialog::selectSevenOverlay(const QString &badgeId)
{
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        return;
    }

    this->sevenOverlaySelected_ = badgeId;
    this->actionInFlight_ = true;
    this->rebuildContent();

    // 7Overlay asks Twitch who the token belongs to, so it can only change
    // the user's own badge
    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto userId = account->getUserId();
    NetworkRequest(QString::fromLatin1(SEVEN_OVERLAY_API) +
                       QStringLiteral("/badges/me/active"),
                   NetworkRequestType::Put)
        .header("Authorization", "Bearer " + account->getOAuthToken().toUtf8())
        .header("Client-Id", account->getOAuthClient().toUtf8())
        .header("Accept", "application/json")
        .json(QJsonObject{{"badge_id", badgeId.isEmpty()
                                           ? QJsonValue(QJsonValue::Null)
                                           : QJsonValue(badgeId)}})
        .timeout(15000)
        .onSuccess([self, badgeId, userId](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->channel_->addSystemMessage(
                badgeId.isEmpty()
                    ? QStringLiteral("7Overlay badge hidden.")
                    : QStringLiteral("7Overlay badge set to: %1").arg(badgeId));
            self->rebuildContent();
            // The chat shows the pick right away, before the next list
            if (auto *sevenOverlay = getApp()->getSevenOverlayBadges())
            {
                sevenOverlay->setActiveBadge(
                    userId,
                    result.parseJson().value("active_badge").toObject());
            }
        })
        .onError([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            QString reason;
            switch (result.status().value_or(0))
            {
                case 401:
                    reason = QStringLiteral("Twitch login not accepted");
                    break;
                case 403:
                    reason = QStringLiteral(
                        "badge not owned, disabled or needs active Pro");
                    break;
                case 429:
                    reason = QStringLiteral(
                        "too many changes, try again in a minute");
                    break;
                default:
                    reason = result.parseJson().value("error").toString();
                    if (reason.isEmpty())
                    {
                        reason = result.formatError();
                    }
            }
            self->setStatus(
                QStringLiteral("Could not change the 7Overlay badge: %1")
                    .arg(reason),
                true);
            self->sevenOverlayLoaded_ = false;
            self->loadSevenOverlayBadges(true);
        })
        .execute();
}

void TwitchBadgePickerDialog::rebuildWydiosBadges()
{
    if (this->wydiosLoading_ || !this->wydiosLoaded_)
    {
        return;
    }

    if (this->wydiosBadges_.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("You don't have any Wydios badges yet."),
            this->contentWidget_));
        return;
    }

    this->addBadgeHQSlot(QStringLiteral("Wydios badge"),
                         QStringLiteral("No Wydios badge"), this->wydiosBadges_,
                         this->wydiosSelected_, [this](const QString &id) {
                             this->selectWydios(id);
                         });
}

QJsonObject TwitchBadgePickerDialog::applyWydiosCosmetics(
    const QJsonObject &data)
{
    this->wydiosBadges_.clear();
    this->wydiosSelected_.clear();

    QJsonObject active;
    const auto activeId = data.value("activeBadgeId").toInteger(-1);
    const auto badges = data.value("badges").toArray();
    for (const auto &value : badges)
    {
        const auto badge = value.toObject();
        const auto numericId = badge.value("id").toInteger(-1);
        if (numericId < 0)
        {
            continue;
        }
        const auto id = QString::number(numericId);
        if (numericId == activeId)
        {
            this->wydiosSelected_ = id;
            active = badge;
        }
        const auto urls = badge.value("urls").toObject();
        this->wydiosBadges_.push_back({
            .id = id,
            .setID = id,
            .title = badge.value("name").toString(id),
            .description = badge.value("description").toString(),
            .image1x = urls.value("18").toString(),
            .image2x = urls.value("36").toString(),
            .image4x = urls.value("72").toString(),
        });
    }
    return active;
}

void TwitchBadgePickerDialog::loadWydiosBadges(bool force)
{
    if (this->wydiosLoading_ || (this->wydiosLoaded_ && !force))
    {
        return;
    }

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        this->setStatus(
            QStringLiteral("Log in with Twitch to pick a Wydios badge."), true);
        this->rebuildContent();
        return;
    }

    // An error of the last change stays visible while the badges reload
    const bool keepStatus = force && this->statusIsError_;
    this->wydiosLoading_ = true;
    if (!keepStatus)
    {
        this->setStatus("Loading Wydios badges...");
    }
    this->rebuildContent();

    QUrl url(QString::fromLatin1(WYDIOS_COSMETICS));
    QUrlQuery query;
    query.addQueryItem("id", account->getUserId());
    query.addQueryItem("platform", "twitch");
    url.setQuery(query);

    const QPointer<TwitchBadgePickerDialog> self = this;
    NetworkRequest(url)
        .header("Accept", "application/json")
        .timeout(15000)
        .onSuccess([self, keepStatus](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->applyWydiosCosmetics(
                result.parseJson().value("data").toObject());
            self->wydiosLoading_ = false;
            self->wydiosLoaded_ = true;
            if (!keepStatus)
            {
                self->setStatus({});
            }
            self->rebuildContent();
        })
        .onError([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->wydiosLoading_ = false;
            self->setStatus(
                result.status() == 404
                    ? QStringLiteral("You don't have a Wydios account with "
                                     "this Twitch account yet.")
                    : QStringLiteral("Could not load Wydios badges: %1")
                          .arg(result.formatError()),
                true);
            self->rebuildContent();
        })
        .execute();
}

void TwitchBadgePickerDialog::selectWydios(const QString &badgeId)
{
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        return;
    }

    this->wydiosSelected_ = badgeId;
    this->actionInFlight_ = true;
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto userId = account->getUserId();
    NetworkRequest(QUrl(QString::fromLatin1(WYDIOS_COSMETICS)),
                   NetworkRequestType::Patch)
        .header("Authorization", "Twitch " + account->getOAuthToken().toUtf8())
        .header("Accept", "application/json")
        .json(QJsonObject{{"badge_id", badgeId.isEmpty()
                                           ? QJsonValue(QJsonValue::Null)
                                           : QJsonValue(badgeId.toLongLong())}})
        .timeout(15000)
        .onSuccess([self, userId](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->setStatus({});
            const auto data = result.parseJson().value("data").toObject();
            if (!data.value("badges").isArray())
            {
                // Changed, but the answer doesn't have the badges
                self->loadWydiosBadges(true);
                if (auto *wydios = getApp()->getWydiosBadges())
                {
                    wydios->reload();
                }
                return;
            }
            // The answer has the badges like when loading them
            const auto active = self->applyWydiosCosmetics(data);
            self->channel_->addSystemMessage(
                active.isEmpty() ? QStringLiteral("Wydios badge hidden.")
                                 : QStringLiteral("Wydios badge set to: %1")
                                       .arg(active.value("name").toString()));
            self->rebuildContent();
            // The chat shows the pick right away, before the next list
            if (auto *wydios = getApp()->getWydiosBadges())
            {
                wydios->setActiveBadge(userId, active);
            }
        })
        .onError([self](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            auto reason = result.parseJson()
                              .value("data")
                              .toObject()
                              .value("reason")
                              .toString();
            if (reason.isEmpty())
            {
                reason = result.formatError();
            }
            self->setStatus(
                QStringLiteral("Could not change the Wydios badge: %1")
                    .arg(reason),
                true);
            self->loadWydiosBadges(true);
        })
        .execute();
}

void TwitchBadgePickerDialog::selectSolrino(const QString &badgeId)
{
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (account->isAnon())
    {
        return;
    }

    // Keep the order and hidden badges, only change the selection. Twitch
    // confirms who this is, so nobody can change someone else's badges.
    const auto &profile = this->solrinoProfile_;
    QJsonObject body{
        {"userId", account->getUserId()},
        {"revision", profile.value("revision")},
        {"layoutSchemaVersion", profile.value("layoutSchemaVersion").toInt(1)},
        {"order", profile.value("order").toArray()},
        {"hidden", profile.value("hidden").toArray()},
        {"selectedBadge", badgeId.isEmpty() ? QJsonValue(QJsonValue::Null)
                                            : QJsonValue(badgeId)},
        {"badgeSelectionExplicit", true},
    };

    const auto previous = this->solrinoSelected_;
    this->solrinoSelected_ = badgeId;
    this->actionInFlight_ = true;
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    NetworkRequest(QString::fromLatin1(SOLRINO_PROFILE_URL),
                   NetworkRequestType::Put)
        .header("Authorization", "OAuth " + account->getOAuthToken().toUtf8())
        .header("Accept", "application/json")
        .json(body)
        .timeout(15000)
        .onSuccess([self, badgeId](const NetworkResult &) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->channel_->addSystemMessage(
                badgeId.isEmpty()
                    ? QStringLiteral("Solrino badge cleared.")
                    : QStringLiteral("Solrino badge set to: %1").arg(badgeId));
            // New revision for the next change; badges for the chat.
            self->loadSolrinoBadges(true);
            getApp()->getSolrinoBadges()->load();
        })
        .onError([self, previous](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->solrinoSelected_ = previous;
            self->setStatus(
                QStringLiteral("Could not change the Solrino badge: %1")
                    .arg(result.formatError()),
                true);
            // The profile may have changed elsewhere; load it again.
            self->solrinoLoaded_ = false;
            self->loadSolrinoBadges(true);
        })
        .execute();
}

void TwitchBadgePickerDialog::loadJilChatBadges(bool force)
{
    if (this->jilChatLoading_ || (this->jilChatLoaded_ && !force))
    {
        return;
    }

    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (!account || account->isAnon())
    {
        this->setStatus("Log in to pick your JilChat badge.", true);
        return;
    }

    this->jilChatLoading_ = true;
    if (!this->jilChatLoaded_)
    {
        this->setStatus("Loading JilChat badges...");
    }

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto fail = [self](const NetworkResult &result) {
        if (!self)
        {
            return;
        }
        self->jilChatLoading_ = false;
        self->setStatus(QStringLiteral("Could not load JilChat badges: %1")
                            .arg(result.formatError()),
                        true);
        self->rebuildContent();
    };

    // All badges first, then which ones the user owns and shows. Both lists
    // are public; no login is sent here.
    NetworkRequest(QString::fromLatin1(JILCHAT_ALL_BADGES_URL))
        .timeout(15000)
        .onSuccess([self, fail,
                    userId = account->getUserId()](const NetworkResult &all) {
            if (!self)
            {
                return;
            }
            const auto allBadges = all.parseJsonArray();

            NetworkRequest(
                QString::fromLatin1(JILCHAT_USER_BADGES_URL).arg(userId))
                .timeout(15000)
                .onSuccess([self, allBadges](const NetworkResult &result) {
                    if (!self)
                    {
                        return;
                    }
                    const auto makeOption = [](const QJsonObject &badge,
                                               const QString &badgeId,
                                               bool owned) {
                        const auto slug = badge.value("slug").toString();
                        const auto image = badge.value("image_url").toString();
                        return JilChatBadgeOption{
                            .badge =
                                {
                                    .id = slug,
                                    .setID = slug,
                                    .title = badge.value("name").toString(slug),
                                    .image1x = image,
                                    .image2x = image,
                                    .image4x = image,
                                },
                            .badgeId = badgeId,
                            .owned = owned,
                        };
                    };

                    // The user's badges, by slug.
                    QHash<QString, QJsonObject> owned;
                    self->jilChatSelected_.clear();
                    const auto ownedBadges = result.parseJsonArray();
                    for (const auto &value : ownedBadges)
                    {
                        const auto badge = value.toObject();
                        const auto slug = badge.value("slug").toString();
                        if (slug.isEmpty())
                        {
                            continue;
                        }
                        owned.insert(slug, badge);
                        // `visible` is the older name of `active`.
                        if (badge.value("active").toBool(
                                badge.value("visible").toBool()))
                        {
                            self->jilChatSelected_ = slug;
                        }
                    }

                    self->jilChatBadges_.clear();
                    QSet<QString> listed;
                    for (const auto &value : allBadges)
                    {
                        const auto badge = value.toObject();
                        const auto slug = badge.value("slug").toString();
                        if (slug.isEmpty() ||
                            badge.value("image_url").toString().isEmpty())
                        {
                            continue;
                        }
                        listed.insert(slug);
                        const auto mine = owned.constFind(slug);
                        self->jilChatBadges_.push_back(
                            mine == owned.constEnd()
                                ? makeOption(badge,
                                             badge.value("id").toString(),
                                             false)
                                : makeOption(badge,
                                             mine->value("badge_id").toString(),
                                             true));
                    }
                    // Whatever the user owns that the list of all badges
                    // doesn't have.
                    for (const auto &value : ownedBadges)
                    {
                        const auto badge = value.toObject();
                        const auto slug = badge.value("slug").toString();
                        if (!slug.isEmpty() && !listed.contains(slug) &&
                            !badge.value("image_url").toString().isEmpty())
                        {
                            self->jilChatBadges_.push_back(makeOption(
                                badge, badge.value("badge_id").toString(),
                                true));
                        }
                    }

                    // The user's badges first; the milestones after the
                    // others, by their months.
                    std::ranges::stable_sort(
                        self->jilChatBadges_, [](const auto &a, const auto &b) {
                            if (a.owned != b.owned)
                            {
                                return a.owned;
                            }
                            return jilChatMilestoneMonths(a.badge.id) <
                                   jilChatMilestoneMonths(b.badge.id);
                        });

                    self->jilChatLoading_ = false;
                    self->jilChatLoaded_ = true;
                    if (!self->statusIsError_)
                    {
                        self->setStatus({});
                    }
                    self->rebuildContent();
                })
                .onError(fail)
                .execute();
        })
        .onError(fail)
        .execute();
}

void TwitchBadgePickerDialog::rebuildJilChatBadges()
{
    if (!this->jilChatLoaded_)
    {
        return;
    }

    const auto needle = this->searchQuery_.trimmed();
    auto *label = new QLabel("JilChat badge", this->contentWidget_);
    label->setObjectName("TwitchBadgePickerSectionLabel");
    this->contentLayout_->addWidget(label);

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip(QStringLiteral("No JilChat badge"));
        noBadgeTile->setEnabled(!this->actionInFlight_);
        noBadgeTile->setSelected(this->jilChatSelected_.isEmpty());
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
            this->selectJilChat({});
        });
        grid->addWidget(noBadgeTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &option : std::as_const(this->jilChatBadges_))
    {
        if (!badgeMatchesSearch(option.badge, needle))
        {
            continue;
        }

        auto *tile = new BadgeTileButton(option.badge, gridWidget);
        tile->setSelected(option.badge.id == this->jilChatSelected_);
        if (option.owned)
        {
            tile->setEnabled(!this->actionInFlight_);
            QObject::connect(tile, &QPushButton::clicked, this,
                             [this, slug = option.badge.id] {
                                 this->selectJilChat(slug);
                             });
        }
        else
        {
            // Not unlocked: shown dimmed, to see what there is.
            tile->setEnabled(false);
            tile->setToolTip(option.badge.title + QStringLiteral(" (locked)"));
            auto *dim = new QGraphicsOpacityEffect(tile);
            dim->setOpacity(0.35);
            tile->setGraphicsEffect(dim);
        }
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0 && !needle.isEmpty())
    {
        delete gridWidget;
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("No matching badges."), this->contentWidget_));
        return;
    }

    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::rebuildBluzyrinoBadges()
{
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (!account || account->isAnon())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("Log in to pick your Bluzyrino badges."),
            this->contentWidget_));
        return;
    }

    auto *bluzyrino = getApp()->getBluzyrinoBadges();
    const auto catalog = bluzyrino->catalog();
    if (catalog.empty())
    {
        // The registry is read shortly after the start and then again and
        // again; the tab is filled once it's there.
        bluzyrino->loadBluzyrinoBadges();
        this->contentLayout_->addWidget(
            makeEmptyListLabel(QStringLiteral("Loading Bluzyrino badges..."),
                               this->contentWidget_));
        return;
    }

    const auto userId = account->getUserId();
    const auto owned = bluzyrino->availableBadgeIds(userId);
    const auto isOwned = [&owned](const QString &id) {
        return std::ranges::find(owned, id) != owned.end();
    };
    const auto donor = QStringLiteral("donor");

    // The donor badge shown in chat: the picked one, else the first owned.
    auto selected = bluzyrino->selectedDonor(userId);
    if (!this->bluzyrinoPending_.isEmpty())
    {
        if (selected == this->bluzyrinoPending_)
        {
            this->bluzyrinoPending_.clear();
        }
        else
        {
            selected = this->bluzyrinoPending_;
        }
    }
    QString firstOwnedDonor;
    for (const auto &badge : catalog)
    {
        if (badge.category == donor && isOwned(badge.id))
        {
            firstOwnedDonor = badge.id;
            break;
        }
    }
    // Hidden for everyone: nothing is picked, any tier shows it again
    const bool donorHidden = selected == NO_DONOR_BADGE;
    if (!donorHidden && (selected.isEmpty() || !isOwned(selected)))
    {
        selected = firstOwnedDonor;
    }

    if (bluzyrino->ownsFounder(userId))
    {
        const auto scale = this->scale();
        auto *founderButton = new BadgePickerToggleSwitch(this->contentWidget_);
        founderButton->setChecked(
            getSettings()->bluzyrinoFounderVisible.getValue());
        founderButton->updateMetrics(scale);
        QObject::connect(
            founderButton, &QPushButton::clicked, this, [](bool checked) {
                getSettings()->bluzyrinoFounderVisible.setValue(checked);
                getApp()->getBluzyrinoBadges()->setFounderVisible(checked);
            });
        this->contentLayout_->addWidget(
            makeSettingRow("Show my Founder badge to other Bluzyrino users",
                           founderButton, this->contentWidget_, scale));
    }

    const auto needle = this->searchQuery_.trimmed();
    const int gridColumns = this->badgeGridColumns();
    int shown = 0;
    const auto addSection = [&](const QString &title, const QString &category,
                                bool pickable) {
        QWidget *gridWidget = nullptr;
        QGridLayout *grid = nullptr;
        int index = 0;
        const auto startGrid = [&] {
            auto *label = new QLabel(title, this->contentWidget_);
            label->setObjectName("TwitchBadgePickerSectionLabel");
            this->contentLayout_->addWidget(label);

            gridWidget = new QWidget(this->contentWidget_);
            grid = new QGridLayout(gridWidget);
            grid->setContentsMargins(0, 0, 0, 0);
            grid->setSpacing(BADGE_GRID_SPACING);
        };

        // Wearing no donor badge, saved on the registry so nobody sees one
        if (pickable && !firstOwnedDonor.isEmpty() && needle.isEmpty())
        {
            startGrid();
            auto *noneTile = new NoBadgeTileButton(gridWidget);
            noneTile->setToolTip(QStringLiteral("No Bluzyrino badge"));
            noneTile->setSelected(donorHidden);
            noneTile->setEnabled(!this->actionInFlight_);
            if (!donorHidden)
            {
                QObject::connect(noneTile, &QPushButton::clicked, this, [this] {
                    this->selectBluzyrino(NO_DONOR_BADGE.toString(),
                                          QStringLiteral("No donor badge"));
                });
            }
            grid->addWidget(noneTile, 0, 0);
            ++index;
        }

        for (const auto &badge : catalog)
        {
            if (badge.category != category || !badge.emote)
            {
                continue;
            }

            GqlBadge tileBadge;
            tileBadge.id = badge.id;
            tileBadge.setID = badge.id;
            tileBadge.title = badge.emote->tooltip.string;
            tileBadge.image1x = badge.emote->images.getImage1()->url().string;
            tileBadge.image2x = badge.emote->images.getImage2()->url().string;
            tileBadge.image4x = badge.emote->images.getImage3()->url().string;
            if (!badgeMatchesSearch(tileBadge, needle))
            {
                continue;
            }

            if (grid == nullptr)
            {
                startGrid();
            }

            auto *tile = new BadgeTileButton(tileBadge, gridWidget);
            if (!isOwned(badge.id))
            {
                // Not unlocked: shown dimmed, to see what there is.
                tile->setEnabled(false);
                tile->setToolTip(tileBadge.title + QStringLiteral(" (locked)"));
                auto *dim = new QGraphicsOpacityEffect(tile);
                dim->setOpacity(0.35);
                tile->setGraphicsEffect(dim);
            }
            else if (pickable)
            {
                tile->setSelected(badge.id == selected);
                tile->setEnabled(!this->actionInFlight_);
                if (badge.id != selected)
                {
                    QObject::connect(
                        tile, &QPushButton::clicked, this,
                        [this, id = badge.id, name = tileBadge.title] {
                            this->selectBluzyrino(id, name);
                        });
                }
            }
            else
            {
                // Owned and always shown; there is nothing to pick.
                tile->setCursor(Qt::ArrowCursor);
                tile->setFocusPolicy(Qt::NoFocus);
            }
            grid->addWidget(tile, index / gridColumns, index % gridColumns);
            ++index;
            ++shown;
        }

        if (gridWidget != nullptr)
        {
            this->contentLayout_->addWidget(gridWidget);
        }
    };

    addSection(QStringLiteral("Donor badge"), donor, true);
    addSection(QStringLiteral("Special badges (always shown)"),
               QStringLiteral("special"), false);

    if (shown == 0)
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            needle.isEmpty() ? QStringLiteral("No Bluzyrino badges available.")
                             : QStringLiteral("No matching badges."),
            this->contentWidget_));
    }
}

void TwitchBadgePickerDialog::selectBluzyrino(const QString &badgeId,
                                              const QString &title)
{
    if (this->actionInFlight_)
    {
        return;
    }

    this->actionInFlight_ = true;
    this->bluzyrinoPending_ = badgeId;
    this->setStatus({});
    this->rebuildContent();

    QPointer<TwitchBadgePickerDialog> self = this;
    getApp()->getBluzyrinoBadges()->setDonorSelection(badgeId, [self, title](
                                                                   bool ok) {
        if (!self)
        {
            return;
        }
        self->actionInFlight_ = false;
        if (ok)
        {
            self->channel_->addSystemMessage(
                QStringLiteral("Bluzyrino badge set to: %1").arg(title));
        }
        else
        {
            self->bluzyrinoPending_.clear();
            self->setStatus(
                QStringLiteral("Could not change the Bluzyrino badge."), true);
        }
        self->rebuildContent();
    });
}

void TwitchBadgePickerDialog::selectJilChat(const QString &slug)
{
    if (slug == this->jilChatSelected_ || this->actionInFlight_)
    {
        return;
    }
    const auto account = getApp()->getAccounts()->twitch.getCurrent();
    if (!account || account->isAnon())
    {
        this->setStatus("Log in to pick your JilChat badge.", true);
        return;
    }

    QJsonObject body;
    QString name;
    if (slug.isEmpty())
    {
        body.insert("type", "none");
    }
    else
    {
        const auto option =
            std::ranges::find(this->jilChatBadges_, slug, [](const auto &o) {
                return o.badge.id;
            });
        if (option == this->jilChatBadges_.end())
        {
            return;
        }
        name = option->badge.title;
        if (const auto months = jilChatMilestoneMonths(slug); months >= 0)
        {
            body.insert("type", "milestone");
            body.insert("months", months);
        }
        else
        {
            body.insert("type", "custom");
            body.insert("badge_id", option->badgeId);
        }
    }

    const auto previous = this->jilChatSelected_;
    this->jilChatSelected_ = slug;
    this->actionInFlight_ = true;
    this->setStatus({});
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    // JilChat checks the Twitch login with Twitch and takes the user from
    // there, so the token and the client it was made for go along.
    NetworkRequest(QString::fromLatin1(JILCHAT_ACTIVE_BADGE_URL),
                   NetworkRequestType::Put)
        .header("Authorization", "Bearer " + account->getOAuthToken().toUtf8())
        .header("Client-Id", account->getOAuthClient().toUtf8())
        .header("Accept", "application/json")
        .json(body)
        .timeout(15000)
        .onSuccess([self, name](const NetworkResult &) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->channel_->addSystemMessage(
                name.isEmpty()
                    ? QStringLiteral("JilChat badge cleared.")
                    : QStringLiteral("JilChat badge set to: %1").arg(name));
            self->loadJilChatBadges(true);
            // The badges shown in chat.
            getApp()->getJilChatBadges()->loadJilChatBadges();
        })
        .onError([self, previous](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->jilChatSelected_ = previous;

            QString message;
            if (result.status() == 401)
            {
                message = QStringLiteral(
                    "JilChat didn't accept your Twitch login. Log in to "
                    "Twitch again and retry.");
            }
            else if (result.status() == 403)
            {
                message = QStringLiteral(
                    "Not allowed: changing the badge needs JilChat Pro, and "
                    "the badge has to be one of yours.");
            }
            else if (result.status() == 404)
            {
                message = QStringLiteral(
                    "There is no JilChat account for this Twitch account.");
            }
            else if (result.status() == 429)
            {
                message = QStringLiteral(
                    "Too many badge changes. Try again in a minute.");
            }
            else
            {
                message =
                    QStringLiteral("Could not change the JilChat badge: %1")
                        .arg(result.formatError());
            }
            self->setStatus(message, true);
            self->rebuildContent();
        })
        .execute();
}

void TwitchBadgePickerDialog::selectMoltorino(const QString &badgeId)
{
    const auto token = this->authTokenOrMessage();
    if (token.isEmpty())
    {
        return;
    }

    // Keep the order and hidden badges, only change the selection.
    const auto &profile = this->moltorinoProfile_;
    QJsonObject body{
        {"revision", profile.value("revision")},
        {"layoutSchemaVersion", profile.value("layoutSchemaVersion").toInt(1)},
        {"order", profile.value("order").toArray()},
        {"hidden", profile.value("hidden").toArray()},
        {"selectedBadge", badgeId.isEmpty() ? QJsonValue(QJsonValue::Null)
                                            : QJsonValue(badgeId)},
        {"badgeSelectionExplicit", true},
    };

    const auto previous = this->moltorinoSelected_;
    this->moltorinoSelected_ = badgeId;
    this->actionInFlight_ = true;
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    NetworkRequest(QString::fromLatin1(MOLTORINO_PROFILE_URL),
                   NetworkRequestType::Put)
        .header("Authorization", "OAuth " + token.toUtf8())
        .header("Accept", "application/json")
        .json(body)
        .timeout(15000)
        .onSuccess([self, badgeId](const NetworkResult &) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->channel_->addSystemMessage(
                badgeId.isEmpty() ? QStringLiteral("Moltorino badge cleared.")
                                  : QStringLiteral("Moltorino badge set to: %1")
                                        .arg(badgeId));
            // New revision for the next change; badges for the chat.
            self->loadMoltorinoBadges(true);
            getApp()->getMoltorinoSupporterBadges()->refreshNow();
        })
        .onError([self, previous](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->moltorinoSelected_ = previous;
            self->setStatus(
                QStringLiteral("Could not change the Moltorino badge: %1")
                    .arg(result.formatError()),
                true);
            // The profile may have changed elsewhere; load it again.
            self->moltorinoLoaded_ = false;
            self->loadMoltorinoBadges(true);
        })
        .execute();
}

void TwitchBadgePickerDialog::sevenTvRequest(
    const QString &query, const QJsonObject &variables,
    const std::function<void(const QJsonObject &)> &onData,
    const std::function<void(const QString &)> &onError)
{
    const QPointer<TwitchBadgePickerDialog> self = this;
    NetworkRequest(QString::fromLatin1(SEVENTV_GQL_URL),
                   NetworkRequestType::Post)
        .header("Authorization", "Bearer " + this->sevenTvToken_.toUtf8())
        .json(QJsonObject{{"query", query}, {"variables", variables}})
        .timeout(15000)
        .onSuccess([self, onData, onError](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            const auto root = result.parseJson();
            const auto errors = root.value("errors").toArray();
            if (!errors.isEmpty())
            {
                onError(errors.first().toObject().value("message").toString(
                    QStringLiteral("7TV rejected the request")));
                return;
            }
            onData(root.value("data").toObject());
        })
        .onError([self, onError](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            if (result.status() == 401)
            {
                onError(QStringLiteral(
                    "Your 7TV connection expired. Connect it again."));
                return;
            }
            onError(result.formatError());
        })
        .execute();
}

void TwitchBadgePickerDialog::loadSevenTv(bool force)
{
    if (this->sevenTvLoading_ || (this->sevenTvLoaded_ && !force))
    {
        return;
    }

    const auto twitchUserId =
        getApp()->getAccounts()->twitch.getCurrent()->getUserId();

    // The token is read from the credential store once.
    if (!this->sevenTvTokenRead_)
    {
        this->sevenTvLoading_ = true;
        this->setStatus("Loading 7TV...");
        this->rebuildContent();
        Credentials::instance().get(
            QString::fromLatin1(SEVENTV_CREDENTIAL_PROVIDER), twitchUserId,
            this, [this](const QString &token) {
                this->sevenTvTokenRead_ = true;
                this->sevenTvToken_ = token;
                this->sevenTvLoading_ = false;
                this->setStatus({});
                this->loadSevenTv(true);
            });
        return;
    }

    if (this->sevenTvToken_.isEmpty())
    {
        this->rebuildContent();
        return;
    }

    this->sevenTvLoading_ = true;
    this->setStatus("Loading 7TV badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    this->sevenTvRequest(
        QString::fromLatin1(SEVENTV_INVENTORY_QUERY), {},
        [self, twitchUserId](const QJsonObject &data) {
            self->sevenTvLoading_ = false;
            const auto me =
                data.value("users").toObject().value("me").toObject();

            // Only use a 7TV account that belongs to the current Twitch
            // account.
            bool sameAccount = false;
            const auto connections = me.value("connections").toArray();
            for (const auto &value : connections)
            {
                const auto connection = value.toObject();
                if (connection.value("platform")
                            .toString()
                            .compare("TWITCH", Qt::CaseInsensitive) == 0 &&
                    connection.value("platformId").toString() == twitchUserId)
                {
                    sameAccount = true;
                }
            }
            if (me.isEmpty() || !sameAccount)
            {
                self->setStatus(
                    me.isEmpty()
                        ? QStringLiteral("7TV did not accept that token.")
                        : QStringLiteral("This 7TV connection belongs to a "
                                         "different Twitch account."),
                    true);
                self->rebuildContent();
                return;
            }

            self->sevenTvUserId_ = me.value("id").toString();
            const auto style = me.value("style").toObject();
            self->sevenTvActiveBadge_ = style.value("activeBadgeId").toString();
            self->sevenTvActivePaint_ = style.value("activePaintId").toString();

            const auto inventory = me.value("inventory").toObject();
            self->sevenTvBadges_.clear();
            const auto inventoryBadges = inventory.value("badges").toArray();
            for (const auto &value : inventoryBadges)
            {
                const auto badge = value.toObject()
                                       .value("to")
                                       .toObject()
                                       .value("badge")
                                       .toObject();
                const auto id = badge.value("id").toString();
                if (id.isEmpty())
                {
                    continue;
                }
                // Images come in scales 1 to 4.
                std::array<QString, 4> images;
                const auto imageList = badge.value("images").toArray();
                for (const auto &imageValue : imageList)
                {
                    const auto image = imageValue.toObject();
                    const auto scale = image.value("scale").toInt();
                    const auto url = image.value("url").toString();
                    if (scale < 1 || scale > 4)
                    {
                        continue;
                    }
                    auto &slot = images.at(static_cast<size_t>(scale - 1));
                    if (slot.isEmpty() || url.endsWith(".webp"))
                    {
                        slot = url;
                    }
                }
                self->sevenTvBadges_.push_back({
                    .id = id,
                    .setID = id,
                    .title = badge.value("name").toString(),
                    .image1x = images[0],
                    .image2x = images[1],
                    .image4x = images[3].isEmpty() ? images[2] : images[3],
                });
            }

            self->sevenTvPaints_.clear();
            const auto inventoryPaints = inventory.value("paints").toArray();
            for (const auto &value : inventoryPaints)
            {
                const auto paint = value.toObject()
                                       .value("to")
                                       .toObject()
                                       .value("paint")
                                       .toObject();
                const auto id = paint.value("id").toString();
                if (!id.isEmpty())
                {
                    self->sevenTvPaints_.push_back(
                        {.id = id, .name = paint.value("name").toString()});
                }
            }

            self->sevenTvLoaded_ = true;
            self->setStatus({});
            self->rebuildContent();
            self->loadSevenTvPaintData();
        },
        [self](const QString &error) {
            self->sevenTvLoading_ = false;
            self->setStatus(error, true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::loadSevenTvPaintData()
{
    QJsonArray missing;
    for (const auto &paint : std::as_const(this->sevenTvPaints_))
    {
        if (!getApp()->getSeventvPaints()->getPaintById(paint.id))
        {
            missing.append(paint.id);
        }
    }
    if (missing.isEmpty())
    {
        return;
    }

    const QPointer<TwitchBadgePickerDialog> self = this;
    NetworkRequest(QString::fromLatin1(SEVENTV_V3_GQL_URL),
                   NetworkRequestType::Post)
        .json(QJsonObject{
            {"query", QString::fromLatin1(SEVENTV_PAINTS_QUERY)},
            {"variables", QJsonObject{{"list", missing}}},
        })
        .timeout(15000)
        .onSuccess([self](const NetworkResult &result) {
            const auto paints = result.parseJson()
                                    .value("data")
                                    .toObject()
                                    .value("cosmetics")
                                    .toObject()
                                    .value("paints")
                                    .toArray();
            for (const auto &paint : paints)
            {
                getApp()->getSeventvPaints()->addPaint(paint.toObject());
            }
            if (self && self->view_ == View::SevenTvPaints)
            {
                self->rebuildContent();
            }
        })
        .execute();
}

void TwitchBadgePickerDialog::rebuildSevenTv()
{
    const bool paints = this->view_ == View::SevenTvPaints;
    const bool connected = !this->sevenTvToken_.isEmpty();

    // Title, hint and the connect button, like in Moltorino.
    auto *headerRow = new QWidget(this->contentWidget_);
    auto *header = new QHBoxLayout(headerRow);
    header->setContentsMargins(0, 0, 0, 0);
    auto *texts = new QVBoxLayout();
    texts->setSpacing(0);
    auto *title =
        new QLabel(paints ? "7TV paint" : "7TV badge", this->contentWidget_);
    title->setObjectName("TwitchBadgePickerSectionLabel");
    texts->addWidget(title);
    QString hintText;
    if (connected)
    {
        hintText = paints ? "Choose one of your 7TV paints."
                          : "Choose one of your 7TV badges.";
    }
    else
    {
        hintText = paints ? "Connect 7TV to choose a paint."
                          : "Connect 7TV to choose a badge.";
    }
    auto *hint = new QLabel(hintText, this->contentWidget_);
    hint->setWordWrap(true);
    texts->addWidget(hint);
    header->addLayout(texts, 1);
    auto *connectButton =
        new QPushButton(connected ? "Disconnect" : "Connect", headerRow);
    connectButton->setCursor(Qt::PointingHandCursor);
    connectButton->setEnabled(!this->sevenTvLoading_ && !this->actionInFlight_);
    QObject::connect(connectButton, &QPushButton::clicked, this,
                     [this, connected] {
                         // Later: both rebuild the content, which deletes this
                         // button.
                         QTimer::singleShot(0, this, [this, connected] {
                             if (connected)
                             {
                                 this->disconnectSevenTv();
                             }
                             else
                             {
                                 this->connectSevenTv();
                             }
                         });
                     });
    header->addWidget(connectButton, 0, Qt::AlignTop);
    this->contentLayout_->addWidget(headerRow);

    if (!connected || this->sevenTvLoading_ || !this->sevenTvLoaded_)
    {
        return;
    }

    const auto needle = this->searchQuery_.trimmed();

    if (paints)
    {
        // Your name in each paint, two per row.
        auto user = getApp()->getAccounts()->twitch.getCurrent();
        const auto userName = user->getUserName();
        auto userColor = user->color();
        if (!userColor.isValid())
        {
            userColor = this->theme->window.text;
        }

        auto *list = new QWidget(this->contentWidget_);
        auto *paintGrid = new QGridLayout(list);
        paintGrid->setContentsMargins(0, 0, 0, 0);
        paintGrid->setSpacing(BADGE_GRID_SPACING);
        constexpr int paintColumns = 2;
        int paintIndex = 0;
        const auto addPaint = [&](const QString &id, const QString &name) {
            auto *tile =
                new PaintTileButton(id, name, userName, userColor, list);
            tile->setSelected(id == this->sevenTvActivePaint_);
            tile->setEnabled(!this->actionInFlight_);
            QObject::connect(tile, &QPushButton::clicked, this, [this, id] {
                this->selectSevenTv(true, id);
            });
            paintGrid->addWidget(tile, paintIndex / paintColumns,
                                 paintIndex % paintColumns);
            ++paintIndex;
        };
        if (needle.isEmpty())
        {
            addPaint({}, "No paint");
        }
        int shown = 0;
        for (const auto &paint : std::as_const(this->sevenTvPaints_))
        {
            if (paint.name.contains(needle, Qt::CaseInsensitive))
            {
                addPaint(paint.id, paint.name);
                ++shown;
            }
        }
        if (shown == 0 && !needle.isEmpty())
        {
            this->contentLayout_->addWidget(makeEmptyListLabel(
                QStringLiteral("No matching paints."), this->contentWidget_));
            return;
        }
        this->contentLayout_->addWidget(list);
        return;
    }

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);
    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
        noBadgeTile->setToolTip("No 7TV badge");
        noBadgeTile->setEnabled(!this->actionInFlight_);
        noBadgeTile->setSelected(this->sevenTvActiveBadge_.isEmpty());
        QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
            this->selectSevenTv(false, {});
        });
        grid->addWidget(noBadgeTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &badge : std::as_const(this->sevenTvBadges_))
    {
        if (!badgeMatchesSearch(badge, needle))
        {
            continue;
        }
        auto *tile = new BadgeTileButton(badge, gridWidget);
        tile->setEnabled(!this->actionInFlight_);
        tile->setSelected(badge.id == this->sevenTvActiveBadge_);
        QObject::connect(tile, &QPushButton::clicked, this,
                         [this, id = badge.id] {
                             this->selectSevenTv(false, id);
                         });
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0 && !needle.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("No matching badges."), this->contentWidget_));
        return;
    }
    this->contentLayout_->addWidget(gridWidget);
}

std::optional<QString> TwitchBadgePickerDialog::askForToken(
    const QString &service, const QString &command, const QString &site,
    const QString &steps, const QString &placeholder)
{
    // The popup deletes itself when it loses focus, which the connect window
    // takes. Keep it open while the connect window is shown.
    const auto deactivateAction = this->windowDeactivateAction;
    this->windowDeactivateAction = WindowDeactivateAction::Nothing;
    const QPointer<TwitchBadgePickerDialog> self = this;

    QDialog dialog;
    dialog.setWindowTitle(QStringLiteral("Connect %1").arg(service));
    auto *layout = new QVBoxLayout(&dialog);
    auto *intro = new QLabel(
        !steps.isEmpty()
            ? steps
            : QStringLiteral(
                  "1. Click \"Copy command\" and open %1 while signed in.\n"
                  "2. Run the copied command in its browser console (F12).\n"
                  "3. Paste the copied token below.\n\n"
                  "Your %1 token stays on this device.")
                  .arg(service),
        &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *copyButton = new QPushButton(
        command.isEmpty()
            ? QStringLiteral("Open %1").arg(service)
            : QStringLiteral("Copy command and open %1").arg(service),
        &dialog);
    QObject::connect(copyButton, &QPushButton::clicked, &dialog,
                     [command, site] {
                         if (!command.isEmpty())
                         {
                             crossPlatformCopy(command);
                         }
                         QDesktopServices::openUrl(QUrl(site));
                     });
    layout->addWidget(copyButton);

    auto *tokenInput = new QLineEdit(&dialog);
    tokenInput->setPlaceholderText(placeholder.isEmpty()
                                       ? QStringLiteral("%1 token").arg(service)
                                       : placeholder);
    tokenInput->setEchoMode(QLineEdit::Password);
    layout->addWidget(tokenInput);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                     &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    layout->addWidget(buttons);

    const auto accepted = dialog.exec() == QDialog::Accepted;
    if (!self)
    {
        return std::nullopt;
    }
    this->windowDeactivateAction = deactivateAction;
    this->activateWindow();
    if (!accepted)
    {
        return std::nullopt;
    }

    auto token = tokenInput->text().trimmed();
    if (token.startsWith('"') && token.endsWith('"') && token.size() >= 2)
    {
        token = token.mid(1, token.size() - 2);
    }
    if (token.isEmpty())
    {
        this->setStatus(QStringLiteral("Paste a valid %1 token.").arg(service),
                        true);
        this->rebuildContent();
        return std::nullopt;
    }
    return token;
}

void TwitchBadgePickerDialog::connectSevenTv()
{
    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto token = this->askForToken(
        QStringLiteral("7TV"), QString::fromLatin1(SEVENTV_TOKEN_COMMAND),
        QStringLiteral("https://7tv.app"));
    if (!self || !token)
    {
        return;
    }

    this->sevenTvToken_ = *token;
    this->sevenTvTokenRead_ = true;
    Credentials::instance().set(
        QString::fromLatin1(SEVENTV_CREDENTIAL_PROVIDER),
        getApp()->getAccounts()->twitch.getCurrent()->getUserId(), *token);
    this->setStatus({});
    this->loadSevenTv(true);
}

void TwitchBadgePickerDialog::disconnectSevenTv()
{
    Credentials::instance().erase(
        QString::fromLatin1(SEVENTV_CREDENTIAL_PROVIDER),
        getApp()->getAccounts()->twitch.getCurrent()->getUserId());
    this->sevenTvToken_.clear();
    this->sevenTvLoaded_ = false;
    this->sevenTvBadges_.clear();
    this->sevenTvPaints_.clear();
    this->setStatus({});
    this->rebuildContent();
}

void TwitchBadgePickerDialog::selectSevenTv(bool paint, const QString &id)
{
    if (this->sevenTvUserId_.isEmpty())
    {
        return;
    }

    auto &active =
        paint ? this->sevenTvActivePaint_ : this->sevenTvActiveBadge_;
    const auto previous = active;
    active = id;
    this->actionInFlight_ = true;
    this->rebuildContent();

    const auto value =
        id.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(id);
    const QPointer<TwitchBadgePickerDialog> self = this;
    this->sevenTvRequest(
        QString::fromLatin1(paint ? SEVENTV_SET_PAINT_MUTATION
                                  : SEVENTV_SET_BADGE_MUTATION),
        {{"id", this->sevenTvUserId_}, {paint ? "paintId" : "badgeId", value}},
        [self, paint, id](const QJsonObject &) {
            self->actionInFlight_ = false;
            QString name;
            if (paint)
            {
                for (const auto &p : std::as_const(self->sevenTvPaints_))
                {
                    if (p.id == id)
                    {
                        name = p.name;
                    }
                }
            }
            else
            {
                for (const auto &b : std::as_const(self->sevenTvBadges_))
                {
                    if (b.id == id)
                    {
                        name = b.title;
                    }
                }
            }
            const auto what =
                paint ? QStringLiteral("paint") : QStringLiteral("badge");
            if (id.isEmpty())
            {
                self->channel_->addSystemMessage(
                    QStringLiteral("7TV %1 removed.").arg(what));
            }
            else
            {
                self->channel_->addSystemMessage(
                    QStringLiteral("7TV %1 set to: %2").arg(what, name));
            }
            self->rebuildContent();
        },
        [self, paint, previous](const QString &error) {
            self->actionInFlight_ = false;
            (paint ? self->sevenTvActivePaint_ : self->sevenTvActiveBadge_) =
                previous;
            self->setStatus(error, true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::loadJiltv(bool force)
{
    if (this->jiltvLoading_ || (this->jiltvLoaded_ && !force))
    {
        return;
    }

    this->jiltvLoading_ = true;
    this->setStatus("Loading JilTV...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    JiltvAuth::instance().load(this, [self] {
        if (!self)
        {
            return;
        }
        if (!JiltvAuth::instance().signedIn())
        {
            self->jiltvLoading_ = false;
            self->setStatus({});
            self->rebuildContent();
            return;
        }

        JiltvAuth::instance().graphql(
            QString::fromLatin1(JILTV_INVENTORY_QUERY), {},
            [self](const QJsonObject &data) {
                if (!self)
                {
                    return;
                }
                self->jiltvLoading_ = false;
                const auto user =
                    data.value("viewer").toObject().value("user").toObject();
                const auto idOf = [&](const char *key) {
                    return user.value(key).toObject().value("id").toString();
                };
                self->jiltvActivePaint_ = idOf("paint");
                self->jiltvActiveBadge_ = idOf("badge");
                self->jiltvActiveFrame_ = idOf("decoration");
                self->jiltvActiveFont_ = idOf("font");

                // Paints and fonts come as id and name.
                const auto readNamed = [&](const char *list, const char *key) {
                    const auto grants = user.value(list).toArray();
                    QVector<SevenTvPaint> out;
                    out.reserve(grants.size());
                    for (const auto &value : grants)
                    {
                        const auto item =
                            value.toObject().value(key).toObject();
                        const auto id = item.value("id").toString();
                        if (!id.isEmpty())
                        {
                            out.push_back(
                                {.id = id,
                                 .name = item.value("name").toString()});
                        }
                    }
                    return out;
                };
                self->jiltvPaints_ = readNamed("ownedPaints", "paint");
                self->jiltvFonts_ = readNamed("ownedFonts", "font");

                // Badges and frames come as one image each.
                const auto readImages = [](const QJsonArray &grants,
                                           const char *key) {
                    QVector<GqlBadge> out;
                    for (const auto &value : grants)
                    {
                        const auto item =
                            value.toObject().value(key).toObject();
                        const auto id = item.value("id").toString();
                        const auto image = item.value("imageUrl").toString();
                        if (id.isEmpty() || image.isEmpty())
                        {
                            continue;
                        }
                        out.push_back({
                            .id = id,
                            .setID = id,
                            .title = item.value("name").toString(),
                            .image1x = image,
                            .image2x = image,
                            .image4x = image,
                        });
                    }
                    return out;
                };
                self->jiltvBadges_ =
                    readImages(user.value("ownedBadges").toArray(), "badge");
                self->jiltvFrames_ = readImages(
                    user.value("ownedDecorations").toArray(), "decoration");

                self->jiltvLoaded_ = true;
                self->setStatus({});
                self->rebuildContent();
            },
            [self](const QString &error) {
                if (!self)
                {
                    return;
                }
                self->jiltvLoading_ = false;
                self->setStatus(error, true);
                self->rebuildContent();
            });
    });
}

void TwitchBadgePickerDialog::rebuildJiltv()
{
    const auto kind = this->view_;
    const bool connected = JiltvAuth::instance().signedIn();

    QString titleText;
    QString what;
    if (kind == View::JiltvPaints)
    {
        titleText = "JilTV paint";
        what = "paint";
    }
    else if (kind == View::JiltvBadges)
    {
        titleText = "JilTV badge";
        what = "badge";
    }
    else if (kind == View::JiltvFonts)
    {
        titleText = "JilTV font";
        what = "font";
    }
    else
    {
        titleText = "JilTV frame";
        what = "frame";
    }

    auto *headerRow = new QWidget(this->contentWidget_);
    auto *header = new QHBoxLayout(headerRow);
    header->setContentsMargins(0, 0, 0, 0);
    auto *texts = new QVBoxLayout();
    texts->setSpacing(0);
    auto *title = new QLabel(titleText, this->contentWidget_);
    title->setObjectName("TwitchBadgePickerSectionLabel");
    texts->addWidget(title);
    QString hintText;
    if (!connected)
    {
        hintText =
            QStringLiteral("Sign in with JilTV to choose a %1.").arg(what);
    }
    else if (kind == View::JiltvFrames)
    {
        hintText = "Choose the frame around your JilTV profile picture.";
    }
    else if (kind == View::JiltvFonts)
    {
        hintText = "Choose the font your name is written in. It goes with "
                   "any paint.";
    }
    else
    {
        hintText = QStringLiteral("Choose one of your JilTV %1s.").arg(what);
    }
    auto *hint = new QLabel(hintText, this->contentWidget_);
    hint->setWordWrap(true);
    texts->addWidget(hint);
    header->addLayout(texts, 1);
    auto *connectButton =
        new QPushButton(connected ? "Sign out" : "Sign in", headerRow);
    connectButton->setCursor(Qt::PointingHandCursor);
    connectButton->setEnabled(!this->jiltvLoading_ && !this->actionInFlight_);
    QObject::connect(connectButton, &QPushButton::clicked, this,
                     [this, connected] {
                         // Later: both rebuild the content, which deletes this
                         // button.
                         QTimer::singleShot(0, this, [this, connected] {
                             if (connected)
                             {
                                 this->signOutJiltv();
                             }
                             else
                             {
                                 this->signInJiltv();
                             }
                         });
                     });
    header->addWidget(connectButton, 0, Qt::AlignTop);
    this->contentLayout_->addWidget(headerRow);

    if (!connected || this->jiltvLoading_ || !this->jiltvLoaded_)
    {
        return;
    }

    const auto needle = this->searchQuery_.trimmed();

    if (kind == View::JiltvPaints || kind == View::JiltvFonts)
    {
        // Your name in each paint or font, two per row.
        const bool fonts = kind == View::JiltvFonts;
        auto user = getApp()->getAccounts()->twitch.getCurrent();
        const auto userName = user->getUserName();
        auto userColor = user->color();
        if (!userColor.isValid())
        {
            userColor = this->theme->window.text;
        }

        auto *list = new QWidget(this->contentWidget_);
        auto *paintGrid = new QGridLayout(list);
        paintGrid->setContentsMargins(0, 0, 0, 0);
        paintGrid->setSpacing(BADGE_GRID_SPACING);
        constexpr int paintColumns = 2;
        int paintIndex = 0;
        const auto addPaint = [&](const QString &id, const QString &name) {
            QPushButton *tile = nullptr;
            if (fonts)
            {
                // In the paint worn now: a font goes with any paint.
                auto *fontTile =
                    new FontTileButton(id, name, this->jiltvActivePaint_,
                                       userName, userColor, list);
                fontTile->setSelected(id == this->jiltvActiveFont_);
                tile = fontTile;
            }
            else
            {
                auto *paintTile = new PaintTileButton(id, name, userName,
                                                      userColor, list, true);
                paintTile->setSelected(id == this->jiltvActivePaint_);
                tile = paintTile;
            }
            tile->setEnabled(!this->actionInFlight_);
            QObject::connect(tile, &QPushButton::clicked, this,
                             [this, kind, id] {
                                 this->selectJiltv(kind, id);
                             });
            paintGrid->addWidget(tile, paintIndex / paintColumns,
                                 paintIndex % paintColumns);
            ++paintIndex;
        };
        if (needle.isEmpty())
        {
            addPaint({}, fonts ? "No font" : "No paint");
        }
        int shown = 0;
        for (const auto &item :
             std::as_const(fonts ? this->jiltvFonts_ : this->jiltvPaints_))
        {
            if (item.name.contains(needle, Qt::CaseInsensitive))
            {
                addPaint(item.id, item.name);
                ++shown;
            }
        }
        if (shown == 0 && !needle.isEmpty())
        {
            this->contentLayout_->addWidget(
                makeEmptyListLabel(QStringLiteral("No matching %1s.").arg(what),
                                   this->contentWidget_));
            return;
        }
        this->contentLayout_->addWidget(list);
        return;
    }

    const auto &items =
        kind == View::JiltvBadges ? this->jiltvBadges_ : this->jiltvFrames_;
    const auto &active = kind == View::JiltvBadges ? this->jiltvActiveBadge_
                                                   : this->jiltvActiveFrame_;

    const int gridColumns =
        this->badgeGridColumns(kind == View::JiltvFrames ? FRAME_TILE_SIZE : 0);
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);
    int row = 0;
    int col = 0;
    const auto next = [&] {
        if (++col >= gridColumns)
        {
            col = 0;
            ++row;
        }
    };

    if (needle.isEmpty())
    {
        auto *noneTile =
            new NoBadgeTileButton(gridWidget, kind == View::JiltvFrames);
        noneTile->setToolTip(QStringLiteral("No JilTV %1").arg(what));
        noneTile->setEnabled(!this->actionInFlight_);
        noneTile->setSelected(active.isEmpty());
        QObject::connect(noneTile, &QPushButton::clicked, this, [this, kind] {
            this->selectJiltv(kind, {});
        });
        grid->addWidget(noneTile, row, col);
        next();
    }

    int shown = 0;
    for (const auto &item : items)
    {
        if (!badgeMatchesSearch(item, needle))
        {
            continue;
        }
        QPushButton *tile = nullptr;
        if (kind == View::JiltvFrames)
        {
            auto *frameTile = new FrameTileButton(
                item,
                [this] {
                    return this->ownAvatar_;
                },
                this->jiltvFrameImage(item.id), gridWidget);
            frameTile->setSelected(item.id == active);
            tile = frameTile;
        }
        else
        {
            auto *badgeTile = new BadgeTileButton(item, gridWidget);
            badgeTile->setSelected(item.id == active);
            tile = badgeTile;
        }
        tile->setEnabled(!this->actionInFlight_);
        QObject::connect(tile, &QPushButton::clicked, this,
                         [this, kind, id = item.id] {
                             this->selectJiltv(kind, id);
                         });
        grid->addWidget(tile, row, col);
        ++shown;
        next();
    }

    if (shown == 0 && !needle.isEmpty())
    {
        this->contentLayout_->addWidget(
            makeEmptyListLabel(QStringLiteral("No matching %1s.").arg(what),
                               this->contentWidget_));
        return;
    }
    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::signInJiltv()
{
    // The popup deletes itself when it loses focus, which the sign-in window
    // and the browser take. Keep it open meanwhile.
    const auto deactivateAction = this->windowDeactivateAction;
    this->windowDeactivateAction = WindowDeactivateAction::Nothing;
    const QPointer<TwitchBadgePickerDialog> self = this;

    QString failure;
    const bool accepted = showJiltvSignIn(nullptr, failure);
    if (!self)
    {
        return;
    }
    this->windowDeactivateAction = deactivateAction;
    this->activateWindow();
    if (!accepted)
    {
        if (!failure.isEmpty())
        {
            this->setStatus(failure, true);
            this->rebuildContent();
        }
        return;
    }

    this->setStatus({});
    this->loadJiltv(true);
    // Other clients see the personal emotes and cosmetics from now on
    Jiltv::instance().updatePresence();
}

ImagePtr TwitchBadgePickerDialog::jiltvFrameImage(const QString &id) const
{
    if (id.isEmpty())
    {
        return nullptr;
    }
    if (auto image = Jiltv::instance().frameById(id))
    {
        return image;
    }
    // Not in the catalog (yet): the image from the inventory
    for (const auto &frame : this->jiltvFrames_)
    {
        if (frame.id == id)
        {
            return Jiltv::frameImage(frame.image1x);
        }
    }
    return nullptr;
}

ImagePtr TwitchBadgePickerDialog::previewFrame() const
{
    // The one picked here once JilTV is loaded, else what JilTV says the
    // user wears
    if (this->jiltvLoaded_)
    {
        return this->jiltvFrameImage(this->jiltvActiveFrame_);
    }
    return Jiltv::instance().frame(
        getApp()->getAccounts()->twitch.getCurrent()->getUserName());
}

void TwitchBadgePickerDialog::loadOwnAvatar()
{
    const auto user = getApp()->getAccounts()->twitch.getCurrent();
    if (user->isAnon())
    {
        return;
    }
    const QPointer<TwitchBadgePickerDialog> self = this;
    getHelix()->getUserById(
        user->getUserId(),
        [self](const HelixUser &helixUser) {
            if (!self || helixUser.profileImageUrl.isEmpty())
            {
                return;
            }
            self->ownAvatar_ = Image::fromUrl(Url{helixUser.profileImageUrl});
            if (self->previewAvatar_ != nullptr)
            {
                self->previewAvatar_->update();
            }
            if (self->view_ == View::JiltvFrames)
            {
                self->rebuildContent();
            }
        },
        [] {});
}

void TwitchBadgePickerDialog::signOutJiltv()
{
    JiltvAuth::instance().signOut();
    this->jiltvLoaded_ = false;
    this->jiltvPaints_.clear();
    this->jiltvBadges_.clear();
    this->jiltvFrames_.clear();
    this->jiltvFonts_.clear();
    this->setStatus({});
    this->rebuildContent();
}

void TwitchBadgePickerDialog::selectJiltv(View kind, const QString &id)
{
    QString *active = &this->jiltvActiveFrame_;
    const char *mutation = JILTV_EQUIP_FRAME_MUTATION;
    QString what = QStringLiteral("frame");
    if (kind == View::JiltvPaints)
    {
        active = &this->jiltvActivePaint_;
        mutation = JILTV_EQUIP_PAINT_MUTATION;
        what = QStringLiteral("paint");
    }
    else if (kind == View::JiltvBadges)
    {
        active = &this->jiltvActiveBadge_;
        mutation = JILTV_EQUIP_BADGE_MUTATION;
        what = QStringLiteral("badge");
    }
    else if (kind == View::JiltvFonts)
    {
        active = &this->jiltvActiveFont_;
        mutation = JILTV_EQUIP_FONT_MUTATION;
        what = QStringLiteral("font");
    }

    const auto previous = *active;
    *active = id;
    this->actionInFlight_ = true;
    this->rebuildContent();

    QString name;
    if (kind == View::JiltvPaints || kind == View::JiltvFonts)
    {
        for (const auto &p :
             std::as_const(kind == View::JiltvFonts ? this->jiltvFonts_
                                                    : this->jiltvPaints_))
        {
            if (p.id == id)
            {
                name = p.name;
            }
        }
    }
    else
    {
        const auto &items =
            kind == View::JiltvBadges ? this->jiltvBadges_ : this->jiltvFrames_;
        for (const auto &item : items)
        {
            if (item.id == id)
            {
                name = item.title;
            }
        }
    }

    const auto value =
        id.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(id);
    const QPointer<TwitchBadgePickerDialog> self = this;
    JiltvAuth::instance().graphql(
        QString::fromLatin1(mutation), {{"id", value}},
        [self, id, what, name](const QJsonObject &) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            // Show it here right away; others get it from the live
            // cosmetics updates.
            Jiltv::instance().setWorn(
                getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
                self->jiltvActivePaint_, self->jiltvActiveBadge_,
                self->jiltvActiveFrame_, std::nullopt, std::nullopt,
                self->jiltvActiveFont_);
            self->updatePreview();
            if (id.isEmpty())
            {
                self->channel_->addSystemMessage(
                    QStringLiteral("JilTV %1 removed.").arg(what));
            }
            else
            {
                self->channel_->addSystemMessage(
                    QStringLiteral("JilTV %1 set to: %2").arg(what, name));
            }
            self->rebuildContent();
        },
        [self, kind, previous](const QString &error) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            if (kind == View::JiltvPaints)
            {
                self->jiltvActivePaint_ = previous;
            }
            else if (kind == View::JiltvBadges)
            {
                self->jiltvActiveBadge_ = previous;
            }
            else if (kind == View::JiltvFonts)
            {
                self->jiltvActiveFont_ = previous;
            }
            else
            {
                self->jiltvActiveFrame_ = previous;
            }
            if (!JiltvAuth::instance().signedIn())
            {
                self->jiltvLoaded_ = false;
            }
            self->setStatus(error, true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::dankChatRequest(
    const std::optional<QJsonObject> &put,
    const std::function<void(const QJsonObject &)> &onData,
    const std::function<void(const QString &)> &onError)
{
    const QPointer<TwitchBadgePickerDialog> self = this;
    auto request =
        NetworkRequest(QUrl(QString::fromLatin1(put ? DANKCHAT_BADGE_URL
                                                    : DANKCHAT_ACCOUNT_URL)),
                       put ? NetworkRequestType::Put : NetworkRequestType::Get)
            .header("Cookie", "q_session=" + this->dankChatCookie_.toUtf8())
            // the site's own requests send this; without it a signed out
            // request is sent to the Twitch login instead of being refused
            .header("X-Requested-With", "JavaScript")
            .header("Accept", "application/json")
            .timeout(15000);
    if (put)
    {
        request = std::move(request).json(*put);
    }
    std::move(request)
        .onSuccess([self, onData, onError](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            const auto account = result.parseJson();
            if (!account.contains(QStringLiteral("twitchId")))
            {
                // the login page instead of the account
                onError(QStringLiteral(
                    "Your DankChat login expired. Connect it again."));
                return;
            }
            onData(account);
        })
        .onError([self, onError](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            if (result.status() == 401 || result.status() == 499)
            {
                onError(QStringLiteral(
                    "Your DankChat login expired. Connect it again."));
                return;
            }
            const auto message = result.parseJson().value("message").toString();
            onError(message.isEmpty() ? result.formatError() : message);
        })
        .execute();
}

void TwitchBadgePickerDialog::applyDankChatAccount(const QJsonObject &account)
{
    this->dankChatBadges_.clear();
    const auto badges = account.value(QStringLiteral("badges")).toArray();
    for (const auto &value : badges)
    {
        const auto badge = value.toObject();
        this->dankChatBadges_.push_back({
            .id = badge.value(QStringLiteral("id")).toString(),
            .title = badge.value(QStringLiteral("title")).toString(),
            .url = badge.value(QStringLiteral("url")).toString(),
        });
    }
    const auto choice = account.value(QStringLiteral("choice")).toObject();
    const auto type = choice.value(QStringLiteral("type")).toString();
    if (type == u"badge")
    {
        this->dankChatChoice_ = QStringLiteral("badge:") +
                                choice.value(QStringLiteral("id")).toString();
    }
    else if (type == u"hidden")
    {
        this->dankChatChoice_ = QStringLiteral("hidden");
    }
    else
    {
        this->dankChatChoice_ = QStringLiteral("automatic");
    }
    this->dankChatLoaded_ = true;
}

void TwitchBadgePickerDialog::loadDankChat(bool force)
{
    if (this->dankChatLoading_ || (this->dankChatLoaded_ && !force))
    {
        return;
    }

    const auto twitchUserId =
        getApp()->getAccounts()->twitch.getCurrent()->getUserId();

    // The cookie is read from the credential store once.
    if (!this->dankChatCookieRead_)
    {
        this->dankChatLoading_ = true;
        this->setStatus("Loading DankChat...");
        this->rebuildContent();
        Credentials::instance().get(
            QString::fromLatin1(DANKCHAT_CREDENTIAL_PROVIDER), twitchUserId,
            this, [this](const QString &cookie) {
                this->dankChatCookieRead_ = true;
                this->dankChatCookie_ = cookie;
                this->dankChatLoading_ = false;
                this->setStatus({});
                this->loadDankChat(true);
            });
        return;
    }

    if (this->dankChatCookie_.isEmpty())
    {
        this->rebuildContent();
        return;
    }

    this->dankChatLoading_ = true;
    this->setStatus("Loading DankChat badges...");
    this->rebuildContent();
    this->dankChatRequest(
        std::nullopt,
        [this](const QJsonObject &account) {
            this->dankChatLoading_ = false;
            this->applyDankChatAccount(account);
            this->setStatus({});
            this->rebuildContent();
        },
        [this](const QString &error) {
            this->dankChatLoading_ = false;
            this->dankChatLoaded_ = false;
            this->setStatus(error, true);
            this->rebuildContent();
        });
}

void TwitchBadgePickerDialog::rebuildDankChat()
{
    const bool connected = !this->dankChatCookie_.isEmpty();

    // Title, hint and the connect button, like for BTTV.
    auto *headerRow = new QWidget(this->contentWidget_);
    auto *header = new QHBoxLayout(headerRow);
    header->setContentsMargins(0, 0, 0, 0);
    auto *texts = new QVBoxLayout();
    texts->setSpacing(0);
    auto *title = new QLabel("DankChat badge", this->contentWidget_);
    title->setObjectName("TwitchBadgePickerSectionLabel");
    texts->addWidget(title);
    auto *hint = new QLabel(
        connected ? "Choose the badge everyone sees. Automatic shows your "
                    "first one."
                  : "Connect DankChat to choose your badge.",
        this->contentWidget_);
    hint->setWordWrap(true);
    texts->addWidget(hint);
    header->addLayout(texts, 1);
    auto *connectButton =
        new QPushButton(connected ? "Disconnect" : "Connect", headerRow);
    connectButton->setCursor(Qt::PointingHandCursor);
    connectButton->setEnabled(!this->dankChatLoading_ &&
                              !this->actionInFlight_);
    QObject::connect(connectButton, &QPushButton::clicked, this,
                     [this, connected] {
                         // Later: both rebuild the content, which deletes this
                         // button.
                         QTimer::singleShot(0, this, [this, connected] {
                             if (connected)
                             {
                                 this->disconnectDankChat();
                             }
                             else
                             {
                                 this->connectDankChat();
                             }
                         });
                     });
    header->addWidget(connectButton, 0, Qt::AlignTop);
    this->contentLayout_->addWidget(headerRow);

    if (!connected || this->dankChatLoading_ || !this->dankChatLoaded_)
    {
        return;
    }
    if (this->dankChatBadges_.isEmpty())
    {
        this->contentLayout_->addWidget(
            makeEmptyListLabel(QStringLiteral("You have no DankChat badges."),
                               this->contentWidget_));
        return;
    }

    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);
    const int columns = this->badgeGridColumns();
    int index = 0;
    const auto place = [&](QWidget *tile) {
        grid->addWidget(tile, index / columns, index % columns);
        ++index;
    };
    const auto tileOf = [&](const DankChatBadgeOption &badge,
                            const QString &tooltip) {
        GqlBadge tileBadge;
        tileBadge.id = badge.id;
        tileBadge.setID = badge.id;
        tileBadge.title = tooltip;
        tileBadge.image1x = badge.url;
        tileBadge.image2x = badge.url;
        tileBadge.image4x = badge.url;
        return new BadgeTileButton(tileBadge, gridWidget);
    };

    // Wearing no badge
    auto *noneTile = new NoBadgeTileButton(gridWidget);
    noneTile->setToolTip(QStringLiteral("No DankChat badge"));
    noneTile->setSelected(this->dankChatChoice_ == u"hidden");
    noneTile->setEnabled(!this->actionInFlight_);
    if (this->dankChatChoice_ != u"hidden")
    {
        QObject::connect(noneTile, &QPushButton::clicked, this, [this] {
            this->selectDankChat(QJsonObject{{"type", "hidden"}},
                                 QStringLiteral("No DankChat badge"));
        });
    }
    place(noneTile);

    // The site's "Automatic": the first badge, chosen by DankChat
    auto *automaticTile = tileOf(this->dankChatBadges_.front(),
                                 QStringLiteral("Automatic (%1)")
                                     .arg(this->dankChatBadges_.front().title));
    automaticTile->setSelected(this->dankChatChoice_ == u"automatic");
    automaticTile->setEnabled(!this->actionInFlight_);
    if (this->dankChatChoice_ != u"automatic")
    {
        QObject::connect(automaticTile, &QPushButton::clicked, this, [this] {
            this->selectDankChat(QJsonObject{{"type", "automatic"}},
                                 QStringLiteral("Automatic"));
        });
    }
    place(automaticTile);

    for (const auto &badge : std::as_const(this->dankChatBadges_))
    {
        const auto key = QStringLiteral("badge:") + badge.id;
        auto *tile = tileOf(badge, badge.title);
        tile->setSelected(this->dankChatChoice_ == key);
        tile->setEnabled(!this->actionInFlight_);
        if (this->dankChatChoice_ != key)
        {
            QObject::connect(tile, &QPushButton::clicked, this,
                             [this, id = badge.id, name = badge.title] {
                                 this->selectDankChat(
                                     QJsonObject{{"type", "badge"}, {"id", id}},
                                     name);
                             });
        }
        place(tile);
    }
    this->contentLayout_->addWidget(gridWidget);
}

void TwitchBadgePickerDialog::connectDankChat()
{
    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto cookie = this->askForToken(
        QStringLiteral("DankChat"), {}, QString::fromLatin1(DANKCHAT_SITE_URL),
        QStringLiteral(
            "1. Click \"Open DankChat\" and sign in there with Twitch.\n"
            "2. Open the developer tools (F12) and go to Application, then "
            "Cookies, then https://dank.chat.\n"
            "3. Copy the value of q_session and paste it below.\n\n"
            "It stays on this device. DankChat signs you out after about 30 "
            "days; then connect it again."),
        QStringLiteral("Value of q_session"));
    if (!self || !cookie)
    {
        return;
    }

    auto value = *cookie;
    // pasted together with its name
    if (value.startsWith(QStringLiteral("q_session=")))
    {
        value = value.mid(QStringLiteral("q_session=").size());
    }
    this->dankChatCookie_ = value;
    this->dankChatCookieRead_ = true;
    Credentials::instance().set(
        QString::fromLatin1(DANKCHAT_CREDENTIAL_PROVIDER),
        getApp()->getAccounts()->twitch.getCurrent()->getUserId(), value);
    this->setStatus({});
    this->loadDankChat(true);
}

void TwitchBadgePickerDialog::disconnectDankChat()
{
    Credentials::instance().erase(
        QString::fromLatin1(DANKCHAT_CREDENTIAL_PROVIDER),
        getApp()->getAccounts()->twitch.getCurrent()->getUserId());
    this->dankChatCookie_.clear();
    this->dankChatLoaded_ = false;
    this->dankChatBadges_.clear();
    this->dankChatChoice_.clear();
    this->setStatus({});
    this->rebuildContent();
}

void TwitchBadgePickerDialog::selectDankChat(const QJsonObject &choice,
                                             const QString &title)
{
    if (this->actionInFlight_)
    {
        return;
    }
    this->actionInFlight_ = true;
    this->setStatus({});
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    this->dankChatRequest(
        choice,
        [self, title](const QJsonObject &account) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->applyDankChatAccount(account);
            self->channel_->addSystemMessage(
                QStringLiteral("DankChat badge set to: %1").arg(title));
            // the chat shows the new badge once DankChat's list has it
            if (auto *badges = getApp()->getDankChatBadges())
            {
                badges->load(
                    [userId = account.value("twitchId").toString()](bool ok) {
                        if (ok)
                        {
                            WindowManager::notifyBadgesUpdated(userId);
                        }
                    });
            }
            self->rebuildContent();
        },
        [self](const QString &error) {
            if (!self)
            {
                return;
            }
            self->actionInFlight_ = false;
            self->setStatus(
                QStringLiteral("Could not change the DankChat badge: %1")
                    .arg(error),
                true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::bttvRequest(
    const QString &path, const std::optional<QJsonObject> &patch,
    const std::function<void(const QJsonObject &)> &onData,
    const std::function<void(const QString &)> &onError)
{
    const QPointer<TwitchBadgePickerDialog> self = this;
    auto request =
        NetworkRequest(
            QUrl(QString::fromLatin1(BTTV_API_URL) + path),
            patch ? NetworkRequestType::Patch : NetworkRequestType::Get)
            .header("Authorization", "Bearer " + this->bttvToken_.toUtf8())
            .header("Accept", "application/json")
            .timeout(15000);
    if (patch)
    {
        request = std::move(request).json(*patch);
    }
    std::move(request)
        .onSuccess([self, onData](const NetworkResult &result) {
            if (self)
            {
                onData(result.parseJson());
            }
        })
        .onError([self, onError](const NetworkResult &result) {
            if (!self)
            {
                return;
            }
            if (result.status() == 401)
            {
                onError(QStringLiteral(
                    "Your BetterTTV connection expired. Connect it again."));
                return;
            }
            const auto message = result.parseJson().value("message").toString();
            onError(message.isEmpty() ? result.formatError() : message);
        })
        .execute();
}

void TwitchBadgePickerDialog::loadBttv(bool force)
{
    BttvUsernameEffects::instance().refresh();

    if (this->bttvLoading_ || (this->bttvLoaded_ && !force))
    {
        return;
    }

    const auto twitchUserId =
        getApp()->getAccounts()->twitch.getCurrent()->getUserId();

    // The token is read from the credential store once.
    if (!this->bttvTokenRead_)
    {
        this->bttvLoading_ = true;
        this->setStatus("Loading BetterTTV...");
        this->rebuildContent();
        Credentials::instance().get(
            QString::fromLatin1(BTTV_CREDENTIAL_PROVIDER), twitchUserId, this,
            [this](const QString &token) {
                this->bttvTokenRead_ = true;
                this->bttvToken_ = token;
                this->bttvLoading_ = false;
                this->setStatus({});
                this->loadBttv(true);
            });
        return;
    }

    if (this->bttvToken_.isEmpty())
    {
        this->rebuildContent();
        return;
    }

    this->bttvLoading_ = true;
    this->setStatus("Loading BetterTTV badges...");
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto fail = [self](const QString &error) {
        self->bttvLoading_ = false;
        self->setStatus(error, true);
        self->rebuildContent();
    };
    this->bttvRequest(
        QStringLiteral("account"), std::nullopt,
        [self, twitchUserId, fail](const QJsonObject &account) {
            // Only use a BetterTTV account that belongs to the current
            // Twitch account.
            const auto providerId = account.value("providerId").toString();
            if (!providerId.isEmpty() && providerId != twitchUserId)
            {
                fail(QStringLiteral("This BetterTTV connection belongs to a "
                                    "different Twitch account."));
                return;
            }
            self->bttvBadgeShown_ = account.value("subscriptionBadge").toBool();
            self->bttvBadgeId_ =
                account.value("subscriptionBadgeId").toString();
            self->bttvEffect_ = account.value("usernameEffect").toString();
            BttvUsernameEffects::instance().setUserEffect(
                getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
                self->bttvEffect_);

            self->bttvRequest(
                QString::fromLatin1(BTTV_BADGE_PATH) +
                    QStringLiteral("/eligibility"),
                std::nullopt,
                [self, fail](const QJsonObject &eligibility) {
                    // They come with the latest one first.
                    self->bttvBadges_.clear();
                    const auto list =
                        eligibility.value("eligibleBadges").toArray();
                    for (const auto &value : list)
                    {
                        const auto badge = value.toObject();
                        const auto id = badge.value("badgeId").toString();
                        const auto url = badge.value("badgeUrl").toString();
                        if (id.isEmpty() || url.isEmpty())
                        {
                            continue;
                        }
                        GqlBadge tileBadge;
                        tileBadge.id = id;
                        tileBadge.setID = id;
                        tileBadge.image1x = url;
                        tileBadge.image2x = url;
                        tileBadge.image4x = url;
                        self->bttvBadges_.push_front(tileBadge);
                    }
                    for (qsizetype i = 0; i < self->bttvBadges_.size(); ++i)
                    {
                        self->bttvBadges_[i].title =
                            QStringLiteral("BetterTTV Pro badge %1").arg(i + 1);
                    }

                    const auto next = eligibility.value("nextBadgeUnlocksAt");
                    self->bttvNextUnlock_ =
                        next.isDouble()
                            ? QDateTime::fromMSecsSinceEpoch(
                                  static_cast<qint64>(next.toDouble()))
                            : QDateTime::fromString(next.toString(),
                                                    Qt::ISODateWithMs);

                    self->bttvRequest(
                        QString::fromLatin1(BTTV_EFFECT_PATH) +
                            QStringLiteral("/eligibility"),
                        std::nullopt,
                        [self](const QJsonObject &effects) {
                            self->bttvEffectEligibility_ = effects;
                            self->bttvLoading_ = false;
                            self->bttvLoaded_ = true;
                            self->setStatus({});
                            self->rebuildContent();
                        },
                        fail);
                },
                fail);
        },
        fail);
}

void TwitchBadgePickerDialog::rebuildBttv()
{
    const bool effects = this->view_ == View::BttvEffects;
    const bool connected = !this->bttvToken_.isEmpty();

    // Title, hint and the connect button, like for 7TV.
    auto *headerRow = new QWidget(this->contentWidget_);
    auto *header = new QHBoxLayout(headerRow);
    header->setContentsMargins(0, 0, 0, 0);
    auto *texts = new QVBoxLayout();
    texts->setSpacing(0);
    auto *title = new QLabel(
        effects ? "BetterTTV username effect" : "BetterTTV Pro badge",
        this->contentWidget_);
    title->setObjectName("TwitchBadgePickerSectionLabel");
    texts->addWidget(title);
    QString hintText;
    if (connected)
    {
        hintText = effects ? "Choose how BetterTTV users see your name."
                           : "Choose one of your BetterTTV Pro badges.";
    }
    else
    {
        hintText = effects ? "Connect BetterTTV to choose an effect."
                           : "Connect BetterTTV to choose a badge.";
    }
    auto *hint = new QLabel(hintText, this->contentWidget_);
    hint->setWordWrap(true);
    texts->addWidget(hint);
    header->addLayout(texts, 1);
    auto *connectButton =
        new QPushButton(connected ? "Disconnect" : "Connect", headerRow);
    connectButton->setCursor(Qt::PointingHandCursor);
    connectButton->setEnabled(!this->bttvLoading_ && !this->actionInFlight_);
    QObject::connect(connectButton, &QPushButton::clicked, this,
                     [this, connected] {
                         // Later: both rebuild the content, which deletes this
                         // button.
                         QTimer::singleShot(0, this, [this, connected] {
                             if (connected)
                             {
                                 this->disconnectBttv();
                             }
                             else
                             {
                                 this->connectBttv();
                             }
                         });
                     });
    header->addWidget(connectButton, 0, Qt::AlignTop);
    this->contentLayout_->addWidget(headerRow);

    if (!connected || this->bttvLoading_ || !this->bttvLoaded_)
    {
        return;
    }

    if (effects)
    {
        // Your name with each effect, two per row.
        auto user = getApp()->getAccounts()->twitch.getCurrent();
        const auto userName = user->getUserName();
        auto userColor = user->color();
        if (!userColor.isValid())
        {
            userColor = this->theme->window.text;
        }

        const auto needle = this->searchQuery_.trimmed();
        auto *list = new QWidget(this->contentWidget_);
        auto *effectGrid = new QGridLayout(list);
        effectGrid->setContentsMargins(0, 0, 0, 0);
        effectGrid->setSpacing(BADGE_GRID_SPACING);
        constexpr int effectColumns = 2;
        int effectIndex = 0;
        const auto addEffect = [&](const BttvUsernameEffect *effect) {
            const auto id = effect == nullptr ? QString{} : effect->id;
            auto *tile =
                new BttvEffectTileButton(effect, userName, userColor, list);
            tile->setSelected(id == this->bttvEffect_);
            if (effect == nullptr ||
                this->bttvEffectEligibility_.value(id).toBool())
            {
                tile->setEnabled(!this->actionInFlight_);
                QObject::connect(tile, &QPushButton::clicked, this, [this, id] {
                    this->selectBttvEffect(id);
                });
            }
            else
            {
                // Not unlocked: shown dimmed, with what unlocks it.
                tile->setEnabled(false);
                tile->setToolTip(effect->requirement.isEmpty()
                                     ? QStringLiteral("Locked")
                                     : effect->requirement);
                tile->setLocked(true);
            }
            effectGrid->addWidget(tile, effectIndex / effectColumns,
                                  effectIndex % effectColumns);
            ++effectIndex;
        };
        if (needle.isEmpty())
        {
            addEffect(nullptr);
        }
        // What BetterTTV lists for the account and the page doesn't
        // describe comes last, plain.
        auto catalog = BttvUsernameEffects::instance().effects();
        for (auto it = this->bttvEffectEligibility_.constBegin();
             it != this->bttvEffectEligibility_.constEnd(); ++it)
        {
            const auto id = it.key();
            if (it.value().isBool() &&
                std::ranges::find(catalog, id, &BttvUsernameEffect::id) ==
                    catalog.end())
            {
                catalog.push_back({
                    .id = id,
                    .label = BttvUsernameEffects::labelFromId(id),
                    .requirement = {},
                    .texture = {},
                    .outline = {},
                });
            }
        }
        for (const auto &effect : std::as_const(catalog))
        {
            if (effect.label.contains(needle, Qt::CaseInsensitive))
            {
                addEffect(&effect);
            }
        }
        if (effectIndex == 0)
        {
            delete list;
            this->contentLayout_->addWidget(makeEmptyListLabel(
                QStringLiteral("No matching effects."), this->contentWidget_));
            return;
        }
        this->contentLayout_->addWidget(list);
        return;
    }

    if (this->bttvBadges_.isEmpty())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("This account has no BetterTTV Pro badges."),
            this->contentWidget_));
        return;
    }

    const auto latestId = this->bttvBadges_.constLast().id;
    const bool usesLatest =
        this->bttvBadgeShown_ && this->bttvBadgeId_.isEmpty();
    const auto scale = this->scale();
    auto *latestButton = new BadgePickerToggleSwitch(this->contentWidget_);
    latestButton->setChecked(usesLatest);
    latestButton->setEnabled(!this->actionInFlight_);
    latestButton->updateMetrics(scale);
    QObject::connect(latestButton, &QPushButton::clicked, this,
                     [this, latestId](bool checked) {
                         this->selectBttv(true, checked ? QString{} : latestId);
                     });
    this->contentLayout_->addWidget(
        makeSettingRow("Always use your latest badge", latestButton,
                       this->contentWidget_, scale));

    const int gridColumns = this->badgeGridColumns();
    auto *gridWidget = new QWidget(this->contentWidget_);
    auto *grid = new QGridLayout(gridWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(BADGE_GRID_SPACING);

    auto *noBadgeTile = new NoBadgeTileButton(gridWidget);
    noBadgeTile->setToolTip("No BetterTTV badge");
    noBadgeTile->setEnabled(!this->actionInFlight_);
    noBadgeTile->setSelected(!this->bttvBadgeShown_);
    QObject::connect(noBadgeTile, &QPushButton::clicked, this, [this] {
        this->selectBttv(false, {});
    });
    grid->addWidget(noBadgeTile, 0, 0);

    const auto shownId = usesLatest ? latestId : this->bttvBadgeId_;
    int index = 1;
    for (const auto &badge : std::as_const(this->bttvBadges_))
    {
        auto *tile = new BadgeTileButton(badge, gridWidget);
        tile->setEnabled(!this->actionInFlight_);
        tile->setSelected(this->bttvBadgeShown_ && badge.id == shownId);
        QObject::connect(tile, &QPushButton::clicked, this,
                         [this, id = badge.id] {
                             this->selectBttv(true, id);
                         });
        grid->addWidget(tile, index / gridColumns, index % gridColumns);
        ++index;
    }
    this->contentLayout_->addWidget(gridWidget);

    if (this->bttvNextUnlock_.isValid())
    {
        this->contentLayout_->addWidget(makeEmptyListLabel(
            QStringLiteral("Next badge unlocks on %1.")
                .arg(QLocale().toString(
                    this->bttvNextUnlock_.toLocalTime().date(),
                    QLocale::ShortFormat)),
            this->contentWidget_));
    }
}

void TwitchBadgePickerDialog::connectBttv()
{
    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto token = this->askForToken(
        QStringLiteral("BetterTTV"), QString::fromLatin1(BTTV_TOKEN_COMMAND),
        QStringLiteral("https://betterttv.com/dashboard/pro"));
    if (!self || !token)
    {
        return;
    }

    this->bttvToken_ = *token;
    this->bttvTokenRead_ = true;
    Credentials::instance().set(
        QString::fromLatin1(BTTV_CREDENTIAL_PROVIDER),
        getApp()->getAccounts()->twitch.getCurrent()->getUserId(), *token);
    this->setStatus({});
    this->loadBttv(true);
}

void TwitchBadgePickerDialog::disconnectBttv()
{
    Credentials::instance().erase(
        QString::fromLatin1(BTTV_CREDENTIAL_PROVIDER),
        getApp()->getAccounts()->twitch.getCurrent()->getUserId());
    this->bttvToken_.clear();
    this->bttvLoaded_ = false;
    this->bttvBadges_.clear();
    this->bttvEffect_.clear();
    this->bttvEffectEligibility_ = {};
    this->setStatus({});
    this->rebuildContent();
}

void TwitchBadgePickerDialog::selectBttvEffect(const QString &effect)
{
    if (this->actionInFlight_ || effect == this->bttvEffect_)
    {
        return;
    }

    const auto previous = this->bttvEffect_;
    this->bttvEffect_ = effect;
    this->actionInFlight_ = true;
    this->setStatus({});
    this->rebuildContent();

    auto label = BttvUsernameEffects::labelFromId(effect);
    const auto catalog = BttvUsernameEffects::instance().effects();
    for (const auto &known : catalog)
    {
        if (effect == known.id)
        {
            label = known.label;
        }
    }

    const QPointer<TwitchBadgePickerDialog> self = this;
    this->bttvRequest(
        QString::fromLatin1(BTTV_EFFECT_PATH),
        QJsonObject{{"effect", effect.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                : QJsonValue(effect)}},
        [self, label, effect](const QJsonObject &) {
            self->actionInFlight_ = false;
            BttvUsernameEffects::instance().setUserEffect(
                getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
                effect);
            self->channel_->addSystemMessage(
                label.isEmpty()
                    ? QStringLiteral("BetterTTV username effect removed.")
                    : QStringLiteral("BetterTTV username effect set to: %1")
                          .arg(label));
            self->rebuildContent();
        },
        [self, previous](const QString &error) {
            self->actionInFlight_ = false;
            self->bttvEffect_ = previous;
            self->setStatus(error, true);
            self->rebuildContent();
        });
}

void TwitchBadgePickerDialog::selectBttv(bool show, const QString &badgeId)
{
    if (this->actionInFlight_)
    {
        return;
    }

    const bool previousShown = this->bttvBadgeShown_;
    const auto previousId = this->bttvBadgeId_;
    const bool idChanges = show && badgeId != previousId;
    const bool shownChanges = show != previousShown;
    if (!idChanges && !shownChanges)
    {
        return;
    }

    this->bttvBadgeShown_ = show;
    if (show)
    {
        this->bttvBadgeId_ = badgeId;
    }
    this->actionInFlight_ = true;
    this->setStatus({});
    this->rebuildContent();

    const QPointer<TwitchBadgePickerDialog> self = this;
    const auto path = QString::fromLatin1(BTTV_BADGE_PATH);
    const std::function<void()> done = [self, show, badgeId] {
        self->actionInFlight_ = false;
        QString message;
        if (!show)
        {
            message = QStringLiteral("BetterTTV badge cleared.");
        }
        else if (badgeId.isEmpty())
        {
            message =
                QStringLiteral("BetterTTV badge set to: always the latest");
        }
        else
        {
            QString title;
            for (const auto &badge : std::as_const(self->bttvBadges_))
            {
                if (badge.id == badgeId)
                {
                    title = badge.title;
                }
            }
            message = QStringLiteral("BetterTTV badge set to: %1").arg(title);
        }
        self->channel_->addSystemMessage(message);
        self->rebuildContent();
    };
    const std::function<void(const QString &)> fail =
        [self, previousShown, previousId](const QString &error) {
            self->actionInFlight_ = false;
            self->bttvBadgeShown_ = previousShown;
            self->bttvBadgeId_ = previousId;
            self->setStatus(error, true);
            self->rebuildContent();
        };
    // Which badge and whether it's shown are set one after the other.
    const std::function<void()> setShown = [self, path, show, done, fail] {
        self->bttvRequest(
            path, QJsonObject{{"badge", show}},
            [done](const QJsonObject &) {
                done();
            },
            fail);
    };

    if (!idChanges)
    {
        setShown();
        return;
    }
    this->bttvRequest(
        path,
        QJsonObject{{"badgeId", badgeId.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                  : QJsonValue(badgeId)}},
        [shownChanges, setShown, done](const QJsonObject &) {
            if (shownChanges)
            {
                setShown();
            }
            else
            {
                done();
            }
        },
        fail);
}

QString TwitchBadgePickerDialog::authTokenOrMessage()
{
    QString authError;
    const auto auth = MoltorinoAuth::resolveCurrentUserToken(&authError);
    if (auth.hasToken())
        return auth.token;

    const auto message =
        authError.isEmpty()
            ? MoltorinoAuth::authRequiredMessage("using badge picker")
            : authError;
    this->setStatus(message, true);
    return {};
}

}  // namespace chatterino
