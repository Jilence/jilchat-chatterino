// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/TabFolder.hpp"

#include "Application.hpp"
#include "messages/Image.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/dialogs/ColorPickerDialog.hpp"
#include "widgets/helper/ChannelAvatars.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/helper/Transitions.hpp"
#include "widgets/Notebook.hpp"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace {

constexpr size_t MAX_CHIP_PICTURES = 3;
constexpr size_t MAX_TILE_PICTURES = 4;
constexpr int MAX_NAME_WIDTH = 120;
constexpr int PADDING = 8;
constexpr int CHEVRON_SPACE = 13;
constexpr int GAP = 6;

}  // namespace

namespace chatterino {

const std::vector<std::pair<QString, QColor>> &tabColorPresets()
{
    static const std::vector<std::pair<QString, QColor>> presets{
        {"Blue", QColor(91, 157, 255)},  {"Orange", QColor(255, 148, 67)},
        {"Red", QColor(244, 91, 91)},    {"Yellow", QColor(244, 190, 72)},
        {"Green", QColor(76, 196, 120)}, {"Purple", QColor(172, 123, 255)},
        {"Pink", QColor(238, 95, 161)},  {"Cyan", QColor(73, 205, 214)},
    };
    return presets;
}

QIcon tabColorIcon(QColor color)
{
    QPixmap pixmap(18, 18);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);

    color.setAlpha(210);
    painter.setBrush(color);
    painter.setPen(QColor(255, 255, 255, 70));
    painter.drawRoundedRect(QRectF(3, 3, 12, 12), 3, 3);

    return QIcon(pixmap);
}

TabFolder::TabFolder(Notebook *notebook, Look look, bool collapsed)
    : BaseWidget(notebook)
    , notebook_(notebook)
    , look_(std::move(look))
    , collapsed_(collapsed)
    , moveAnimation_(this, "pos")
{
    this->setAttribute(Qt::WA_Hover);
    this->setFocusPolicy(Qt::NoFocus);
    this->setCursor(Qt::PointingHandCursor);
    this->hide();
    this->signalHolder_.managedConnect(getApp()->getWindows()->layoutRequested,
                                       [this](Channel *) {
                                           if (this->isVisible())
                                           {
                                               this->update();
                                           }
                                       });
}

TabFolderEditor::TabFolderEditor(const TabFolder::Look &initial,
                                 QWidget *parent)
    : QWidget(parent)
    , name_(new QLineEdit(initial.name))
    , color_(initial.color)
{
    auto *layout = new QVBoxLayout(this);
    this->name_->setPlaceholderText(u"Folder"_s);
    this->name_->selectAll();
    this->setFocusProxy(this->name_);
    layout->addWidget(new QLabel(u"Name:"_s));
    layout->addWidget(this->name_);

    layout->addWidget(new QLabel(u"Color:"_s));
    auto *colors = new QHBoxLayout;
    colors->setSpacing(2);
    layout->addLayout(colors);
    auto addColorButton = [&](const QColor &shown, const QString &label) {
        auto *button = new QToolButton;
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setAutoRaise(true);
        button->setIcon(tabColorIcon(shown));
        button->setIconSize({18, 18});
        button->setToolTip(label);
        colors->addWidget(button);
        return button;
    };
    bool isPreset = false;
    for (const auto &[label, preset] : tabColorPresets())
    {
        auto *button = addColorButton(preset, label);
        if (preset.rgb() == this->color_.rgb())
        {
            button->setChecked(true);
            isPreset = true;
        }
        QObject::connect(button, &QToolButton::clicked, this, [this, preset] {
            this->color_ = preset;
        });
    }
    auto *custom = addColorButton(this->color_, u"Custom color"_s);
    custom->setText(u"Custom…"_s);
    custom->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    custom->setChecked(!isPreset);
    colors->addStretch(1);
    QObject::connect(custom, &QToolButton::clicked, this, [this, custom] {
        custom->setIcon(tabColorIcon(this->color_));
        auto *picker = new ColorPickerDialog(this->color_, this);
        QObject::connect(picker, &ColorPickerDialog::colorConfirmed, this,
                         [this, custom](const QColor &picked) {
                             if (picked.isValid())
                             {
                                 this->color_ = picked;
                                 this->color_.setAlpha(255);
                                 custom->setIcon(tabColorIcon(this->color_));
                                 custom->setChecked(true);
                             }
                         });
        picker->show();
    });
    layout->addStretch(1);
}

TabFolder::Look TabFolderEditor::look() const
{
    const auto name = this->name_->text().trimmed();
    return {
        .name = name.isEmpty() ? u"Folder"_s : name,
        .color = this->color_,
    };
}

std::optional<TabFolder::Look> TabFolder::askForLook(QWidget *parent,
                                                     const QString &title,
                                                     const Look &initial)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    auto *layout = new QVBoxLayout(&dialog);
    auto *editor = new TabFolderEditor(initial);
    editor->layout()->setContentsMargins({});
    layout->addWidget(editor);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                     &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    editor->setFocus();

    if (dialog.exec() != QDialog::Accepted)
    {
        return std::nullopt;
    }
    return editor->look();
}

void TabFolder::paintLine(QPainter &painter, const QRect &rect,
                          NotebookTabLocation location, const QColor &color)
{
    constexpr int THICKNESS = 2;
    auto line = rect;
    switch (location)
    {
        case NotebookTabLocation::Top:
            line.setTop(rect.bottom() + 1 - THICKNESS);
            break;
        case NotebookTabLocation::Bottom:
            line.setHeight(THICKNESS);
            break;
        case NotebookTabLocation::Left:
            line.setLeft(rect.right() + 1 - THICKNESS);
            break;
        case NotebookTabLocation::Right:
            line.setWidth(THICKNESS);
            break;
    }
    painter.fillRect(line, color);
}

void TabFolder::paintDropTarget(QPainter &painter, const QRect &rect,
                                float scale, const QColor &color)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const auto width = 2.0 * scale;
    const auto inset = width / 2;
    QPainterPath path;
    if (modernstyle::enabled())
    {
        path = modernstyle::hoverShape(rect, scale);
    }
    else
    {
        path.addRect(QRectF(rect).adjusted(inset, inset, -inset, -inset));
    }
    auto fill = color;
    fill.setAlphaF(0.35F);
    painter.fillPath(path, fill);
    painter.setPen(QPen(color, width));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    painter.restore();
}

void TabFolder::setDropTarget(bool value)
{
    this->dropTarget_ = value;
    this->update();
}

const QString &TabFolder::name() const
{
    return this->look_.name;
}

const QColor &TabFolder::color() const
{
    return this->look_.color;
}

bool TabFolder::collapsed() const
{
    return this->collapsed_;
}

void TabFolder::setCollapsed(bool value)
{
    this->collapsed_ = value;
    this->update();
}

void TabFolder::setTabs(std::vector<NotebookTab *> tabs)
{
    this->tabs_ = std::move(tabs);
    this->update();
}

const std::vector<NotebookTab *> &TabFolder::tabs() const
{
    return this->tabs_;
}

bool TabFolder::isLive() const
{
    return std::ranges::any_of(this->tabs_, [](const auto *tab) {
        return tab->isLive();
    });
}

HighlightState TabFolder::highlightState() const
{
    auto state = HighlightState::None;
    for (const auto *tab : this->tabs_)
    {
        if (tab->highlightState() == HighlightState::Highlighted)
        {
            return HighlightState::Highlighted;
        }
        if (tab->highlightState() == HighlightState::NewMessage)
        {
            state = HighlightState::NewMessage;
        }
    }
    return state;
}

void TabFolder::showContextMenu(QPoint position)
{
    if (!this->notebook_->getAllowUserTabManagement())
    {
        return;
    }
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(this->collapsed_ ? u"Expand"_s : u"Collapse"_s, this,
                    [this] {
                        this->notebook_->toggleFolder(this);
                    });
    menu->addAction(u"New Tab in Folder"_s, this, [this] {
        this->notebook_->addPageToFolder(this);
    });
    menu->addAction(u"Popup Folder"_s, this, [this] {
        this->notebook_->popupFolder(this);
    });
    menu->addAction(u"Edit Folder…"_s, this, [this] {
        const QPointer<TabFolder> self(this);
        const auto look = TabFolder::askForLook(this->notebook_,
                                                u"Edit Folder"_s, this->look_);
        if (self && look)
        {
            this->look_ = *look;
            this->notebook_->folderChanged();
        }
    });
    menu->addSeparator();
    menu->addAction(u"Ungroup Tabs"_s, this, [this] {
        this->notebook_->dissolveFolder(this);
    });
    menu->addAction(u"Close All Tabs in Folder…"_s, this, [this] {
        this->notebook_->closeFolder(this);
    });
    menu->popup(position + QPoint(0, 8));
}

int TabFolder::px(double value) const
{
    return static_cast<int>(value * this->scale());
}

QFont TabFolder::nameFont() const
{
    return getApp()->getFonts()->getFont(
        FontStyle::UiTabs,
        modernstyle::enabled() ? this->scale() * 1.11F : this->scale());
}

int TabFolder::pictureSize() const
{
    return this->px(
        getSettings()->tabContent.getEnum() == TabContent::Picture ? 24 : 18);
}

int TabFolder::picturesWidth(size_t count) const
{
    if (count == 0)
    {
        return 0;
    }
    const auto size = this->pictureSize();
    return size + (static_cast<int>(count - 1) * size * 2 / 3) + this->px(GAP);
}

std::vector<NotebookTab *> TabFolder::picturedTabs(size_t limit) const
{
    std::vector<NotebookTab *> pictured;
    std::ranges::copy_if(this->tabs_, std::back_inserter(pictured),
                         [](const auto *tab) {
                             return tab->pictureChannel() != nullptr;
                         });
    std::ranges::stable_partition(pictured, [](const auto *tab) {
        return tab->isLive();
    });
    pictured.resize(std::min(pictured.size(), limit));
    return pictured;
}

void TabFolder::paintPicture(QPainter &painter, const QRectF &rect,
                             const NotebookTab *tab) const
{
    auto *channel = tab->pictureChannel();
    if (channel == nullptr)
    {
        return;
    }
    const auto colors = modernstyle::colors(*this->theme);
    const auto image = ChannelAvatars::instance().get(channel->getName());
    const auto pixmap = image ? image->pixmapOrLoad() : std::nullopt;
    QPainterPath circle;
    circle.addEllipse(rect);
    if (pixmap)
    {
        painter.save();
        painter.setClipPath(circle);
        painter.drawPixmap(rect, *pixmap, pixmap->rect());
        painter.restore();
        return;
    }
    painter.fillPath(circle, colors.border);
    painter.setPen(colors.text);
    painter.setFont(
        getApp()->getFonts()->getFont(FontStyle::Tiny, this->scale()));
    painter.drawText(rect, Qt::AlignCenter,
                     channel->getName().left(1).toUpper());
}

void TabFolder::paintTile(QPainter &painter, const QRectF &rect) const
{
    painter.save();
    auto fill = this->look_.color;
    fill.setAlphaF(0.4F);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    const auto radius = rect.width() / 4;
    painter.drawRoundedRect(rect, radius, radius);

    const auto pictured = this->picturedTabs(MAX_TILE_PICTURES);
    const auto gap = rect.width() / 12;
    const auto size = (rect.width() - (3 * gap)) / 2;
    for (size_t i = 0; i < pictured.size(); ++i)
    {
        const auto column = static_cast<int>(i % 2);
        const auto row = static_cast<int>(i / 2);
        this->paintPicture(
            painter,
            {rect.left() + gap + (column * (size + gap)),
             rect.top() + gap + (row * (size + gap)), size, size},
            pictured[i]);
    }
    painter.restore();
}

int TabFolder::minimumTabWidth() const
{
    const QFontMetrics metrics(this->nameFont());
    const auto pictures =
        getSettings()->tabContent.getEnum() == TabContent::Name
            ? 0
            : this->picturedTabs(MAX_CHIP_PICTURES).size();
    return (2 * this->px(PADDING)) + this->px(CHEVRON_SPACE) +
           std::min(metrics.horizontalAdvance(this->look_.name) + 2,
                    this->px(MAX_NAME_WIDTH)) +
           this->px(GAP) + this->picturesWidth(pictures) +
           metrics.horizontalAdvance(QString::number(this->tabs_.size())) + 2;
}

void TabFolder::growWidth(int width)
{
    this->growWidth_ = width;
}

void TabFolder::commitSize(bool /*notify*/)
{
    this->resize(std::max(this->growWidth_, this->minimumTabWidth()),
                 this->px(notebookTabHeight()));
}

void TabFolder::queueMove(QPoint to, bool animated)
{
    this->queuedMove_ = to;
    this->queuedMoveAnimated_ = animated;
}

void TabFolder::commitMove()
{
    this->moveAnimated(this->queuedMove_, this->queuedMoveAnimated_);
}

void TabFolder::moveAnimated(QPoint to, bool animated)
{
    this->desiredPosition_ = to;
    this->moveAnimation_.stop();
    if (!animated || !this->isVisible())
    {
        this->move(to);
        return;
    }
    const bool glide = transitions::smoothAnimationsEnabled();
    this->moveAnimation_.setEasingCurve(glide ? QEasingCurve::OutCubic
                                              : QEasingCurve::InCubic);
    this->moveAnimation_.setDuration(glide ? 190 : 75);
    this->moveAnimation_.setStartValue(this->pos());
    this->moveAnimation_.setEndValue(to);
    this->moveAnimation_.start();
}

void TabFolder::setInLastRow(bool value)
{
    this->isInLastRow_ = value;
    this->update();
}

void TabFolder::setVisibleEdgeFlags(bool first, bool last)
{
    this->isFirstVisible_ = first;
    this->isLastVisible_ = last;
    this->update();
}

QRect TabFolder::getDesiredRect() const
{
    return {this->desiredPosition_, this->size()};
}

void TabFolder::paintClassicBackground(QPainter &painter,
                                       HighlightState state) const
{
    const auto &tabs = this->theme->tabs;
    const auto location = this->notebook_->tabLocation();
    const bool focused = this->window() == QApplication::activeWindow();
    const auto offset = static_cast<int>(std::ceil(this->scale()));
    const auto thickness = static_cast<int>(std::ceil(2 * this->scale()));

    auto background = this->rect();
    QRect line;
    QRect border;
    switch (location)
    {
        case NotebookTabLocation::Bottom:
            background.adjust(0, 0, 0, -offset);
            line = background;
            line.setTop(background.bottom() + 1 - thickness);
            border = QRect(0, 0, this->width(), 1);
            break;
        case NotebookTabLocation::Left:
            background.adjust(offset, 0, 0, 0);
            line = background;
            line.setWidth(thickness);
            border = QRect(this->width() - 1, 0, 1, this->height());
            break;
        case NotebookTabLocation::Right:
            background.adjust(0, 0, -offset, 0);
            line = background;
            line.setLeft(background.right() + 1 - thickness);
            border = QRect(0, 0, 1, this->height());
            break;
        case NotebookTabLocation::Top:
        default:
            background.adjust(0, offset, 0, 0);
            line = background;
            line.setHeight(thickness);
            border = QRect(0, this->height() - 1, this->width(), 1);
            break;
    }

    const auto path =
        classicTabPath(background, location, this->scale(), *this->theme,
                       this->isFirstVisible_, this->isLastVisible_);
    const auto &colors = state == HighlightState::Highlighted ? tabs.highlighted
                         : state == HighlightState::NewMessage ? tabs.newMessage
                                                               : tabs.regular;
    painter.fillPath(path, focused ? colors.backgrounds.regular
                                   : colors.backgrounds.unfocused);
    auto tint = this->look_.color;
    tint.setAlpha(focused ? 45 : 30);
    painter.fillPath(path, tint);
    if (this->underMouse())
    {
        auto hover = tabs.regular.text;
        hover.setAlpha(20);
        painter.fillPath(path, hover);
    }

    painter.save();
    painter.setClipPath(path);
    painter.fillRect(line, state == HighlightState::Highlighted
                               ? tabs.highlighted.line.regular
                               : this->look_.color);
    painter.restore();
    if (this->isInLastRow_)
    {
        painter.fillRect(border, this->theme->window.background);
    }
}

void TabFolder::paintModernBackground(QPainter &painter,
                                      HighlightState state) const
{
    auto fill = this->look_.color;
    fill.setAlphaF((state == HighlightState::None ? 0.2F : 0.38F) +
                   (this->underMouse() ? 0.12F : 0.0F));
    painter.fillPath(modernstyle::hoverShape(this->rect(), this->scale()),
                     fill);
    if (state != HighlightState::Highlighted)
    {
        return;
    }
    const auto opposite = [this] {
        switch (this->notebook_->tabLocation())
        {
            case NotebookTabLocation::Bottom:
                return NotebookTabLocation::Top;
            case NotebookTabLocation::Left:
                return NotebookTabLocation::Right;
            case NotebookTabLocation::Right:
                return NotebookTabLocation::Left;
            case NotebookTabLocation::Top:
            default:
                return NotebookTabLocation::Bottom;
        }
    }();
    TabFolder::paintLine(painter, this->rect(), opposite,
                         this->theme->tabs.highlighted.line.regular);
}

void TabFolder::paintChevron(QPainter &painter, QPointF center) const
{
    const bool classic = !modernstyle::enabled();
    const double unit = this->px(classic ? 3.5 : 4);
    QPainterPath path;
    if (this->collapsed_)
    {
        path.moveTo(center + QPointF(-unit / 2, -unit));
        path.lineTo(center + QPointF(unit / 2, 0));
        path.lineTo(center + QPointF(-unit / 2, unit));
    }
    else
    {
        path.moveTo(center + QPointF(-unit, -unit / 2));
        path.lineTo(center + QPointF(0, unit / 2));
        path.lineTo(center + QPointF(unit, -unit / 2));
    }
    if (classic)
    {
        path.closeSubpath();
        painter.fillPath(path, this->look_.color);
        return;
    }
    painter.setPen(QPen(this->look_.color, 1.6 * this->scale(), Qt::SolidLine,
                        Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
}

void TabFolder::paintEvent(QPaintEvent * /*event*/)
{
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing |
                           QPainter::SmoothPixmapTransform);
    const auto &tabs = this->theme->tabs;
    const bool modern = modernstyle::enabled();
    const auto state =
        this->collapsed_ ? this->highlightState() : HighlightState::None;
    if (modern)
    {
        this->paintModernBackground(painter, state);
    }
    else
    {
        this->paintClassicBackground(painter, state);
    }
    if (!this->collapsed_)
    {
        TabFolder::paintLine(painter, this->rect(),
                             this->notebook_->tabLocation(), this->look_.color);
    }

    const auto textColor =
        state == HighlightState::Highlighted  ? tabs.highlighted.text
        : state == HighlightState::NewMessage ? tabs.newMessage.text
                                              : tabs.regular.text;
    auto x = this->px(PADDING);
    const auto middle = this->height() / 2.0;

    this->paintChevron(painter, {x + (4.0 * this->scale()), middle});
    x += this->px(CHEVRON_SPACE);

    const auto font = this->nameFont();
    const QFontMetrics metrics(font);
    const auto nameWidth =
        std::min(metrics.horizontalAdvance(this->look_.name) + 2,
                 this->px(MAX_NAME_WIDTH));
    painter.setFont(font);
    painter.setPen(textColor);
    painter.drawText(
        QRect(x, 0, nameWidth, this->height()),
        Qt::AlignLeft | Qt::AlignVCenter,
        metrics.elidedText(this->look_.name, Qt::ElideRight, nameWidth));
    x += nameWidth + this->px(GAP);

    if (getSettings()->tabContent.getEnum() != TabContent::Name)
    {
        const auto pictured = this->picturedTabs(MAX_CHIP_PICTURES);
        const auto size = this->pictureSize();
        for (size_t i = pictured.size(); i-- > 0;)
        {
            const QRectF rect(x + (static_cast<int>(i) * size * 2 / 3),
                              middle - (size / 2.0), size, size);
            painter.setPen(Qt::NoPen);
            painter.setBrush(
                modern ? QBrush(modernstyle::colors(*this->theme).surface)
                       : tabs.regular.backgrounds.regular);
            painter.drawEllipse(rect.adjusted(-1, -1, 1, 1));
            this->paintPicture(painter, rect, pictured[i]);
        }
        x += this->picturesWidth(pictured.size());
    }

    painter.setFont(font);
    auto countColor = textColor;
    countColor.setAlphaF(0.7F);
    painter.setPen(countColor);
    painter.drawText(QRect(x, 0, this->width() - x, this->height()),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QString::number(this->tabs_.size()));

    if (this->isLive() && getSettings()->showTabLive)
    {
        const auto diameter = 6 * this->scale();
        painter.setPen(Qt::NoPen);
        painter.setBrush(tabs.liveIndicator);
        painter.drawEllipse(
            QRectF(this->width() - diameter - (3 * this->scale()),
                   3 * this->scale(), diameter, diameter));
    }
    if (this->dropTarget_)
    {
        TabFolder::paintDropTarget(painter, this->rect(), this->scale(),
                                   this->look_.color);
    }
}

void TabFolder::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
    {
        this->pressed_ = true;
        this->dragging_ = false;
        this->pressPosition_ = event->globalPosition().toPoint();
    }
    else if (event->button() == Qt::RightButton)
    {
        this->showContextMenu(event->globalPosition().toPoint());
    }
}

void TabFolder::mouseMoveEvent(QMouseEvent *event)
{
    const auto distance =
        (event->globalPosition().toPoint() - this->pressPosition_)
            .manhattanLength();
    if (!this->pressed_ || !this->notebook_->getAllowUserTabManagement() ||
        (!this->dragging_ && distance < QApplication::startDragDistance()))
    {
        return;
    }
    this->dragging_ = true;
    this->notebook_->dragFolder(this, this->mapToParent(event->pos()));
}

void TabFolder::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
    {
        return;
    }
    const bool clicked = this->pressed_ && !this->dragging_ &&
                         this->rect().contains(event->pos());
    this->pressed_ = false;
    this->dragging_ = false;
    if (clicked)
    {
        this->notebook_->toggleFolder(this);
    }
}

void TabFolder::wheelEvent(QWheelEvent *event)
{
    this->notebook_->scrollTabs(event);
}

}  // namespace chatterino
