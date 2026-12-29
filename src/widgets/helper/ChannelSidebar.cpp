// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/ChannelSidebar.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/QMagicEnum.hpp"
#include "widgets/helper/ChannelAvatars.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/helper/TabFolder.hpp"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <utility>

namespace {

constexpr int WIDTH = 190;
constexpr int PICTURES_WIDTH = 52;
constexpr int ROW_HEIGHT = 32;
constexpr int PICTURES_ROW_HEIGHT = 42;
constexpr int HEADER_HEIGHT = 28;
constexpr int DIVIDER_HEIGHT = 14;
constexpr int FOOTER_ROW = 34;

}  // namespace

namespace chatterino {

ChannelSidebar::ChannelSidebar(QWidget *parent)
    : BaseWidget(parent)
{
    this->setMouseTracking(true);
    this->setFocusPolicy(Qt::NoFocus);
    this->signalHolder_.managedConnect(getApp()->getWindows()->layoutRequested,
                                       [this](Channel *) {
                                           if (this->isVisible())
                                           {
                                               this->update();
                                           }
                                       });
    getSettings()->tabSidebarHideOffline.connect(
        [this] {
            this->rebuild();
        },
        this->signalHolder_, false);
}

int ChannelSidebar::px(double value) const
{
    return static_cast<int>(value * this->scale());
}

int ChannelSidebar::preferredWidth(bool onlyPictures) const
{
    return this->px(onlyPictures ? PICTURES_WIDTH : WIDTH);
}

int ChannelSidebar::footerHeight() const
{
    return this->px(this->onlyPictures_ ? 3 * FOOTER_ROW : FOOTER_ROW) +
           this->px(8);
}

int ChannelSidebar::maxOffset() const
{
    return std::max(
        0, this->contentHeight_ - (this->height() - this->footerHeight()));
}

void ChannelSidebar::setTabs(std::vector<NotebookTab *> tabs, bool onlyPictures)
{
    this->tabs_ = std::move(tabs);
    this->onlyPictures_ = onlyPictures;
    if (std::ranges::find(this->tabs_, this->pressed_) == this->tabs_.end())
    {
        this->pressed_ = nullptr;
    }
    this->rebuild();
}

void ChannelSidebar::rebuild()
{
    std::vector<NotebookTab *> pinned;
    std::vector<NotebookTab *> live;
    std::vector<NotebookTab *> other;
    std::vector<NotebookTab *> offline;
    std::vector<TabFolder *> folders;
    for (auto *tab : this->tabs_)
    {
        if (auto *folder = tab->folder())
        {
            if (std::ranges::find(folders, folder) == folders.end())
            {
                folders.push_back(folder);
            }
        }
        else if (tab->isPinned())
        {
            pinned.push_back(tab);
        }
        else if (tab->isLive())
        {
            live.push_back(tab);
        }
        else if (tab->pictureChannel() == nullptr)
        {
            other.push_back(tab);
        }
        else
        {
            offline.push_back(tab);
        }
    }

    this->rows_.clear();
    this->hovered_.reset();
    int y = this->px(4);
    auto add = [&](RowType type, const QString &title, NotebookTab *tab,
                   int height) {
        this->rows_.push_back({
            .type = type,
            .title = title,
            .tab = tab,
            .top = y,
            .height = this->px(height),
        });
        y += this->px(height);
    };
    const auto rowHeight =
        this->onlyPictures_ ? PICTURES_ROW_HEIGHT : ROW_HEIGHT;
    auto addSection = [&](const QString &title,
                          const std::vector<NotebookTab *> &tabs) {
        if (tabs.empty())
        {
            return;
        }
        if (!this->onlyPictures_)
        {
            add(RowType::Header,
                QStringLiteral("%1  %2").arg(title).arg(tabs.size()), nullptr,
                HEADER_HEIGHT);
        }
        else if (!this->rows_.empty())
        {
            add(RowType::Header, {}, nullptr, DIVIDER_HEIGHT);
        }
        for (auto *tab : tabs)
        {
            add(RowType::Tab, {}, tab, rowHeight);
        }
    };
    addSection(QStringLiteral("Pinned"), pinned);
    if (!folders.empty() && !this->rows_.empty())
    {
        add(RowType::Header, {}, nullptr, DIVIDER_HEIGHT);
    }
    for (auto *folder : folders)
    {
        add(RowType::Folder, folder->name(), nullptr, rowHeight);
        this->rows_.back().folder = folder;
        for (auto *tab : folder->tabs())
        {
            if (!folder->collapsed() || tab->isSelected())
            {
                add(RowType::Tab, {}, tab, rowHeight);
            }
        }
    }
    addSection(QStringLiteral("Live"), live);
    addSection(QStringLiteral("Other"), other);
    if (!offline.empty())
    {
        add(RowType::OfflineHeader,
            QStringLiteral("Offline  %1").arg(offline.size()), nullptr,
            HEADER_HEIGHT);
        for (auto *tab : offline)
        {
            if (!getSettings()->tabSidebarHideOffline || tab->isSelected() ||
                tab->highlightState() == HighlightState::Highlighted)
            {
                add(RowType::Tab, {}, tab, rowHeight);
            }
        }
    }
    this->contentHeight_ = y + this->px(4);
    this->revealSelected();
    this->offset_ = std::clamp(this->offset_, 0, this->maxOffset());
    this->update();
}

void ChannelSidebar::revealSelected()
{
    const auto row = std::ranges::find_if(this->rows_, [](const Row &row) {
        return row.tab != nullptr && row.tab->isSelected();
    });
    if (row == this->rows_.end() || row->tab == this->lastSelected_)
    {
        return;
    }
    this->lastSelected_ = row->tab;
    const auto visible = this->height() - this->footerHeight();
    if (row->top < this->offset_)
    {
        this->offset_ = row->top;
    }
    else if (row->top + row->height > this->offset_ + visible)
    {
        this->offset_ = row->top + row->height - visible;
    }
}

std::optional<size_t> ChannelSidebar::rowAt(const QPoint &position) const
{
    if (!this->rect().contains(position) ||
        position.y() >= this->height() - this->footerHeight())
    {
        return std::nullopt;
    }
    const auto y = position.y() + this->offset_;
    for (size_t i = 0; i < this->rows_.size(); ++i)
    {
        const auto &row = this->rows_[i];
        if (row.type != RowType::Header && y >= row.top &&
            y < row.top + row.height)
        {
            return i;
        }
    }
    return std::nullopt;
}

ChannelSidebar::Action ChannelSidebar::actionAt(const QPoint &position) const
{
    const auto top = this->height() - this->footerHeight() + this->px(4);
    if (!this->rect().contains(position) || position.y() < top)
    {
        return Action::None;
    }
    const auto index =
        this->onlyPictures_
            ? (position.y() - top) / std::max(1, this->px(FOOTER_ROW))
            : position.x() * 3 / std::max(1, this->width());
    switch (index)
    {
        case 0:
            return Action::Search;
        case 1:
            return Action::Add;
        case 2:
            return Action::ToggleWidth;
        default:
            return Action::None;
    }
}

void ChannelSidebar::paintRow(QPainter &painter, const Row &row,
                              bool hovered) const
{
    const auto colors = modernstyle::colors(*this->theme);
    const QRect rect(0, row.top - this->offset_, this->width(), row.height);
    const auto fonts = getApp()->getFonts();

    if (row.type == RowType::Folder)
    {
        this->paintFolder(painter, row, hovered);
        return;
    }
    if (row.type != RowType::Tab)
    {
        painter.setFont(fonts->getFont(FontStyle::UiMedium, this->scale()));
        if (this->onlyPictures_ && row.type == RowType::Header)
        {
            painter.fillRect(QRect(this->px(14), rect.center().y(),
                                   rect.width() - this->px(28), 1),
                             colors.border);
            return;
        }
        painter.setPen(hovered ? colors.text : colors.mutedText);
        if (row.type == RowType::OfflineHeader)
        {
            const auto size = this->px(4);
            const QPointF center(this->onlyPictures_
                                     ? rect.width() / 2.0
                                     : rect.width() - this->px(16),
                                 rect.center().y() + 0.5);
            QPainterPath chevron;
            if (getSettings()->tabSidebarHideOffline)
            {
                chevron.moveTo(center + QPointF(-size / 2.0, -size));
                chevron.lineTo(center + QPointF(size / 2.0, 0));
                chevron.lineTo(center + QPointF(-size / 2.0, size));
            }
            else
            {
                chevron.moveTo(center + QPointF(-size, -size / 2.0));
                chevron.lineTo(center + QPointF(0, size / 2.0));
                chevron.lineTo(center + QPointF(size, -size / 2.0));
            }
            painter.setBrush(Qt::NoBrush);
            painter.drawPath(chevron);
        }
        if (!this->onlyPictures_)
        {
            painter.drawText(rect.adjusted(this->px(14), 0, -this->px(26), 0),
                             Qt::AlignLeft | Qt::AlignVCenter, row.title);
        }
        return;
    }

    const auto *tab = row.tab;
    if (tab->folder() != nullptr)
    {
        painter.fillRect(QRect(this->px(2), rect.top(),
                               std::max(2, this->px(2)), rect.height()),
                         tab->folder()->color());
    }
    const bool selected = tab->isSelected();
    const bool highlighted =
        tab->highlightState() == HighlightState::Highlighted;
    const bool unread =
        highlighted || tab->highlightState() == HighlightState::NewMessage;
    const auto background = QRectF(rect).adjusted(this->px(6), this->px(1),
                                                  -this->px(6), -this->px(1));
    painter.setPen(Qt::NoPen);
    if (tab->hasCustomTabColor())
    {
        auto color = tab->getCustomTabColor();
        color.setAlphaF(selected ? 0.5F : 0.22F);
        painter.setBrush(color);
        painter.drawRoundedRect(background, this->px(8), this->px(8));
    }
    else if (selected || hovered)
    {
        painter.setBrush(selected ? colors.surfaceHover : colors.surface);
        painter.drawRoundedRect(background, this->px(8), this->px(8));
    }

    const auto textColor = selected || unread ? colors.text : colors.mutedText;
    const auto size = this->px(this->onlyPictures_ ? 30 : 22);
    const QRectF picture(
        this->onlyPictures_ ? (rect.width() - size) / 2 : this->px(13),
        rect.top() + (rect.height() - size) / 2.0, size, size);
    painter.setFont(fonts->getFont(FontStyle::UiTabs, this->scale()));
    auto *channel = tab->pictureChannel();
    const auto image = channel == nullptr
                           ? ImagePtr{}
                           : ChannelAvatars::instance().get(channel->getName());
    const auto pixmap = image ? image->pixmapOrLoad() : std::nullopt;
    QPainterPath circle;
    circle.addEllipse(picture);
    if (pixmap)
    {
        painter.save();
        painter.setClipPath(circle);
        if (!selected && !unread && !tab->isLive())
        {
            painter.setOpacity(0.55);
        }
        painter.drawPixmap(picture, *pixmap, pixmap->rect());
        painter.restore();
    }
    else
    {
        painter.fillPath(circle, colors.border);
        painter.setPen(textColor);
        painter.drawText(picture, Qt::AlignCenter,
                         tab->getTitle().left(2).toUpper());
    }

    if (tab->isLive() && getSettings()->showTabLive)
    {
        const auto dot = this->px(8);
        painter.setPen(QPen(colors.base, this->px(2)));
        painter.setBrush(this->theme->tabs.liveIndicator);
        painter.drawEllipse(QRectF(picture.right() - dot + this->px(2),
                                   picture.bottom() - dot + this->px(2), dot,
                                   dot));
    }

    if (highlighted || (unread && this->onlyPictures_))
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(highlighted
                             ? this->theme->tabs.highlighted.line.regular
                             : colors.text);
        const auto dot = this->px(6);
        const auto x =
            this->onlyPictures_ ? this->px(1) : rect.width() - this->px(20);
        painter.drawEllipse(
            QRectF(x, rect.top() + (rect.height() - dot) / 2.0, dot, dot));
    }

    if (!this->onlyPictures_)
    {
        const auto textRect =
            rect.adjusted(this->px(43), 0, -this->px(highlighted ? 26 : 12), 0);
        painter.setPen(textColor);
        painter.drawText(
            textRect, Qt::AlignLeft | Qt::AlignVCenter,
            painter.fontMetrics().elidedText(tab->getTitle(), Qt::ElideRight,
                                             textRect.width()));
    }
}

void ChannelSidebar::paintFolder(QPainter &painter, const Row &row,
                                 bool hovered) const
{
    const auto colors = modernstyle::colors(*this->theme);
    const auto *folder = row.folder;
    const QRect rect(0, row.top - this->offset_, this->width(), row.height);
    const auto state =
        folder->collapsed() ? folder->highlightState() : HighlightState::None;
    const auto textColor = state != HighlightState::None || hovered
                               ? colors.text
                               : colors.mutedText;
    if (hovered)
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(colors.surface);
        painter.drawRoundedRect(
            QRectF(rect).adjusted(this->px(6), this->px(1), -this->px(6),
                                  -this->px(1)),
            this->px(8), this->px(8));
    }

    const auto size = this->px(this->onlyPictures_ ? 32 : 24);
    const QRectF tile(
        this->onlyPictures_ ? (rect.width() - size) / 2 : this->px(12),
        rect.top() + (rect.height() - size) / 2.0, size, size);
    folder->paintTile(painter, tile);

    if (folder->isLive() && getSettings()->showTabLive)
    {
        const auto dot = this->px(8);
        painter.setPen(QPen(colors.base, this->px(2)));
        painter.setBrush(this->theme->tabs.liveIndicator);
        painter.drawEllipse(QRectF(tile.right() - dot + this->px(2),
                                   tile.bottom() - dot + this->px(2), dot,
                                   dot));
    }
    if (state == HighlightState::Highlighted ||
        (state == HighlightState::NewMessage && this->onlyPictures_))
    {
        const auto dot = this->px(6);
        painter.setPen(Qt::NoPen);
        painter.setBrush(state == HighlightState::Highlighted
                             ? this->theme->tabs.highlighted.line.regular
                             : colors.text);
        painter.drawEllipse(QRectF(
            this->onlyPictures_ ? this->px(1) : rect.width() - this->px(36),
            rect.top() + (rect.height() - dot) / 2.0, dot, dot));
    }
    if (this->onlyPictures_)
    {
        return;
    }

    const double unit = this->px(4);
    const QPointF center(rect.width() - this->px(16), rect.center().y() + 0.5);
    QPainterPath chevron;
    if (folder->collapsed())
    {
        chevron.moveTo(center + QPointF(-unit / 2, -unit));
        chevron.lineTo(center + QPointF(unit / 2, 0));
        chevron.lineTo(center + QPointF(-unit / 2, unit));
    }
    else
    {
        chevron.moveTo(center + QPointF(-unit, -unit / 2));
        chevron.lineTo(center + QPointF(0, unit / 2));
        chevron.lineTo(center + QPointF(unit, -unit / 2));
    }
    painter.setPen(textColor);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(chevron);

    painter.setFont(
        getApp()->getFonts()->getFont(FontStyle::UiTabs, this->scale()));
    const auto count = QStringLiteral("  %1").arg(folder->tabs().size());
    const auto textRect = rect.adjusted(this->px(43), 0, -this->px(40), 0);
    const auto metrics = painter.fontMetrics();
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                     metrics.elidedText(
                         row.title, Qt::ElideRight,
                         textRect.width() - metrics.horizontalAdvance(count)) +
                         count);
}

void ChannelSidebar::paintFooter(QPainter &painter) const
{
    const auto colors = modernstyle::colors(*this->theme);
    const auto top = this->height() - this->footerHeight();
    painter.fillRect(QRect(0, top, this->width(), 1), colors.border);
    constexpr std::array ACTIONS{Action::Search, Action::Add,
                                 Action::ToggleWidth};
    for (int i = 0; i < 3; ++i)
    {
        const auto action = ACTIONS.at(static_cast<size_t>(i));
        const auto row = this->px(FOOTER_ROW);
        const QRectF cell =
            this->onlyPictures_
                ? QRectF(0, top + this->px(4) + (i * row), this->width(), row)
                : QRectF(i * this->width() / 3.0, top + this->px(4),
                         this->width() / 3.0, row);
        const auto center = cell.center();
        if (this->hoveredAction_ == action)
        {
            painter.setPen(Qt::NoPen);
            painter.setBrush(colors.surfaceHover);
            const auto half = this->px(14);
            painter.drawRoundedRect(QRectF(center.x() - half, center.y() - half,
                                           2 * half, 2 * half),
                                    this->px(8), this->px(8));
        }
        QPen pen(this->hoveredAction_ == action ? colors.text
                                                : colors.mutedText);
        pen.setWidthF(1.5 * this->scale());
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        const double unit = this->scale();
        switch (action)
        {
            case Action::Search:
                painter.drawEllipse(center + QPointF(-1, -1) * unit, 5 * unit,
                                    5 * unit);
                painter.drawLine(center + QPointF(2.8, 2.8) * unit,
                                 center + QPointF(6, 6) * unit);
                break;
            case Action::Add:
                painter.drawLine(center + QPointF(-6, 0) * unit,
                                 center + QPointF(6, 0) * unit);
                painter.drawLine(center + QPointF(0, -6) * unit,
                                 center + QPointF(0, 6) * unit);
                break;
            case Action::ToggleWidth:
                painter.drawRoundedRect(
                    QRectF(center.x() - (7 * unit), center.y() - (6 * unit),
                           14 * unit, 12 * unit),
                    2 * unit, 2 * unit);
                painter.drawLine(center + QPointF(-2, -6) * unit,
                                 center + QPointF(-2, 6) * unit);
                break;
            case Action::None:
                break;
        }
    }
}

void ChannelSidebar::paintEvent(QPaintEvent * /*event*/)
{
    const auto colors = modernstyle::colors(*this->theme);
    QPainter painter(this);
    painter.fillRect(this->rect(), this->theme->window.background);
    painter.setRenderHints(QPainter::Antialiasing |
                           QPainter::SmoothPixmapTransform);
    const auto visible = this->height() - this->footerHeight();
    painter.save();
    painter.setClipRect(0, 0, this->width(), visible);
    for (size_t i = 0; i < this->rows_.size(); ++i)
    {
        const auto &row = this->rows_[i];
        if (row.top + row.height > this->offset_ &&
            row.top < this->offset_ + visible)
        {
            this->paintRow(painter, row, this->hovered_ == i);
        }
    }
    painter.restore();
    this->paintFooter(painter);
    const auto border = this->x() > 0 ? 0 : this->width() - 1;
    painter.fillRect(QRect(border, 0, 1, this->height()), colors.border);
}

void ChannelSidebar::resizeEvent(QResizeEvent * /*event*/)
{
    this->offset_ = std::clamp(this->offset_, 0, this->maxOffset());
}

void ChannelSidebar::setHovered(const QPoint &position)
{
    const auto row = this->rowAt(position);
    const auto action = this->actionAt(position);
    this->setCursor(row || action != Action::None ? Qt::PointingHandCursor
                                                  : Qt::ArrowCursor);
    if (row != this->hovered_ || action != this->hoveredAction_)
    {
        this->hovered_ = row;
        this->hoveredAction_ = action;
        this->update();
    }
}

void ChannelSidebar::wheelEvent(QWheelEvent *event)
{
    this->offset_ = std::clamp(
        this->offset_ - (event->angleDelta().y() * this->px(64) / 120), 0,
        this->maxOffset());
    this->setHovered(event->position().toPoint());
    this->update();
    event->accept();
}

void ChannelSidebar::mouseMoveEvent(QMouseEvent *event)
{
    this->setHovered(event->pos());
}

void ChannelSidebar::leaveEvent(QEvent * /*event*/)
{
    this->hovered_.reset();
    this->hoveredAction_ = Action::None;
    this->update();
}

void ChannelSidebar::mousePressEvent(QMouseEvent *event)
{
    this->pressed_ = nullptr;
    if (event->button() == Qt::LeftButton)
    {
        switch (this->actionAt(event->pos()))
        {
            case Action::Search:
                this->onSearch();
                return;
            case Action::Add:
                this->onAdd();
                return;
            case Action::ToggleWidth:
                getSettings()->tabView = qmagicenum::enumNameString(
                    this->onlyPictures_ ? TabView::Sidebar
                                        : TabView::SidebarPictures);
                return;
            case Action::None:
                break;
        }
    }
    const auto index = this->rowAt(event->pos());
    if (!index)
    {
        event->ignore();
        return;
    }
    const auto row = this->rows_[*index];
    if (row.type == RowType::OfflineHeader)
    {
        if (event->button() == Qt::LeftButton)
        {
            getSettings()->tabSidebarHideOffline =
                !getSettings()->tabSidebarHideOffline;
        }
        return;
    }
    if (row.type == RowType::Folder)
    {
        if (event->button() == Qt::LeftButton)
        {
            this->onFolderToggled(row.folder);
        }
        else if (event->button() == Qt::RightButton)
        {
            row.folder->showContextMenu(event->globalPosition().toPoint());
        }
        return;
    }
    switch (event->button())
    {
        case Qt::LeftButton:
            this->onSelected(row.tab);
            break;
        case Qt::MiddleButton:
            this->pressed_ = row.tab;
            break;
        case Qt::RightButton:
            row.tab->showContextMenu(event->globalPosition().toPoint());
            break;
        default:
            break;
    }
}

void ChannelSidebar::mouseReleaseEvent(QMouseEvent *event)
{
    auto *pressed = std::exchange(this->pressed_, nullptr);
    const auto index = this->rowAt(event->pos());
    if (event->button() == Qt::MiddleButton && pressed != nullptr && index &&
        this->rows_[*index].tab == pressed)
    {
        pressed->askToClose();
    }
}

bool ChannelSidebar::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip)
    {
        const auto *help = static_cast<QHelpEvent *>(event);
        QString text;
        if (const auto index = this->rowAt(help->pos()))
        {
            const auto &row = this->rows_[*index];
            if (this->onlyPictures_)
            {
                text = row.tab != nullptr ? row.tab->getTitle() : row.title;
            }
        }
        switch (this->actionAt(help->pos()))
        {
            case Action::Search:
                text = QStringLiteral("Search channels");
                break;
            case Action::Add:
                text = QStringLiteral("Add a tab");
                break;
            case Action::ToggleWidth:
                text = this->onlyPictures_
                           ? QStringLiteral("Show names")
                           : QStringLiteral("Only show pictures");
                break;
            case Action::None:
                break;
        }
        if (text.isEmpty())
        {
            QToolTip::hideText();
        }
        else
        {
            QToolTip::showText(help->globalPos(), text, this);
        }
        return true;
    }
    return BaseWidget::event(event);
}

}  // namespace chatterino
