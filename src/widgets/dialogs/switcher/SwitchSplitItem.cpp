// SPDX-FileCopyrightText: 2020 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/switcher/SwitchSplitItem.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/helper/ChannelAvatars.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/helper/TabFolder.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"

#include <QFontMetrics>
#include <QPainterPath>

#include <algorithm>

namespace chatterino {

SwitchSplitItem::SwitchSplitItem(SplitContainer *container, Split *split)
    : AbstractSwitcherItem(QIcon(":switcher/switch.svg"))
    , container_(container)
    , split_(split)
{
    assert(this->container_ != nullptr);
}

void SwitchSplitItem::action()
{
    if (this->split_)
    {
        getApp()->getWindows()->select(this->split_);
    }
    else if (this->container_)
    {
        getApp()->getWindows()->select(this->container_);
    }
}

void SwitchSplitItem::paint(QPainter *painter, const QRect &rect) const
{
    if (modernstyle::enabled())
    {
        this->paintModern(painter, rect);
        return;
    }

    painter->save();

    painter->setRenderHint(QPainter::Antialiasing, true);

    painter->setPen(getApp()->getThemes()->splits.header.text);
    painter->setBrush(Qt::SolidPattern);
    painter->setFont(
        getApp()->getFonts()->getFont(FontStyle::UiMediumBold, 1.0));

    QRect iconRect(rect.topLeft(), ICON_SIZE);
    this->icon_.paint(painter, iconRect, Qt::AlignLeft | Qt::AlignVCenter);

    auto *tab = this->container_->getTab();
    const auto folderName =
        tab->folder() != nullptr ? tab->folder()->name() : QString();
    if (this->split_)
    {
        const auto availableTextWidth = rect.width() - iconRect.width();
        const auto &channelName = this->split_->getChannel()->getName();
        const auto channelNameWidth =
            std::min(painter->fontMetrics().horizontalAdvance(channelName),
                     availableTextWidth);
        QRect leftTextRect = QRect(iconRect.topRight(),
                                   QSize(channelNameWidth, iconRect.height()));

        painter->drawText(leftTextRect, Qt::AlignLeft | Qt::AlignVCenter,
                          channelName);

        QRect rightTextRect = QRect(
            leftTextRect.topRight(),
            QSize(availableTextWidth - channelNameWidth, iconRect.height()));

        painter->setFont(
            getApp()->getFonts()->getFont(FontStyle::UiMedium, 1.0));
        painter->drawText(
            rightTextRect, Qt::AlignRight | Qt::AlignVCenter,
            folderName.isEmpty()
                ? tab->getTitle()
                : folderName + QStringLiteral(" · ") + tab->getTitle());
    }
    else if (!this->split_ && this->container_)
    {
        QRect textRect =
            QRect(iconRect.topRight(),
                  QSize(rect.width() - iconRect.width(), iconRect.height()));

        painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                          tab->getTitle());
        painter->setFont(
            getApp()->getFonts()->getFont(FontStyle::UiMedium, 1.0));
        painter->drawText(textRect, Qt::AlignRight | Qt::AlignVCenter,
                          folderName);
    }

    painter->restore();
}

void SwitchSplitItem::paintModern(QPainter *painter, const QRect &rect) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);

    const auto colors = modernstyle::colors(*getApp()->getThemes());
    auto *tab = this->container_->getTab();
    const auto &tabTitle = tab->getTitle();
    const auto title =
        this->split_ ? this->split_->getChannel()->getName() : tabTitle;

    QString login;
    if (this->split_ != nullptr)
    {
        const auto holder = this->split_->getChannel();
        if (dynamic_cast<TwitchChannel *>(holder.get()) != nullptr)
        {
            login = holder->getName();
        }
    }
    else if (auto *channel = tab->pictureChannel())
    {
        login = channel->getName();
    }

    constexpr int SIZE = 24;
    const QRectF picture(rect.left() + 8,
                         rect.top() + ((rect.height() - SIZE) / 2.0), SIZE,
                         SIZE);
    const auto image =
        login.isEmpty() ? ImagePtr{} : ChannelAvatars::instance().get(login);
    const auto pixmap = image ? image->pixmapOrLoad() : std::nullopt;
    QPainterPath circle;
    circle.addEllipse(picture);
    if (pixmap)
    {
        painter->save();
        painter->setClipPath(circle);
        painter->drawPixmap(picture, *pixmap, pixmap->rect());
        painter->restore();
    }
    else
    {
        painter->fillPath(circle, colors.border);
        painter->setPen(colors.text);
        painter->setFont(getApp()->getFonts()->getFont(FontStyle::Tiny, 1.0));
        painter->drawText(picture, Qt::AlignCenter, title.left(2).toUpper());
    }

    if (tab->isLive() && getSettings()->showTabLive)
    {
        painter->setPen(QPen(colors.base, 2));
        painter->setBrush(getApp()->getThemes()->tabs.liveIndicator);
        painter->drawEllipse(
            QRectF(picture.right() - 7, picture.bottom() - 7, 9, 9));
    }

    painter->setFont(getApp()->getFonts()->getFont(FontStyle::UiMedium, 1.0));
    const auto textRect = rect.adjusted(42, 0, -12, 0);
    const auto metrics = painter->fontMetrics();
    const auto shownTitle =
        metrics.elidedText(title, Qt::ElideRight, textRect.width());
    painter->setPen(colors.text);
    painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, shownTitle);

    QStringList details;
    if (tab->folder() != nullptr)
    {
        details.append(tab->folder()->name());
    }
    if (this->split_ != nullptr &&
        tabTitle.compare(title, Qt::CaseInsensitive) != 0)
    {
        details.append(tabTitle);
    }
    if (!details.isEmpty())
    {
        const auto detailRect = textRect.adjusted(
            metrics.horizontalAdvance(shownTitle) + 16, 0, 0, 0);
        painter->setPen(colors.mutedText);
        painter->drawText(
            detailRect, Qt::AlignRight | Qt::AlignVCenter,
            metrics.elidedText(details.join(QStringLiteral(" · ")),
                               Qt::ElideRight, detailRect.width()));
    }

    painter->restore();
}

QSize SwitchSplitItem::sizeHint(const QRect &rect) const
{
    return QSize(rect.width(), ICON_SIZE.height());
}

}  // namespace chatterino
