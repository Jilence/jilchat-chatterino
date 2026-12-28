// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/SettingsDialogTab.hpp"

#include "singletons/Theme.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/Transitions.hpp"
#include "widgets/settingspages/SettingsPage.hpp"

#include <QPainter>
#include <QStyleOption>

namespace chatterino {

SettingsDialogTab::SettingsDialogTab(SettingsDialog *_dialog,
                                     std::function<SettingsPage *()> _lazyPage,
                                     const QString &name, QString imageFileName,
                                     SettingsTabId id)
    : BaseWidget(_dialog)
    , dialog_(_dialog)
    , lazyPage_(std::move(_lazyPage))
    , id_(id)
    , name_(name)
{
    this->ui_.labelText = name;
    if (modernstyle::enabled())
    {
        this->ui_.icon = modernstyle::icon(imageFileName, QColor("#c8c8c8"));
    }
    else
    {
        this->ui_.icon.addFile(imageFileName);
    }

    this->setCursor(QCursor(Qt::PointingHandCursor));

    this->setStyleSheet("color: #FFF");
}

void SettingsDialogTab::setSelected(bool _selected, bool animate)
{
    if (this->selected_ == _selected)
    {
        return;
    }

    //    height: <checkbox-size>px;

    if (animate)
    {
        transitions::fadeChange(this, true);
    }
    this->selected_ = _selected;
    this->selectedChanged(this->selected_);
}

SettingsPage *SettingsDialogTab::getPage() const
{
    return this->page_;
}

SettingsPage *SettingsDialogTab::page()
{
    if (this->page_)
    {
        return this->page_;
    }

    this->page_ = this->lazyPage_();
    this->page_->setTab(this);
    return this->page_;
}

void SettingsDialogTab::paintEvent(QPaintEvent *)
{
    QPainter painter(this);

    QStyleOption opt;
    opt.initFrom(this);

    if (modernstyle::enabled())
    {
        if (this->selected_ || this->underMouse())
        {
            const auto colors = modernstyle::colors(this->theme->accent);
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(this->selected_ ? colors.surfaceHover
                                             : colors.surface);
            painter.drawRoundedRect(QRectF(this->rect()).adjusted(0, 1, 0, -1),
                                    14, 14);
            painter.restore();
        }
    }
    else
    {
        this->style()->drawPrimitive(QStyle::PE_Widget, &opt, &painter, this);
    }

    int iconSize = 20 * this->scale();
    int pad = (this->height() - iconSize) / 2;
    QPixmap pixmap = this->ui_.icon.pixmap(
        QSize(this->height() - pad * 2, this->height() - pad * 2));

    painter.drawPixmap(pad, pad, pixmap);

    pad = (3 * pad) + iconSize;

    if (modernstyle::enabled())
    {
        const modernstyle::Colors colors;
        painter.setPen(this->selected_ || this->underMouse()
                           ? colors.text
                           : colors.mutedText);
        painter.drawText(QRect(pad, 0, this->width() - pad, this->height()),
                         Qt::AlignLeft | Qt::AlignVCenter, this->ui_.labelText);
        return;
    }

    this->style()->drawItemText(
        &painter, QRect(pad, 0, this->width() - pad, this->height()),
        Qt::AlignLeft | Qt::AlignVCenter, this->palette(), false,
        this->ui_.labelText);
}

void SettingsDialogTab::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
    {
        return;
    }

    this->dialog_->selectTab(this);

    this->setFocus();
}

const QString &SettingsDialogTab::name() const
{
    return this->name_;
}

SettingsTabId SettingsDialogTab::id() const
{
    return this->id_;
}

}  // namespace chatterino
