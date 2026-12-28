// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/EmoteSectionBar.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/TwitchUser.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/helper/ModernStyle.hpp"

#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>

namespace {

constexpr int BAR_WIDTH = 52;
constexpr int ITEM_SIZE = 46;
constexpr int PICTURE_SIZE = 32;

}  // namespace

namespace chatterino {

EmoteSectionBar::EmoteSectionBar(QWidget *parent)
    : BaseWidget(parent)
{
    this->setMouseTracking(true);
    this->setFocusPolicy(Qt::NoFocus);
    this->setFixedWidth(widthForScale(this->scale()));
    this->signalHolder_.managedConnect(getApp()->getWindows()->layoutRequested,
                                       [this](Channel *) {
                                           if (this->isVisible())
                                           {
                                               this->update();
                                           }
                                       });
}

int EmoteSectionBar::widthForScale(float scale)
{
    return static_cast<int>(BAR_WIDTH * scale);
}

void EmoteSectionBar::setSections(std::vector<Section> sections)
{
    this->entries_.clear();
    this->starts_.clear();
    this->hovered_.reset();
    this->current_ = 0;
    for (auto &section : sections)
    {
        auto it = std::ranges::find_if(this->entries_, [&](const auto &entry) {
            return entry.section.key == section.key;
        });
        this->starts_.emplace_back(
            section.firstMessage,
            static_cast<size_t>(it - this->entries_.begin()));
        if (it == this->entries_.end())
        {
            auto image = section.image;
            this->entries_.push_back({std::move(section), std::move(image)});
        }
    }
    this->offset_ = std::clamp(this->offset_, 0, this->maxOffset());
    this->update();
}

bool EmoteSectionBar::isEmpty() const
{
    return this->entries_.empty();
}

void EmoteSectionBar::setCurrentMessage(size_t message)
{
    size_t index = 0;
    for (const auto &[start, entry] : this->starts_)
    {
        if (start > message)
        {
            break;
        }
        index = entry;
    }
    this->setCurrent(index);
}

void EmoteSectionBar::setCurrent(size_t index)
{
    if (this->current_ == index || index >= this->entries_.size())
    {
        return;
    }
    this->current_ = index;
    const auto top = static_cast<int>(index) * this->itemSize();
    this->offset_ = std::clamp(
        this->offset_,
        std::min(top + this->itemSize() - this->height(), this->maxOffset()),
        top);
    this->offset_ = std::clamp(this->offset_, 0, this->maxOffset());
    this->update();
}

int EmoteSectionBar::itemSize() const
{
    return static_cast<int>(ITEM_SIZE * this->scale());
}

int EmoteSectionBar::maxOffset() const
{
    return std::max(
        0, (static_cast<int>(this->entries_.size()) * this->itemSize()) -
               this->height());
}

QRect EmoteSectionBar::itemRect(size_t index) const
{
    return {0, (static_cast<int>(index) * this->itemSize()) - this->offset_,
            this->width(), this->itemSize()};
}

std::optional<size_t> EmoteSectionBar::entryAt(const QPoint &position) const
{
    for (size_t i = 0; i < this->entries_.size(); ++i)
    {
        if (this->itemRect(i).contains(position))
        {
            return i;
        }
    }
    return std::nullopt;
}

QString EmoteSectionBar::titleOf(const Entry &entry) const
{
    const auto &owner = entry.section.owner;
    if (owner && !owner->displayName.isEmpty())
    {
        return owner->displayName;
    }
    return entry.section.title;
}

void EmoteSectionBar::scaleChangedEvent(float scale)
{
    this->setFixedWidth(widthForScale(scale));
    this->offset_ = std::clamp(this->offset_, 0, this->maxOffset());
}

void EmoteSectionBar::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing |
                           QPainter::SmoothPixmapTransform);
    const auto colors = modernstyle::colors(*this->theme);
    const auto scale = this->scale();
    painter.fillRect(this->rect(), colors.inset);
    this->offset_ = std::clamp(this->offset_, 0, this->maxOffset());

    for (size_t i = 0; i < this->entries_.size(); ++i)
    {
        const QRectF rect = this->itemRect(i);
        if (rect.bottom() < 0 || rect.top() > this->height())
        {
            continue;
        }
        auto &entry = this->entries_[i];
        const bool selected = i == this->current_;
        painter.setPen(Qt::NoPen);
        if (selected || this->hovered_ == i)
        {
            painter.setBrush(selected ? colors.surfaceHover : colors.surface);
            painter.drawRoundedRect(
                rect.adjusted(4 * scale, 1 * scale, -4 * scale, -1 * scale),
                16 * scale, 16 * scale);
        }
        if (selected)
        {
            painter.setBrush(colors.accent);
            painter.drawRoundedRect(QRectF(0, rect.center().y() - (11 * scale),
                                           3 * scale, 22 * scale),
                                    1.5 * scale, 1.5 * scale);
        }

        const auto &owner = entry.section.owner;
        if (!entry.image && owner && !owner->profilePictureUrl.isEmpty())
        {
            auto url = owner->profilePictureUrl;
            url.replace(QStringLiteral("300x300"), QStringLiteral("70x70"));
            entry.image = Image::fromUrl({url}, 1);
        }
        const auto pixmap =
            entry.image ? entry.image->pixmapOrLoad() : std::nullopt;
        const auto size = PICTURE_SIZE * scale;
        const QRectF picture(rect.center().x() - (size / 2),
                             rect.center().y() - (size / 2), size, size);
        QPainterPath circle;
        circle.addEllipse(picture);
        painter.fillPath(circle, colors.border);
        if (pixmap && !pixmap->isNull())
        {
            painter.save();
            painter.setClipPath(circle);
            const auto pixmapSize = QSizeF(pixmap->size());
            const auto side = std::min(pixmapSize.width(), pixmapSize.height());
            painter.drawPixmap(
                picture, *pixmap,
                QRectF((pixmapSize.width() - side) / 2,
                       (pixmapSize.height() - side) / 2, side, side));
            painter.restore();
        }
        else
        {
            painter.setPen(colors.text);
            painter.drawText(picture, Qt::AlignCenter,
                             this->titleOf(entry).left(1).toUpper());
        }
        if (selected)
        {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(colors.accent, 2 * scale));
            painter.drawEllipse(picture);
        }
    }
}

void EmoteSectionBar::wheelEvent(QWheelEvent *event)
{
    this->offset_ = std::clamp(
        this->offset_ - (event->angleDelta().y() * this->itemSize() / 120), 0,
        this->maxOffset());
    this->hovered_ = this->entryAt(event->position().toPoint());
    this->update();
    event->accept();
}

void EmoteSectionBar::mouseMoveEvent(QMouseEvent *event)
{
    const auto hovered = this->entryAt(event->pos());
    if (this->hovered_ != hovered)
    {
        this->hovered_ = hovered;
        this->setCursor(hovered ? Qt::PointingHandCursor : Qt::ArrowCursor);
        this->update();
    }
}

void EmoteSectionBar::mousePressEvent(QMouseEvent *event)
{
    const auto index = this->entryAt(event->pos());
    if (event->button() != Qt::LeftButton || !index)
    {
        return;
    }
    if (this->onSelected)
    {
        this->onSelected(this->entries_[*index].section.firstMessage);
    }
    this->setCurrent(*index);
}

void EmoteSectionBar::leaveEvent(QEvent * /*event*/)
{
    this->hovered_.reset();
    this->update();
}

bool EmoteSectionBar::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip)
    {
        auto *help = static_cast<QHelpEvent *>(event);
        if (const auto index = this->entryAt(help->pos()))
        {
            QToolTip::showText(help->globalPos(),
                               this->titleOf(this->entries_[*index]), this,
                               this->itemRect(*index));
        }
        else
        {
            QToolTip::hideText();
        }
        return true;
    }
    return BaseWidget::event(event);
}

}  // namespace chatterino
