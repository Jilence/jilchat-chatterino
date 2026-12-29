// SPDX-FileCopyrightText: 2016 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/NotebookTab.hpp"

#include "Application.hpp"
#include "common/Channel.hpp"
#include "common/Common.hpp"
#include "common/QLogging.hpp"
#include "controllers/hotkeys/HotkeyCategory.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "messages/Image.hpp"
#include "providers/seventv/paints/Paint.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/ChannelNamePaint.hpp"
#include "util/Helpers.hpp"
#include "widgets/dialogs/ColorPickerDialog.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/helper/ChannelAvatars.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/TabFolder.hpp"
#include "widgets/helper/Transitions.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/splits/DraggedSplit.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/Window.hpp"

#include <boost/bind/bind.hpp>
#include <boost/container_hash/hash.hpp>
#include <QAbstractAnimation>
#include <QApplication>
#include <QCursor>
#include <QDebug>
#include <QDialogButtonBox>
#include <QHelpEvent>
#include <QIcon>
#include <QLabel>
#include <QLinearGradient>
#include <QLineEdit>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QPolygonF>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <chrono>
#include <utility>

using namespace Qt::StringLiterals;

namespace chatterino {
namespace {

float tabFontScale(float scale)
{
    return chatterino::modernstyle::enabled() ? scale * 1.11F : scale;
}

constexpr int SOUND_ICON_SIZE = 16;
/// Space between the sound icon and the title
constexpr int SOUND_ICON_GAP = 3;

// Translates the given rectangle by an amount in the direction to appear like the tab is selected.
// For example, if location is Top, the rectangle will be translated in the negative Y direction,
// or "up" on the screen, by amount.
void translateRectForLocation(QRect &rect, NotebookTabLocation location,
                              int amount)
{
    switch (location)
    {
        case NotebookTabLocation::Top:
            rect.translate(0, -amount);
            break;
        case NotebookTabLocation::Left:
            rect.translate(-amount, 0);
            break;
        case NotebookTabLocation::Right:
            rect.translate(amount, 0);
            break;
        case NotebookTabLocation::Bottom:
            rect.translate(0, amount);
            break;
    }
}

constexpr size_t MAX_TAB_PICTURES = 3;

float getCompactDivider(TabStyle tabStyle)
{
    switch (tabStyle)
    {
        case TabStyle::Compact:
            return 1.5;
        case TabStyle::Normal:
        default:
            return 1.0;
    }
}

float getCompactReducer(TabStyle tabStyle)
{
    switch (tabStyle)
    {
        case TabStyle::Compact:
            return 4.0;
        case TabStyle::Normal:
        default:
            return 0.0;
    }
}

bool colorsMatch(const std::shared_ptr<QColor> &lhs,
                 const std::shared_ptr<QColor> &rhs)
{
    if (lhs == nullptr || rhs == nullptr)
    {
        return lhs == rhs;
    }

    return *lhs == *rhs;
}

QColor makeTabHighlightLineColor(const QColor &color, bool windowFocused)
{
    QColor adjusted;

    if (color.hslHue() == -1)
    {
        adjusted = color.toRgb().lighter(170);
    }
    else
    {
        adjusted = color.toHsl();
        adjusted.setHsl(adjusted.hslHue(),
                        std::max(adjusted.hslSaturation(), 160),
                        std::max(adjusted.lightness(), 150), 255);
    }

    adjusted.setAlpha(255);

    if (!windowFocused)
    {
        adjusted = adjusted.darker(110);
    }

    return adjusted;
}

/// The outline of a tab whose outer corners are rounded as the theme asks.
QPainterPath tabBackgroundPath(const QRectF &rect, NotebookTabLocation location,
                               qreal radius, bool roundStart, bool roundEnd)
{
    if (location == NotebookTabLocation::Top)
    {
        return themeTopTabPath(rect, radius, roundStart, roundEnd);
    }

    QPainterPath path;
    if (radius <= 0 || (!roundStart && !roundEnd))
    {
        path.addRect(rect);
        return path;
    }

    const auto left = rect.left();
    const auto right = rect.right();
    const auto top = rect.top();
    const auto bottom = rect.bottom();

    const auto shoulder = themeTabCornerShoulder(radius, rect.height());
    constexpr qreal K = 0.58;
    switch (location)
    {
        case NotebookTabLocation::Top:
            break;
        case NotebookTabLocation::Bottom:
            path.moveTo(left, top);
            path.lineTo(left, roundStart ? bottom - shoulder : bottom);
            if (roundStart)
            {
                path.cubicTo(left, bottom - shoulder * (1.0 - K),
                             left + radius * (1.0 - K), bottom, left + radius,
                             bottom);
            }
            path.lineTo(roundEnd ? right - radius : right, bottom);
            if (roundEnd)
            {
                path.cubicTo(right - radius * (1.0 - K), bottom, right,
                             bottom - shoulder * (1.0 - K), right,
                             bottom - shoulder);
            }
            path.lineTo(right, top);
            break;
        case NotebookTabLocation::Left:
            path.moveTo(right, top);
            path.lineTo(roundStart ? left + shoulder : left, top);
            if (roundStart)
            {
                path.cubicTo(left + shoulder * (1.0 - K), top, left,
                             top + radius * (1.0 - K), left, top + radius);
            }
            path.lineTo(left, roundEnd ? bottom - radius : bottom);
            if (roundEnd)
            {
                path.cubicTo(left, bottom - radius * (1.0 - K),
                             left + shoulder * (1.0 - K), bottom,
                             left + shoulder, bottom);
            }
            path.lineTo(right, bottom);
            break;
        case NotebookTabLocation::Right:
            path.moveTo(left, top);
            path.lineTo(roundStart ? right - shoulder : right, top);
            if (roundStart)
            {
                path.cubicTo(right - shoulder * (1.0 - K), top, right,
                             top + radius * (1.0 - K), right, top + radius);
            }
            path.lineTo(right, roundEnd ? bottom - radius : bottom);
            if (roundEnd)
            {
                path.cubicTo(right, bottom - radius * (1.0 - K),
                             right - shoulder * (1.0 - K), bottom,
                             right - shoulder, bottom);
            }
            path.lineTo(left, bottom);
            break;
    }
    path.closeSubpath();
    return path;
}

QColor tabColorFill(QColor color, bool selected, bool windowFocused)
{
    auto alpha = color.alpha();
    const auto cap = selected ? 110 : 85;
    alpha = std::clamp(alpha, 0, cap);
    if (!windowFocused)
    {
        alpha = alpha * 2 / 3;
    }

    color.setAlpha(alpha);
    return color;
}

/// Most colors shown in the tab line.
constexpr size_t MAX_HIGHLIGHT_LINE_COLORS = 5;

QColor opaqueTabColor(QColor color)
{
    color.setAlpha(255);
    return color;
}
}  // namespace

QPainterPath classicTabPath(const QRect &rect, NotebookTabLocation location,
                            float scale, const Theme &theme, bool first,
                            bool last)
{
    const auto &appearance = theme.customization;
    const auto radius =
        std::min(appearance.tabCornerRadius * scale, 10.0F * scale);
    const bool individual = appearance.tabShape == ThemeTabShape::Individual;
    auto shape = QRectF(rect);
    if (individual)
    {
        const auto gap = appearance.tabSpacing * scale;
        if (location == NotebookTabLocation::Top ||
            location == NotebookTabLocation::Bottom)
        {
            shape.adjust(gap / 2, 0, -gap / 2, 0);
        }
        else
        {
            shape.adjust(0, gap / 2, 0, -gap / 2);
        }
    }
    return tabBackgroundPath(shape, location, radius, individual || first,
                             individual || last);
}

NotebookTab::NotebookTab(Notebook *notebook)
    : Button(notebook)
    , positionChangedAnimation_(this, "pos")
    , notebook_(notebook)
    , menu_(this)
{
    this->setContentCacheEnabled(false);
    this->setAcceptDrops(true);

    this->positionChangedAnimation_.setEasingCurve(
        QEasingCurve(QEasingCurve::InCubic));

    this->hoverWithoutEnterCheck_.setInterval(std::chrono::milliseconds(100));
    QObject::connect(
        &this->hoverWithoutEnterCheck_, &QTimer::timeout, this, [this] {
            if (!this->isVisible() ||
                !this->rect().contains(this->mapFromGlobal(QCursor::pos())))
            {
                // the leave event Qt doesn't send, as it sent no enter
                this->leaveEvent(nullptr);
            }
        });

    getSettings()->showTabCloseButton.connect(
        [this] {
            this->tabSizeChanged();
        },
        this->managedConnections_);
    // Titles in a paint: drawn again once a paint is known, and a moving one
    // on the selected tab with the GIFs
    this->managedConnections_.managedConnect(channelNamePaintsChanged(),
                                             [this] {
                                                 this->update();
                                             });
    getSettings()->channelNamePaints.connect(
        [this] {
            this->update();
        },
        this->managedConnections_, false);
    this->hoverAnimation_.setDuration(120);
    QObject::connect(&this->hoverAnimation_, &QVariantAnimation::valueChanged,
                     this, [this](const QVariant &value) {
                         this->hoverProgress_ = value.toReal();
                         this->update();
                     });
    getSettings()->useNewDesign.connect(
        [this] {
            this->tabSizeChanged();
        },
        this->managedConnections_, false);
    getSettings()->tabContent.connect(
        [this] {
            this->tabSizeChanged();
        },
        this->managedConnections_, false);
    this->managedConnections_.managedConnect(
        getApp()->getWindows()->layoutRequested, [this](Channel *) {
            if (this->isVisible() && this->avatarSpace() > 0)
            {
                this->update();
            }
        });
    this->managedConnections_.managedConnect(
        getApp()->getWindows()->gifRepaintRequested, [this] {
            if (this->titlePaintAnimated_ &&
                (this->selected_ ||
                 getSettings()->animateAllTabPaints.getValue()) &&
                this->isVisible())
            {
                this->update();
            }
        });
    getSettings()->tabStyle.connect(
        [this] {
            this->tabSizeChanged();
        },
        this->managedConnections_);
    getSettings()->showTabLive.connect(
        [this](auto, auto) {
            this->update();
        },
        this->managedConnections_);
    getSettings()->colorTabHighlightsByMessage.connect(
        [this](auto, auto) {
            this->update();
        },
        this->managedConnections_);
    getSettings()->multiColorTabHighlights.connect(
        [this](auto, auto) {
            this->update();
        },
        this->managedConnections_);
    getSettings()->fillTabWithHighlightColor.connect(
        [this](auto, auto) {
            this->update();
        },
        this->managedConnections_);

    this->setMouseTracking(true);

    this->menu_.addAction(u"Rename Tab…"_s, this, [this]() {
        this->showRenameDialog();
    });

    // XXX: this doesn't update after changing hotkeys

    this->menu_.addAction("Close Tab",
                          getApp()->getHotkeys()->getDisplaySequence(
                              HotkeyCategory::Window, "removeTab"),
                          [this]() {
                              this->notebook_->removePage(this->page);
                          });

    this->closeMultipleTabsMenu_ = new QMenu("Close Multiple Tabs", this);

    this->menu_.addMenu(this->closeMultipleTabsMenu_);
    getSettings()->tabDirection.connect(
        [this](int val) {
            this->recreateCloseMultipleTabsMenu(
                static_cast<NotebookTabLocation>(val));
        },
        this->signalHolder_);

    this->menu_.addAction(
        "Popup Tab",
        getApp()->getHotkeys()->getDisplaySequence(HotkeyCategory::Window,
                                                   "popup", {{"window"}}),
        [this]() {
            if (auto *container = dynamic_cast<SplitContainer *>(this->page))
            {
                container->popup();
            }
        });

    this->menu_.addAction("Duplicate Tab", [this]() {
        this->notebook_->duplicatePage(this->page);
    });

    this->highlightNewMessagesAction_ =
        new QAction("Mark Tab as Unread on New Messages", &this->menu_);
    this->highlightNewMessagesAction_->setCheckable(true);
    this->highlightNewMessagesAction_->setChecked(this->highlightEnabled_);
    QObject::connect(this->highlightNewMessagesAction_, &QAction::triggered,
                     [this](bool checked) {
                         this->highlightEnabled_ = checked;
                     });
    this->menu_.addAction(this->highlightNewMessagesAction_);

    this->alwaysShowAction_ =
        new QAction("Show tab while offline", &this->menu_);
    this->alwaysShowAction_->setToolTip("Show the tab while offline even if "
                                        "\"Only show live tabs\" is selected");
    this->alwaysShowAction_->setCheckable(true);
    this->alwaysShowAction_->setChecked(this->alwaysShow_);
    QObject::connect(this->alwaysShowAction_, &QAction::triggered,
                     [this](bool checked) {
                         this->alwaysShow_ = checked;
                         this->notebook_->refresh();
                     });
    this->menu_.addAction(this->alwaysShowAction_);

    this->pinAction_ = new QAction("Pin Tab", &this->menu_);
    this->pinAction_->setCheckable(true);
    QObject::connect(this->pinAction_, &QAction::triggered,
                     [this](bool checked) {
                         this->setPinned(checked);
                         getApp()->getWindows()->queueSave();
                     });
    this->menu_.addAction(this->pinAction_);

    auto *folderMenu = this->menu_.addMenu("Folder");
    QObject::connect(folderMenu, &QMenu::aboutToShow, this, [this, folderMenu] {
        this->fillFolderMenu(folderMenu);
    });

    this->menu_.setToolTipsVisible(true);

    this->menu_.addSeparator();

    this->notebook_->addNotebookActionsToMenu(&this->menu_);

    auto *tabColorMenu = this->menu_.addMenu("Tab Color");
    for (const auto &[name, color] : tabColorPresets())
    {
        auto *action = tabColorMenu->addAction(tabColorIcon(color), name);
        QObject::connect(action, &QAction::triggered, this, [this, color] {
            this->setCustomTabColor(color);
        });
    }

    tabColorMenu->addSeparator();
    auto *customColorAction =
        tabColorMenu->addAction("Custom Color...", this, [this] {
            auto initialColor = this->hasCustomTabColor()
                                    ? opaqueTabColor(this->getCustomTabColor())
                                    : QColor(255, 148, 67);
            auto *dialog = new ColorPickerDialog(initialColor, this);
            QObject::connect(dialog, &ColorPickerDialog::colorConfirmed, this,
                             [this](const QColor &color) {
                                 if (color.isValid())
                                 {
                                     this->setCustomTabColor(color);
                                 }
                             });
            dialog->show();
        });
    customColorAction->setIcon(tabColorIcon(QColor(255, 148, 67)));

    auto *resetTabColorAction =
        tabColorMenu->addAction("Reset to Default", this, [this] {
            this->resetCustomTabColor();
        });
    QObject::connect(
        tabColorMenu, &QMenu::aboutToShow, this, [this, resetTabColorAction] {
            resetTabColorAction->setEnabled(this->hasCustomTabColor());
        });
}

void NotebookTab::recreateCloseMultipleTabsMenu(
    const NotebookTabLocation tabLocation)
{
    this->closeMultipleTabsMenu_->clear();

    this->closeMultipleTabsMenu_->addAction("Close All Visible Tabs", [this]() {
        auto reply = QMessageBox::question(
            this, "Close All Visible Tabs",
            "Are you sure you want to close all visible tabs?",
            QMessageBox::Yes | QMessageBox::Cancel);

        if (reply != QMessageBox::Yes)
        {
            return;
        }

        for (int i = this->notebook_->getPageCount() - 1; i >= 0; --i)
        {
            auto *page = this->notebook_->getPageAt(i);

            auto *container = dynamic_cast<SplitContainer *>(page);
            if (!container)
            {
                continue;
            }

            auto *tab = container->getTab();
            if (!tab || !tab->isVisible())
            {
                continue;
            }

            this->notebook_->removePage(page);
        }
    });

    QString beforeSelectedName;
    QString afterSelectedName;
    switch (tabLocation)
    {
        case Top:
        case Bottom:
            beforeSelectedName = "Left";
            afterSelectedName = "Right";
            break;
        case Left:
        case Right:
            beforeSelectedName = "Top";
            afterSelectedName = "Bottom";
            break;
    }

    this->closeTabsBeforeSelectedAction_ =
        this->closeMultipleTabsMenu_->addAction(
            "Close Visible Tabs to " + beforeSelectedName,
            [this, beforeSelectedName]() {
                auto reply = QMessageBox::question(
                    this, "Close Visible Tabs to " + beforeSelectedName,
                    "Are you sure you want to close all visible tabs to the " +
                        beforeSelectedName.toLower() + "?",
                    QMessageBox::Yes | QMessageBox::Cancel);

                if (reply != QMessageBox::Yes)
                {
                    return;
                }

                std::vector<QWidget *> pagesToRemove;
                for (int i = 0; i < this->notebook_->getPageCount(); ++i)
                {
                    auto *page = this->notebook_->getPageAt(i);
                    if (page == this->page)
                    {
                        break;
                    }

                    auto *container = dynamic_cast<SplitContainer *>(page);
                    if (!container)
                    {
                        continue;
                    }

                    auto *tab = container->getTab();
                    if (!tab || !tab->isVisible())
                    {
                        continue;
                    }

                    pagesToRemove.push_back(page);
                }

                for (auto *page : pagesToRemove)
                {
                    this->notebook_->removePage(page);
                }
            });

    this->closeTabsAfterSelectedAction_ =
        this->closeMultipleTabsMenu_->addAction(
            "Close Visible Tabs to " + afterSelectedName,
            [this, afterSelectedName]() {
                auto reply = QMessageBox::question(
                    this, "Close Visible Tabs to " + afterSelectedName,
                    "Are you sure you want to close all visible tabs to the " +
                        afterSelectedName + "?",
                    QMessageBox::Yes | QMessageBox::Cancel);

                if (reply != QMessageBox::Yes)
                {
                    return;
                }

                for (int i = this->notebook_->getPageCount() - 1; i >= 0; --i)
                {
                    auto *p = this->notebook_->getPageAt(i);
                    if (p == this->page)
                    {
                        break;
                    }

                    auto *container = dynamic_cast<SplitContainer *>(p);
                    if (!container)
                    {
                        continue;
                    }

                    auto *tab = container->getTab();
                    if (!tab || !tab->isVisible())
                    {
                        continue;
                    }

                    this->notebook_->removePage(p);
                }
            });

    this->closeMultipleTabsMenu_->addAction(
        "Close Other Visible Tabs", [this]() {
            auto reply = QMessageBox::question(
                this, "Close Other Visible Tabs",
                "Are you sure you want to close all other visible tabs?",
                QMessageBox::Yes | QMessageBox::Cancel);

            if (reply != QMessageBox::Yes)
            {
                return;
            }

            for (int i = this->notebook_->getPageCount() - 1; i >= 0; --i)
            {
                auto *p = this->notebook_->getPageAt(i);
                if (p == this->page)
                {
                    continue;
                }

                auto *container = dynamic_cast<SplitContainer *>(p);
                if (!container)
                {
                    continue;
                }

                auto *tab = container->getTab();
                if (!tab || !tab->isVisible())
                {
                    continue;
                }

                this->notebook_->removePage(p);
            }
        });
}

void NotebookTab::showRenameDialog()
{
    auto *dialog = new QDialog(this);

    auto *vbox = new QVBoxLayout;

    auto *lineEdit = new QLineEdit;
    lineEdit->setText(this->getCustomTitle());
    lineEdit->setPlaceholderText(this->getDefaultTitle());
    lineEdit->selectAll();

    vbox->addWidget(new QLabel("Name:"));
    vbox->addWidget(lineEdit);
    vbox->addStretch(1);

    auto *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);

    vbox->addWidget(buttonBox);
    dialog->setLayout(vbox);

    QObject::connect(buttonBox, &QDialogButtonBox::accepted, [dialog] {
        dialog->accept();
        dialog->close();
    });

    QObject::connect(buttonBox, &QDialogButtonBox::rejected, [dialog] {
        dialog->reject();
        dialog->close();
    });

    dialog->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    dialog->setMinimumSize(dialog->minimumSizeHint().width() + 50,
                           dialog->minimumSizeHint().height() + 10);

    dialog->setWindowFlags(
        (dialog->windowFlags() & ~(Qt::WindowContextHelpButtonHint)) |
        Qt::Dialog | Qt::MSWindowsFixedSizeDialogHint);

    dialog->setWindowTitle("Rename Tab");

    if (dialog->exec() == QDialog::Accepted)
    {
        QString newTitle = lineEdit->text();
        this->setCustomTitle(newTitle);
    }
}

bool NotebookTab::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip)
    {
        auto *help = static_cast<QHelpEvent *>(event);
        const auto rect = this->getSoundRect();
        if (rect.contains(help->pos()))
        {
            QToolTip::showText(help->globalPos(),
                               this->sound_ == Sound::Playing ? u"Mute tab"_s
                                                              : u"Unmute tab"_s,
                               this, rect);
            return true;
        }
    }

    return Button::event(event);
}

void NotebookTab::themeChangedEvent()
{
    this->update();

    //    this->setMouseEffectColor(QColor("#999"));
    this->setMouseEffectColor(this->theme->tabs.regular.text);
}

void NotebookTab::growWidth(int width)
{
    this->growWidth_ = width;
}

int NotebookTab::normalTabWidthForHeight(int height) const
{
    float scale = this->scale();
    int width = 0;

    auto metrics = getApp()->getFonts()->getFontMetrics(FontStyle::UiTabs,
                                                        tabFontScale(scale));

    float compactDivider = getCompactDivider(getSettings()->tabStyle);
    if (this->showsOnlyPictures())
    {
        width = this->avatarSpace() - static_cast<int>(4 * scale) +
                (2 * this->contentOffset());
    }
    else if (modernstyle::enabled())
    {
        width = metrics.horizontalAdvance(this->getTitle()) +
                this->avatarSpace() + (2 * this->contentOffset()) +
                (this->hasXButton() ? height / 2 : 0) + 2;
    }
    else if (this->hasXButton())
    {
        width = static_cast<int>(metrics.horizontalAdvance(this->getTitle()) +
                                 (32 / compactDivider * scale));
    }
    else
    {
        width = static_cast<int>(metrics.horizontalAdvance(this->getTitle()) +
                                 (16 / compactDivider * scale));
    }

    if (!modernstyle::enabled() && !this->showsOnlyPictures())
    {
        width += this->avatarSpace();
    }

    if (this->sound_ != Sound::None)
    {
        width += static_cast<int>((SOUND_ICON_SIZE + SOUND_ICON_GAP) * scale);
    }

    if (static_cast<float>(height) > 150 * scale)
    {
        width = height;
    }
    else
    {
        const auto maxWidth = modernstyle::enabled() ? 170 : 150;
        width = std::clamp(width, height, static_cast<int>(maxWidth * scale));
    }

    return width;
}

void NotebookTab::refreshAndCommitSize(bool notify)
{
    this->refreshSize();
    this->commitSize(notify);
}

void NotebookTab::refreshSize()
{
    float scale = this->scale();
    auto height = static_cast<int>(notebookTabHeight() * scale);
    int width = this->normalTabWidthForHeight(height);
    this->setToolTip(this->showsOnlyPictures() ? this->getTitle() : QString());
    this->computedMinimumSize = {width, height};
}

void NotebookTab::commitSize(bool notify)
{
    auto size = this->computedMinimumSize;
    if (size.width() < this->growWidth_)
    {
        size.setWidth(this->growWidth_);
    }

    if (this->size() != size)
    {
        this->resize(size);
        if (notify)
        {
            this->notebook_->refresh();
        }
    }
}

QSize NotebookTab::minimumTabSize() const
{
    return this->computedMinimumSize;
}

int NotebookTab::minimumTabWidth() const
{
    return this->computedMinimumSize.width();
}

void NotebookTab::queueMove(QPoint to, bool animated)
{
    this->queuedMove = to;
    this->queuedMoveAnimated = animated;
}

void NotebookTab::commitMove()
{
    this->moveAnimated(this->queuedMove, this->queuedMoveAnimated);
}

const QString &NotebookTab::getCustomTitle() const
{
    return this->customTitle_;
}

void NotebookTab::setCustomTitle(const QString &newTitle)
{
    if (this->customTitle_ != newTitle)
    {
        this->customTitle_ = newTitle;
        this->titleUpdated();
    }
}

void NotebookTab::resetCustomTitle()
{
    this->setCustomTitle(QString());
}

bool NotebookTab::hasCustomTitle() const
{
    return !this->customTitle_.isEmpty();
}

void NotebookTab::setCustomTabColor(const QColor &color)
{
    if (!color.isValid())
    {
        return;
    }

    const auto normalizedColor = opaqueTabColor(color);
    if (this->customTabColor_ != normalizedColor)
    {
        this->customTabColor_ = normalizedColor;
        this->tabColorUpdated();
    }
}

void NotebookTab::resetCustomTabColor()
{
    if (this->customTabColor_.isValid())
    {
        this->customTabColor_ = QColor();
        this->tabColorUpdated();
    }
}

bool NotebookTab::hasCustomTabColor() const
{
    return this->customTabColor_.isValid();
}

const QColor &NotebookTab::getCustomTabColor() const
{
    return this->customTabColor_;
}

void NotebookTab::setDefaultTitle(const QString &title)
{
    if (this->defaultTitle_ != title)
    {
        this->defaultTitle_ = title;

        if (this->customTitle_.isEmpty())
        {
            this->titleUpdated();
        }
    }
}

const QString &NotebookTab::getDefaultTitle() const
{
    return this->defaultTitle_;
}

std::vector<NotebookTab::TitlePiece> NotebookTab::titlePieces() const
{
    const auto &title = this->getTitle();
    std::vector<TitlePiece> plain{{title, nullptr}};
    if (!getSettings()->channelNamePaints)
    {
        return plain;
    }
    auto *container = dynamic_cast<SplitContainer *>(this->page);
    if (container == nullptr)
    {
        return plain;
    }

    // The title the tab gets from its channels (as SplitContainer makes it),
    // in pieces
    std::vector<TitlePiece> pieces;
    QString generated;
    TwitchChannel *firstTwitch = nullptr;
    for (auto *split : container->getSplits())
    {
        const auto channel = split->getChannel();
        auto name = channel->getLocalizedName();
        if (name.isEmpty())
        {
            continue;
        }
        auto *twitchChannel = dynamic_cast<TwitchChannel *>(channel.get());
        if (firstTwitch == nullptr)
        {
            firstTwitch = twitchChannel;
        }
        if (!generated.isEmpty())
        {
            generated += QStringLiteral(", ");
            pieces.push_back({QStringLiteral(", "), nullptr});
        }
        generated += name;
        pieces.push_back({name, twitchChannel});
        if (twitchChannel != nullptr && twitchChannel->isAnonymous())
        {
            generated += QStringLiteral(" (anonymous)");
            pieces.push_back({QStringLiteral(" (anonymous)"), nullptr});
        }
    }
    if (title == generated)
    {
        return pieces;
    }
    // A name of its own: all of it in the paint of the selected split's
    // channel (of the first one while none is selected)
    if (auto *selected = container->getSelectedSplit(); selected != nullptr)
    {
        if (auto *twitchChannel =
                dynamic_cast<TwitchChannel *>(selected->getChannel().get()))
        {
            return {{title, twitchChannel}};
        }
    }
    if (firstTwitch != nullptr)
    {
        return {{title, firstTwitch}};
    }
    return plain;
}

const QString &NotebookTab::getTitle() const
{
    return this->customTitle_.isEmpty() ? this->defaultTitle_
                                        : this->customTitle_;
}

void NotebookTab::tabColorUpdated()
{
    // Queue up save because: Tab color changed
    getApp()->getWindows()->queueSave();
    this->update();
}

void NotebookTab::titleUpdated()
{
    // Queue up save because: Tab title changed
    getApp()->getWindows()->queueSave();
    this->refreshSize();
    this->update();
    this->notebook_->refresh();
}

bool NotebookTab::isSelected() const
{
    return this->selected_;
}

void NotebookTab::removeHighlightStateChangeSources(
    const HighlightSources &toRemove)
{
    for (const auto &[source, _] : toRemove)
    {
        this->removeHighlightSource(source);
    }
}

void NotebookTab::removeHighlightSource(
    const ChannelView::ChannelViewID &source)
{
    this->highlightSources_.erase(source);
    std::erase_if(this->highlightLineColors_, [&](const auto &entry) {
        return entry.source == source;
    });
}

void NotebookTab::newHighlightSourceAdded(const ChannelView &channelViewSource)
{
    auto channelViewId = channelViewSource.getID();
    this->removeHighlightSource(channelViewId);
    this->updateHighlightStateDueSourcesChange();

    for (auto *window : getApp()->getWindows()->windows())
    {
        auto &splitNotebook = window->getNotebook();
        for (int i = 0; i < splitNotebook.getPageCount(); ++i)
        {
            auto *splitContainer =
                dynamic_cast<SplitContainer *>(splitNotebook.getPageAt(i));
            if (splitContainer)
            {
                auto *tab = splitContainer->getTab();
                if (tab && tab != this)
                {
                    tab->removeHighlightSource(channelViewId);
                    tab->updateHighlightStateDueSourcesChange();
                }
            }
        }
    }
}

void NotebookTab::updateHighlightStateDueSourcesChange()
{
    auto newState = HighlightState::None;
    std::shared_ptr<QColor> newColor;
    std::size_t newestSequence = 0;

    for (const auto &[_, source] : this->highlightSources_)
    {
        if (source.state == HighlightState::Highlighted)
        {
            newState = HighlightState::Highlighted;
            if (source.sequence >= newestSequence)
            {
                newestSequence = source.sequence;
                newColor = source.color;
            }
        }
        else if (source.state == HighlightState::NewMessage &&
                 newState != HighlightState::Highlighted)
        {
            newState = HighlightState::NewMessage;
        }
    }

    if (newState != HighlightState::Highlighted)
    {
        newColor.reset();
        this->highlightLineColors_.clear();
    }

    if (this->highlightState_ != newState ||
        !colorsMatch(this->highlightColor_, newColor))
    {
        this->highlightState_ = newState;
        this->highlightColor_ = std::move(newColor);
        this->update();
    }
}

void NotebookTab::copyHighlightStateAndSourcesFrom(const NotebookTab *sourceTab)
{
    if (this->isSelected())
    {
        assert(this->highlightSources_.empty());
        assert(this->highlightState_ == HighlightState::None);
        return;
    }

    this->highlightSources_ = sourceTab->highlightSources_;
    this->highlightColor_ = sourceTab->highlightColor_;
    this->highlightLineColors_ = sourceTab->highlightLineColors_;
    this->lastHighlightSequence_ = sourceTab->lastHighlightSequence_;

    if (!this->highlightEnabled_ &&
        sourceTab->highlightState_ == HighlightState::NewMessage)
    {
        this->highlightColor_.reset();
        return;
    }

    if ((this->highlightState_ == sourceTab->highlightState_ &&
         colorsMatch(this->highlightColor_, sourceTab->highlightColor_)) ||
        (this->highlightState_ == HighlightState::Highlighted &&
         sourceTab->highlightState_ != HighlightState::Highlighted))
    {
        return;
    }

    this->highlightState_ = sourceTab->highlightState_;
    this->update();
}

void NotebookTab::setSelected(bool value)
{
    if (this->selected_ != value)
    {
        transitions::fadeChange(this, true);
    }
    this->selected_ = value;

    if (value)
    {
        for (auto *window : getApp()->getWindows()->windows())
        {
            auto &splitNotebook = window->getNotebook();
            for (int i = 0; i < splitNotebook.getPageCount(); ++i)
            {
                auto *splitContainer =
                    dynamic_cast<SplitContainer *>(splitNotebook.getPageAt(i));
                if (splitContainer)
                {
                    auto *tab = splitContainer->getTab();
                    if (tab && tab != this)
                    {
                        tab->removeHighlightStateChangeSources(
                            this->highlightSources_);
                        tab->updateHighlightStateDueSourcesChange();
                    }
                }
            }
        }
    }

    this->highlightSources_.clear();
    this->highlightLineColors_.clear();
    this->highlightColor_.reset();
    this->highlightState_ = HighlightState::None;
    this->highlightColor_.reset();

    this->update();
}

void NotebookTab::setInLastRow(bool value)
{
    if (this->isInLastRow_ != value)
    {
        this->isInLastRow_ = value;
        this->update();
    }
}

void NotebookTab::setTabLocation(NotebookTabLocation location)
{
    if (this->tabLocation_ != location)
    {
        this->tabLocation_ = location;
        this->update();
    }
}

bool NotebookTab::setRerun(bool isRerun)
{
    if (this->isRerun_ != isRerun)
    {
        this->isRerun_ = isRerun;
        this->update();
        return true;
    }

    return false;
}

bool NotebookTab::setLive(bool isLive)
{
    if (this->isLive_ != isLive)
    {
        this->isLive_ = isLive;
        this->update();
        return true;
    }

    return false;
}

bool NotebookTab::isLive() const
{
    return this->isLive_;
}

void NotebookTab::setSound(Sound sound)
{
    if (this->sound_ == sound)
    {
        return;
    }

    const bool resize = (this->sound_ == Sound::None) != (sound == Sound::None);
    this->sound_ = sound;
    if (sound == Sound::None)
    {
        this->mouseOverSound_ = false;
        this->mouseDownSound_ = false;
    }
    if (resize)
    {
        this->refreshSize();
        this->notebook_->refresh();
    }
    this->update();
}

HighlightState NotebookTab::highlightState() const
{
    return this->highlightState_;
}

void NotebookTab::setHighlightState(HighlightState newHighlightStyle)
{
    if (this->isSelected())
    {
        assert(this->highlightSources_.empty());
        assert(this->highlightState_ == HighlightState::None);
        return;
    }

    bool hadHighlightColor = this->highlightColor_ != nullptr;
    this->highlightSources_.clear();
    this->highlightLineColors_.clear();
    this->highlightColor_.reset();

    if (!this->highlightEnabled_ &&
        newHighlightStyle == HighlightState::NewMessage)
    {
        return;
    }

    if (this->highlightState_ == newHighlightStyle &&
        !(newHighlightStyle == HighlightState::Highlighted &&
          hadHighlightColor))
    {
        return;
    }

    if (this->highlightState_ == HighlightState::Highlighted &&
        newHighlightStyle != HighlightState::Highlighted)
    {
        return;
    }

    this->highlightState_ = newHighlightStyle;
    this->update();
}

void NotebookTab::updateHighlightState(const TabHighlight &highlight,
                                       const ChannelView &channelViewSource)
{
    const auto newHighlightStyle = highlight.state;

    if (this->isSelected())
    {
        assert(this->highlightSources_.empty());
        assert(this->highlightState_ == HighlightState::None);
        return;
    }

    if (!this->shouldMessageHighlight(channelViewSource))
    {
        return;
    }

    if (!this->highlightEnabled_ &&
        newHighlightStyle == HighlightState::NewMessage)
    {
        return;
    }

    // message is highlighting unvisible tab

    auto channelViewId = channelViewSource.getID();

    switch (newHighlightStyle)
    {
        case HighlightState::Highlighted:
            if (highlight.color)
            {
                // Oldest first. When full, the oldest one makes room so the
                // newest is always at the end.
                if (this->highlightLineColors_.size() >=
                    MAX_HIGHLIGHT_LINE_COLORS)
                {
                    this->highlightLineColors_.erase(
                        this->highlightLineColors_.begin());
                }
                this->highlightLineColors_.push_back({
                    .source = channelViewId,
                    .color = highlight.color,
                });
            }
            // override lower states
            this->highlightSources_.insert_or_assign(
                channelViewId, HighlightSource{
                                   .state = newHighlightStyle,
                                   .color = highlight.color,
                                   .sequence = ++this->lastHighlightSequence_,
                               });
            break;
        case HighlightState::NewMessage: {
            // only insert if no state already there to avoid overriding
            if (!this->highlightSources_.contains(channelViewId))
            {
                this->highlightSources_.emplace(
                    channelViewId,
                    HighlightSource{
                        .state = newHighlightStyle,
                        .sequence = ++this->lastHighlightSequence_,
                    });
            }
            break;
        }
        case HighlightState::None:
            break;
    }

    this->updateHighlightStateDueSourcesChange();
}

bool NotebookTab::shouldMessageHighlight(
    const ChannelView &channelViewSource) const
{
    for (auto *window : getApp()->getWindows()->windows())
    {
        auto *visibleSplitContainer = window->getNotebook().getSelectedPage();
        if (visibleSplitContainer != nullptr)
        {
            const auto &visibleSplits = visibleSplitContainer->getSplits();
            for (const auto &visibleSplit : visibleSplits)
            {
                if (channelViewSource.getID() ==
                    visibleSplit->getChannelView().getID())
                {
                    return false;
                }
            }
        }
    }

    return true;
}

void NotebookTab::setHighlightsEnabled(const bool &newVal)
{
    this->highlightNewMessagesAction_->setChecked(newVal);
    this->highlightEnabled_ = newVal;
}

bool NotebookTab::hasHighlightsEnabled() const
{
    return this->highlightEnabled_;
}

void NotebookTab::setAlwaysShow(bool newVal)
{
    this->alwaysShowAction_->setChecked(newVal);
    this->alwaysShow_ = newVal;
}

void NotebookTab::setPinned(bool value)
{
    this->pinAction_->setChecked(value);
    if (this->pinned_ != value)
    {
        this->pinned_ = value;
        this->notebook_->refresh();
    }
}

bool NotebookTab::isPinned() const
{
    return this->pinned_;
}

void NotebookTab::setFolder(TabFolder *folder)
{
    this->folder_ = folder;
    this->update();
}

TabFolder *NotebookTab::folder() const
{
    return this->folder_;
}

void NotebookTab::setDropTarget(bool value)
{
    this->dropTarget_ = value;
    this->update();
}

void NotebookTab::fillFolderMenu(QMenu *menu)
{
    menu->clear();
    for (auto *folder : this->notebook_->folders())
    {
        auto name = folder->name();
        auto *action = menu->addAction(tabColorIcon(folder->color()),
                                       name.replace(u'&', u"&&"_s));
        action->setEnabled(folder != this->folder_);
        QObject::connect(action, &QAction::triggered, this,
                         [this, target = QPointer<TabFolder>(folder)] {
                             if (target)
                             {
                                 this->notebook_->moveToFolder(this, target);
                             }
                         });
    }
    if (!menu->isEmpty())
    {
        menu->addSeparator();
    }
    menu->addAction(u"New Folder…"_s, this, [this] {
        this->notebook_->askForNewFolder(this);
    });
    if (this->folder_ != nullptr)
    {
        menu->addAction(u"Remove from Folder"_s, this, [this] {
            this->notebook_->moveToFolder(this, nullptr);
        });
    }
}

TwitchChannel *NotebookTab::pictureChannel() const
{
    auto *container = dynamic_cast<SplitContainer *>(this->page);
    if (container == nullptr)
    {
        return nullptr;
    }
    for (auto *split : container->getSplits())
    {
        const auto holder = split->getChannel();
        auto *channel = dynamic_cast<TwitchChannel *>(holder.get());
        if (channel != nullptr && !channel->getName().isEmpty())
        {
            return channel;
        }
    }
    return nullptr;
}

bool NotebookTab::alwaysShow() const
{
    return this->alwaysShow_;
}

QRect NotebookTab::getDesiredRect() const
{
    return QRect(this->positionAnimationDesiredPoint_, this->size());
}

void NotebookTab::tabSizeChanged()
{
    this->refreshAndCommitSize(true);
    this->update();
}

void NotebookTab::moveAnimated(QPoint targetPos, bool animated)
{
    this->positionAnimationDesiredPoint_ = targetPos;

    if (!animated || !this->notebook_->isVisible())
    {
        this->move(targetPos);
        return;
    }

    if (this->positionChangedAnimation_.state() ==
            QAbstractAnimation::Running &&
        this->positionChangedAnimation_.endValue() == targetPos)
    {
        return;
    }

    this->positionChangedAnimation_.stop();
    const bool glide = transitions::smoothAnimationsEnabled();
    this->positionChangedAnimation_.setEasingCurve(
        glide ? QEasingCurve::OutCubic : QEasingCurve::InCubic);
    this->positionChangedAnimation_.setDuration(glide ? 190 : 75);
    this->positionChangedAnimation_.setStartValue(this->pos());
    this->positionChangedAnimation_.setEndValue(targetPos);
    this->positionChangedAnimation_.start();
}

void NotebookTab::setVisibleEdgeFlags(bool first, bool last)
{
    if (this->isFirstVisible_ == first && this->isLastVisible_ == last)
    {
        return;
    }

    this->isFirstVisible_ = first;
    this->isLastVisible_ = last;
    this->update();
}

int notebookTabHeight()
{
    if (getSettings()->tabContent.getEnum() == TabContent::Picture)
    {
        return 34;
    }
    return modernstyle::enabled() ? 30 : 28;
}

bool NotebookTab::isVertical() const
{
    return this->tabLocation_ == NotebookTabLocation::Left ||
           this->tabLocation_ == NotebookTabLocation::Right;
}

void NotebookTab::animateHover(bool hovered)
{
    const qreal target = hovered ? 1 : 0;
    this->hoverAnimation_.stop();
    if (!modernstyle::animationsEnabled())
    {
        this->hoverProgress_ = target;
        return;
    }
    this->hoverAnimation_.setStartValue(this->hoverProgress_);
    this->hoverAnimation_.setEndValue(target);
    this->hoverAnimation_.start();
}

std::vector<TwitchChannel *> NotebookTab::avatarChannels() const
{
    std::vector<TwitchChannel *> channels;
    auto *container = dynamic_cast<SplitContainer *>(this->page);
    if (container == nullptr ||
        getSettings()->tabContent.getEnum() == TabContent::Name)
    {
        return channels;
    }
    for (auto *split : container->getSplits())
    {
        const auto holder = split->getChannel();
        auto *channel = dynamic_cast<TwitchChannel *>(holder.get());
        if (channel != nullptr && !channel->getName().isEmpty() &&
            channels.size() < MAX_TAB_PICTURES)
        {
            channels.push_back(channel);
        }
    }
    return channels;
}

bool NotebookTab::showsOnlyPictures() const
{
    return getSettings()->tabContent.getEnum() == TabContent::Picture &&
           !this->avatarChannels().empty();
}

int NotebookTab::avatarSize() const
{
    const bool large =
        getSettings()->tabContent.getEnum() == TabContent::Picture;
    return static_cast<int>(static_cast<float>(large ? 26 : 20) *
                            this->scale());
}

int NotebookTab::avatarSpace() const
{
    const auto count = static_cast<int>(this->avatarChannels().size());
    const auto gap = static_cast<int>(4 * this->scale());
    return count * (this->avatarSize() + gap);
}

int NotebookTab::contentOffset() const
{
    const auto divider = getCompactDivider(getSettings()->tabStyle);
    const float offset = modernstyle::enabled() ? 6 : 4;
    return static_cast<int>(this->scale() * offset / divider);
}

void NotebookTab::paintAvatar(QPainter &painter, const QColor &textColor)
{
    const auto channels = this->avatarChannels();
    if (channels.empty())
    {
        return;
    }
    const auto colors = modernstyle::colors(*this->theme);
    const auto size = this->avatarSize();
    const auto gap = static_cast<int>(4 * this->scale());
    auto left = this->contentOffset();
    if (this->showsOnlyPictures() && this->sound_ == Sound::None &&
        !this->isVertical())
    {
        left = (this->width() - this->avatarSpace() + gap) / 2;
    }
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing |
                           QPainter::SmoothPixmapTransform);
    for (auto *channel : channels)
    {
        const auto login = channel->getName();
        const QRectF rect(left, (this->height() - size) / 2.0, size, size);
        left += size + gap;
        const auto image = ChannelAvatars::instance().get(login);
        const auto pixmap = image ? image->pixmapOrLoad() : std::nullopt;
        QPainterPath circle;
        circle.addEllipse(rect);
        if (pixmap)
        {
            painter.save();
            painter.setClipPath(circle);
            painter.drawPixmap(rect, *pixmap, pixmap->rect());
            painter.restore();
        }
        else
        {
            painter.fillPath(circle, colors.border);
            painter.setPen(textColor);
            painter.drawText(rect, Qt::AlignCenter, login.left(2).toUpper());
        }
        if (this->selected_ && this->showsOnlyPictures())
        {
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(colors.accent, 2 * this->scale()));
            painter.drawEllipse(rect);
        }
    }
    painter.restore();
}

void NotebookTab::paintModernBackground(QPainter &painter,
                                        const QColor &highlightLine)
{
    const auto scale = this->scale();
    const auto colors = modernstyle::colors(*this->theme);
    const auto pill = QRectF(this->rect());
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);

    const auto shape = modernstyle::hoverShape(pill, this->scale());
    if (this->hasCustomTabColor())
    {
        auto color = this->getCustomTabColor();
        color.setAlphaF(this->selected_ ? 0.55F : 0.28F);
        painter.fillPath(shape, color);
    }
    else if (this->selected_)
    {
        painter.fillPath(shape, colors.border);
    }
    if (!this->selected_ && this->hoverProgress_ > 0)
    {
        auto hover = colors.text;
        hover.setAlphaF(0.08F * static_cast<float>(this->hoverProgress_));
        painter.fillPath(shape, hover);
    }

    if (!this->isLastVisible_)
    {
        const auto inset = (this->isVertical() ? 10 : 8) * scale;
        const auto separator = this->isVertical()
                                   ? QRectF(inset, pill.bottom() - 1,
                                            pill.width() - (2 * inset), 1)
                                   : QRectF(pill.right() - 1, inset, 1,
                                            pill.height() - (2 * inset));
        painter.fillRect(separator, colors.border);
    }

    const bool highlighted =
        this->highlightState_ == HighlightState::Highlighted;
    if (highlighted && !this->selected_)
    {
        const auto thickness = 2 * scale;
        auto line = pill;
        switch (this->tabLocation_)
        {
            case NotebookTabLocation::Top:
                line.setHeight(thickness);
                break;
            case NotebookTabLocation::Bottom:
                line.setTop(line.bottom() - thickness);
                break;
            case NotebookTabLocation::Left:
                line.setWidth(thickness);
                break;
            case NotebookTabLocation::Right:
                line.setLeft(line.right() - thickness);
                break;
        }
        const auto inset = 8 * scale;
        if (this->isVertical())
        {
            line.adjust(0, inset, 0, -inset);
        }
        else
        {
            line.adjust(inset, 0, -inset, 0);
        }
        painter.setBrush(highlightLine);
        painter.drawRoundedRect(line, thickness / 2, thickness / 2);
    }

    if ((this->isLive_ || this->isRerun_) && getSettings()->showTabLive)
    {
        painter.setBrush(this->isLive_ ? this->theme->tabs.liveIndicator
                                       : this->theme->tabs.rerunIndicator);
        const auto diameter = 6 * scale;
        painter.drawEllipse(QRectF(pill.right() - diameter - (3 * scale),
                                   pill.top() + (3 * scale), diameter,
                                   diameter));
    }
    painter.restore();
}

void NotebookTab::paintEvent(QPaintEvent *)
{
    auto *app = getApp();
    QPainter painter(this);
    float scale = this->scale();

    painter.setFont(
        app->getFonts()->getFont(FontStyle::UiTabs, tabFontScale(scale)));
    auto metrics =
        app->getFonts()->getFontMetrics(FontStyle::UiTabs, tabFontScale(scale));

    int height = int(scale * notebookTabHeight());

    // select the right tab colors
    Theme::TabColors colors;

    if (this->selected_)
    {
        colors = this->theme->tabs.selected;
    }
    else if (this->highlightState_ == HighlightState::Highlighted)
    {
        colors = this->theme->tabs.highlighted;
    }
    else if (this->highlightState_ == HighlightState::NewMessage)
    {
        colors = this->theme->tabs.newMessage;
    }
    else
    {
        colors = this->theme->tabs.regular;
    }

    bool windowFocused = this->window() == QApplication::activeWindow();

    // A highlight with a color fills the whole tab, over its own color
    const bool fillWithHighlight =
        getSettings()->colorTabHighlightsByMessage &&
        getSettings()->fillTabWithHighlightColor && !this->selected_ &&
        this->highlightState_ == HighlightState::Highlighted &&
        this->highlightColor_ != nullptr && this->highlightColor_->isValid();
    const bool useCustomColor = this->hasCustomTabColor() && !fillWithHighlight;

    QBrush tabBackground;
    if (useCustomColor)
    {
        // Use custom tab color if set
        QColor customColor = this->getCustomTabColor();
        // Apply slight dimming when window is unfocused
        if (!windowFocused)
        {
            customColor = customColor.darker(110);
        }
        tabBackground = customColor;
    }
    else
    {
        // Use theme colors when no custom color is set
        tabBackground = /*this->mouseOver_ ? colors.backgrounds.hover
                                     :*/
            (windowFocused ? colors.backgrounds.regular
                           : colors.backgrounds.unfocused);
    }

    const bool modern = modernstyle::enabled();
    if (modern)
    {
        const bool colored =
            getSettings()->colorTabHighlightsByMessage &&
            this->highlightState_ == HighlightState::Highlighted &&
            this->highlightColor_ != nullptr &&
            this->highlightColor_->isValid();
        this->paintModernBackground(
            painter, colored ? makeTabHighlightLineColor(*this->highlightColor_,
                                                         windowFocused)
                             : colors.line.regular);
    }

    auto selectionOffset = ceil((this->selected_ ? 0.f : 1.f) * scale);

    if (!modern)
    {
        // fill the tab background
        auto bgRect = this->rect();
        switch (this->tabLocation_)
        {
            case NotebookTabLocation::Top:
                bgRect.setTop(selectionOffset);
                break;
            case NotebookTabLocation::Left:
                bgRect.setLeft(selectionOffset);
                break;
            case NotebookTabLocation::Right:
                bgRect.setRight(bgRect.width() - selectionOffset);
                break;
            case NotebookTabLocation::Bottom:
                bgRect.setBottom(bgRect.height() - selectionOffset);
                break;
        }

        const auto backgroundPath =
            classicTabPath(bgRect, this->tabLocation_, scale, *this->theme,
                           this->isFirstVisible_, this->isLastVisible_);
        painter.setRenderHint(QPainter::Antialiasing,
                              this->theme->customization.tabCornerRadius > 0);
        painter.fillPath(backgroundPath, tabBackground);

        if (fillWithHighlight)
        {
            painter.fillPath(backgroundPath,
                             tabColorFill(*this->highlightColor_,
                                          this->selected_, windowFocused));
        }
        else if (useCustomColor)
        {
            painter.fillPath(backgroundPath,
                             tabColorFill(this->customTabColor_,
                                          this->selected_, windowFocused));
        }
        painter.setRenderHint(QPainter::Antialiasing, false);

        // The line follows the shape of the tab.
        painter.save();
        painter.setClipPath(backgroundPath);

        // draw color indicator line
        auto lineThickness = ceil((this->selected_ ? 2.f : 1.f) * scale);
        auto lineColor =
            this->mouseOver_
                ? colors.line.hover
                : (windowFocused ? colors.line.regular : colors.line.unfocused);
        if (getSettings()->colorTabHighlightsByMessage &&
            this->highlightState_ == HighlightState::Highlighted &&
            this->highlightColor_ != nullptr &&
            this->highlightColor_->isValid())
        {
            lineColor = makeTabHighlightLineColor(*this->highlightColor_,
                                                  windowFocused);
        }

        QRect lineRect;
        switch (this->tabLocation_)
        {
            case NotebookTabLocation::Top:
                lineRect = QRect(bgRect.left(), bgRect.y(), bgRect.width(),
                                 lineThickness);
                break;
            case NotebookTabLocation::Left:
                lineRect = QRect(bgRect.x(), bgRect.top(), lineThickness,
                                 bgRect.height());
                break;
            case NotebookTabLocation::Right:
                lineRect = QRect(bgRect.right() - lineThickness, bgRect.top(),
                                 lineThickness, bgRect.height());
                break;
            case NotebookTabLocation::Bottom:
                lineRect = QRect(bgRect.left(), bgRect.bottom() - lineThickness,
                                 bgRect.width(), lineThickness);
                break;
        }

        std::vector<QColor> lineColors;
        if (getSettings()->colorTabHighlightsByMessage &&
            getSettings()->multiColorTabHighlights &&
            this->highlightState_ == HighlightState::Highlighted)
        {
            for (const auto &entry : this->highlightLineColors_)
            {
                if (entry.color && entry.color->isValid())
                {
                    lineColors.push_back(
                        makeTabHighlightLineColor(*entry.color, windowFocused));
                }
            }
        }

        if (lineColors.size() > 1)
        {
            // One part per highlight, oldest at the start.
            const bool horizontal =
                this->tabLocation_ == NotebookTabLocation::Top ||
                this->tabLocation_ == NotebookTabLocation::Bottom;
            const auto length =
                horizontal ? lineRect.width() : lineRect.height();
            const auto count = static_cast<int>(lineColors.size());
            for (int i = 0; i < count; ++i)
            {
                const auto start = length * i / count;
                const auto end = length * (i + 1) / count;
                auto part = lineRect;
                if (horizontal)
                {
                    part.setLeft(lineRect.left() + start);
                    part.setWidth(end - start);
                }
                else
                {
                    part.setTop(lineRect.top() + start);
                    part.setHeight(end - start);
                }
                painter.fillRect(part, lineColors[static_cast<size_t>(i)]);
            }
        }
        else
        {
            painter.fillRect(lineRect, lineColor);
        }
        painter.restore();
    }

    this->paintAvatar(painter, colors.text);

    // draw live indicator
    if (!modern && (this->isLive_ || this->isRerun_) &&
        getSettings()->showTabLive)
    {
        // Live overrides rerun
        QBrush b;
        if (this->isLive_)
        {
            painter.setPen(this->theme->tabs.liveIndicator);
            b.setColor(this->theme->tabs.liveIndicator);
        }
        else
        {
            painter.setPen(this->theme->tabs.rerunIndicator);
            b.setColor(this->theme->tabs.rerunIndicator);
        }

        painter.setRenderHint(QPainter::Antialiasing);
        b.setStyle(Qt::SolidPattern);
        painter.setBrush(b);

        auto x = this->width() - (7 * scale);
        auto y = 4 * scale;
        auto diameter = 4 * scale;
        QRect liveIndicatorRect(x, y, diameter, diameter);
        translateRectForLocation(liveIndicatorRect, this->tabLocation_,
                                 this->selected_ ? 0 : -1);
        painter.drawEllipse(liveIndicatorRect);
    }

    // set the pen color
    painter.setPen(colors.text);

    float compactDivider = getCompactDivider(getSettings()->tabStyle);
    // set area for text
    int rectW =
        (!getSettings()->showTabCloseButton ? 0
                                            : int(16 * scale / compactDivider));
    QRect rect(0, 0, this->width() - rectW, height);

    // draw text
    QRect textRect = this->getContentRect();

    const QRect soundRect = this->getSoundRect();
    if (!soundRect.isNull())
    {
        this->paintSoundIcon(painter, soundRect, colors.text);
        // the icon is centered together with the title
        textRect.setLeft(soundRect.right() + 1 +
                         static_cast<int>(SOUND_ICON_GAP * scale));
    }

    int width = metrics.horizontalAdvance(this->getTitle());
    Qt::Alignment alignment =
        width > textRect.width() || !soundRect.isNull() ||
                (this->isVertical() && this->avatarSpace() > 0)
            ? Qt::AlignLeft | Qt::AlignVCenter
            : Qt::AlignHCenter | Qt::AlignVCenter;

    QTextOption option(alignment);
    option.setWrapMode(QTextOption::NoWrap);
    // With paints on channel names: each channel's name in its streamer's
    // paint, else at least in their Twitch color instead of the gray
    const auto pieces = this->titlePieces();
    this->titlePaintAnimated_ = false;
    if (this->showsOnlyPictures())
    {
        painter.setPen(colors.text);
    }
    else if (pieces.size() == 1 && pieces.front().channel == nullptr)
    {
        painter.drawText(textRect, this->getTitle(), option);
    }
    else
    {
        const auto font = painter.font();
        qreal left = textRect.left();
        if (alignment.testFlag(Qt::AlignHCenter))
        {
            left += (textRect.width() - width) / 2.0;
        }
        for (const auto &piece : pieces)
        {
            const auto pieceWidth = metrics.horizontalAdvance(piece.text);
            const QRectF pieceRect(left, textRect.top(), pieceWidth,
                                   textRect.height());
            left += pieceWidth;
            if (left - pieceWidth > textRect.right())
            {
                break;  // beyond the tab
            }
            std::shared_ptr<Paint> paint;
            QColor nameColor;
            if (piece.channel != nullptr)
            {
                paint = channelNamePaint(piece.channel->getName(),
                                         piece.channel->roomId());
                nameColor = channelNameColor(*piece.channel);
            }
            if (paint != nullptr)
            {
                this->titlePaintAnimated_ =
                    this->titlePaintAnimated_ || paint->animated();
                drawPaintedName(painter, pieceRect, piece.text, font,
                                nameColor.isValid() ? nameColor : colors.text,
                                *paint, Qt::AlignLeft | Qt::AlignVCenter,
                                scale);
                continue;
            }
            painter.setPen(nameColor.isValid() ? nameColor : colors.text);
            QTextOption pieceOption(Qt::AlignLeft | Qt::AlignVCenter);
            pieceOption.setWrapMode(QTextOption::NoWrap);
            painter.drawText(pieceRect, piece.text, pieceOption);
        }
        painter.setPen(colors.text);
    }

    // draw close x
    if (this->shouldDrawXButton())
    {
        painter.setRenderHint(QPainter::Antialiasing, false);

        QRect xRect = this->getXRect();
        if (!xRect.isNull())
        {
            painter.setBrush(QColor("#fff"));

            if (this->mouseOverX_)
            {
                painter.fillRect(xRect, QColor(0, 0, 0, 64));

                if (this->mouseDownX_)
                {
                    painter.fillRect(xRect, QColor(0, 0, 0, 64));
                }
            }

            int a = static_cast<int>(scale * 4);

            painter.drawLine(xRect.topLeft() + QPoint(a, a),
                             xRect.bottomRight() + QPoint(-a, -a));
            painter.drawLine(xRect.topRight() + QPoint(-a, a),
                             xRect.bottomLeft() + QPoint(a, -a));
        }
    }

    // draw mouse over effect
    if (!this->selected_ && !modern)
    {
        this->fancyPaint(painter);
    }

    // draw line at border
    if (!this->selected_ && this->isInLastRow_ && !modern)
    {
        QRect borderRect;
        switch (this->tabLocation_)
        {
            case NotebookTabLocation::Top:
                borderRect = QRect(0, this->height() - 1, this->width(), 1);
                break;
            case NotebookTabLocation::Left:
                borderRect = QRect(this->width() - 1, 0, 1, this->height());
                break;
            case NotebookTabLocation::Right:
                borderRect = QRect(0, 0, 1, this->height());
                break;
            case NotebookTabLocation::Bottom:
                borderRect = QRect(0, 0, this->width(), 1);
                break;
        }
        painter.fillRect(borderRect, app->getThemes()->window.background);
    }

    if (this->folder_ != nullptr)
    {
        TabFolder::paintLine(painter, this->rect(), this->tabLocation_,
                             this->folder_->color());
    }
    if (this->dropTarget_)
    {
        TabFolder::paintDropTarget(painter, this->rect(), scale,
                                   this->notebook_->nextFolderColor());
    }
}

bool NotebookTab::hasXButton() const
{
    if (this->showsOnlyPictures())
    {
        return false;
    }
    return getSettings()->showTabCloseButton &&
           this->notebook_->getAllowUserTabManagement();
}

bool NotebookTab::shouldDrawXButton() const
{
    return this->hasXButton() && (this->mouseOver_ || this->selected_);
}

void NotebookTab::showContextMenu(QPoint position)
{
    this->menu_.popup(position + QPoint(0, 8));

    const int visibleTabCount = this->notebook_->getVisibleTabCount();
    const int selectedTabIndex = this->notebook_->visibleIndexOf(this->page);

    this->closeMultipleTabsMenu_->setEnabled(visibleTabCount > 1 &&
                                             this->isVisible());

    this->closeTabsBeforeSelectedAction_->setEnabled(selectedTabIndex > 0);
    this->closeTabsAfterSelectedAction_->setEnabled(
        selectedTabIndex != -1 && selectedTabIndex < (visibleTabCount - 1));
}

void NotebookTab::askToClose()
{
    auto reply =
        QMessageBox::question(this->notebook_, "Remove this tab",
                              "Are you sure that you want to remove this tab?",
                              QMessageBox::Yes | QMessageBox::Cancel);

    if (reply == QMessageBox::Yes)
    {
        this->notebook_->removePage(this->page);
    }
}

void NotebookTab::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton &&
        this->getSoundRect().contains(event->pos()))
    {
        // mutes without selecting the tab
        this->mouseDownSound_ = true;
        this->update();
        return;
    }

    if (event->button() == Qt::LeftButton)
    {
        this->mouseDown_ = true;
        this->mouseDownX_ = this->getXRect().contains(event->pos());

        this->notebook_->select(this->page);
    }

    this->update();

    if (this->notebook_->getAllowUserTabManagement())
    {
        switch (event->button())
        {
            case Qt::RightButton: {
                this->showContextMenu(event->globalPosition().toPoint());
            }
            break;
            default:;
        }
    }
}

void NotebookTab::mouseReleaseEvent(QMouseEvent *event)
{
    if (this->mouseDownSound_)
    {
        this->mouseDownSound_ = false;
        if (event->button() == Qt::LeftButton &&
            this->getSoundRect().contains(event->pos()))
        {
            if (auto *container = dynamic_cast<SplitContainer *>(this->page))
            {
                container->toggleMuted();
            }
        }
        this->update();
        return;
    }

    if (std::exchange(this->mouseDown_, false))
    {
        this->notebook_->finishTabDrag(this);
    }

    if (event->button() == Qt::MiddleButton &&
        this->notebook_->getAllowUserTabManagement())
    {
        if (this->rect().contains(event->pos()))
        {
            this->askToClose();
        }
    }
    else
    {
        if (this->hasXButton() && this->mouseDownX_ &&
            this->getXRect().contains(event->pos()))
        {
            this->mouseDownX_ = false;

            this->askToClose();
        }
        else
        {
            this->update();
        }
    }
}

void NotebookTab::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton &&
        this->getSoundRect().contains(event->pos()))
    {
        // a quick second click on the icon shouldn't rename the tab
        this->mousePressEvent(event);
        return;
    }

    const auto canRenameTab = this->notebook_->getAllowUserTabManagement() &&
                              getSettings()->disableTabRenamingOnClick == false;

    if (event->button() == Qt::LeftButton && canRenameTab)
    {
        this->showRenameDialog();
    }
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void NotebookTab::enterEvent(QEnterEvent *event)
#else
void NotebookTab::enterEvent(QEvent *event)
#endif
{
    // A real enter: Qt sends the leave event again
    this->hoverWithoutEnterCheck_.stop();
    this->mouseOver_ = true;
    this->animateHover(true);
    this->leaveOtherTabs();

    this->update();

    Button::enterEvent(event);
}

void NotebookTab::leaveOtherTabs()
{
    if (this->parentWidget() == nullptr)
    {
        return;
    }
    const auto cursor = QCursor::pos();
    const auto tabs = this->parentWidget()->findChildren<NotebookTab *>(
        Qt::FindDirectChildrenOnly);
    for (auto *tab : tabs)
    {
        if (tab != this && tab->mouseOver_ &&
            !tab->rect().contains(tab->mapFromGlobal(cursor)))
        {
            tab->leaveEvent(nullptr);
        }
    }
}

void NotebookTab::leaveEvent(QEvent *event)
{
    this->hoverWithoutEnterCheck_.stop();
    this->mouseOverX_ = false;
    this->mouseOverSound_ = false;
    this->mouseOver_ = false;
    this->animateHover(false);

    this->update();

    Button::leaveEvent(event);
}

void NotebookTab::dragEnterEvent(QDragEnterEvent *event)
{
    if (!event->mimeData()->hasFormat("chatterino/split"))
    {
        return;
    }

    if (!isDraggingSplit())
    {
        // Ensure dragging a split from a different Chatterino instance doesn't switch tabs around
        return;
    }

    event->acceptProposedAction();

    if (this->notebook_->getAllowUserTabManagement())
    {
        this->notebook_->select(this->page);
    }
}

void NotebookTab::dropEvent(QDropEvent *event)
{
    if (!event->mimeData()->hasFormat("chatterino/split"))
    {
        return;
    }

    if (!isDraggingSplit())
    {
        // Ensure dragging a split from a different Chatterino instance doesn't switch tabs around
        return;
    }

    auto *draggedSplit = dynamic_cast<Split *>(event->source());
    if (!draggedSplit)
    {
        qCDebug(chatterinoWidget)
            << "Dropped something that wasn't a split onto a notebook button";
        return;
    }

    if (auto *container = dynamic_cast<SplitContainer *>(this->page))
    {
        event->acceptProposedAction();
        container->insertSplit(draggedSplit);
    }
}

void NotebookTab::mouseMoveEvent(QMouseEvent *event)
{
    if (!this->mouseOver_)
    {
        // Qt sent no enter event before this move
        this->mouseOver_ = true;
        this->hoverWithoutEnterCheck_.start();
        this->leaveOtherTabs();
        this->update();
        Button::enterEvent(nullptr);
    }
    const bool overSound = this->getSoundRect().contains(event->pos());
    if (overSound != this->mouseOverSound_)
    {
        this->mouseOverSound_ = overSound;
        this->update();
    }

    if (getSettings()->showTabCloseButton &&
        this->notebook_->getAllowUserTabManagement())
    {
        bool overX = this->getXRect().contains(event->pos());

        if (overX != this->mouseOverX_)
        {
            // Over X state has been changed (we either left or entered it;
            this->mouseOverX_ = overX;

            this->update();
        }
    }

    QPoint relPoint = this->mapToParent(event->pos());

    if (this->mouseDown_ && this->notebook_->getAllowUserTabManagement())
    {
        this->notebook_->dragTab(this, relPoint);
    }

    Button::mouseMoveEvent(event);
}

void NotebookTab::wheelEvent(QWheelEvent *event)
{
    this->notebook_->scrollTabs(event);
}

void NotebookTab::update()
{
    Button::update();
    if (this->folder_ != nullptr)
    {
        this->folder_->update();
    }
    this->notebook_->tabUpdated();
}

QRect NotebookTab::getXRect() const
{
    QRect rect = this->rect();
    float s = this->scale();
    int size = static_cast<int>(16 * s);

    int centerAdjustment = this->tabLocation_ == NotebookTabLocation::Top
                               ? (size / 3)   // slightly off true center
                               : (size / 2);  // true center

    float compactReducer = getCompactReducer(getSettings()->tabStyle);
    QRect xRect(rect.right() - static_cast<int>((20 - compactReducer) * s),
                rect.center().y() - centerAdjustment, size, size);

    if (this->selected_)
    {
        translateRectForLocation(xRect, this->tabLocation_, 1);
    }

    return xRect;
}

QRect NotebookTab::getContentRect() const
{
    const auto offset = this->contentOffset();
    const auto height = static_cast<int>(
        this->scale() * static_cast<float>(notebookTabHeight()));

    QRect rect(offset, 0, this->width() - offset - offset, height);
    if (!modernstyle::enabled())
    {
        translateRectForLocation(rect, this->tabLocation_,
                                 this->selected_ ? -1 : -2);
    }
    rect.setLeft(rect.left() + this->avatarSpace());

    if (this->shouldDrawXButton())
    {
        rect.setRight(rect.right() - this->height() / 2);
    }

    return rect;
}

QRect NotebookTab::getSoundRect() const
{
    if (this->sound_ == Sound::None)
    {
        return {};
    }

    float scale = this->scale();
    auto metrics = getApp()->getFonts()->getFontMetrics(FontStyle::UiTabs,
                                                        tabFontScale(scale));
    auto content = this->getContentRect();
    int size = static_cast<int>(SOUND_ICON_SIZE * scale);

    // centered together with the title if both fit
    int width = size + static_cast<int>(SOUND_ICON_GAP * scale) +
                static_cast<int>(metrics.horizontalAdvance(this->getTitle()));
    int left = content.left() + std::max(0, (content.width() - width) / 2);

    return {left, content.center().y() - (size / 2), size, size};
}

void NotebookTab::paintSoundIcon(QPainter &painter, QRect rect, QColor color)
{
    if (this->mouseOverSound_)
    {
        painter.fillRect(rect,
                         QColor(0, 0, 0, this->mouseDownSound_ ? 128 : 64));
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    // drawn on a 16x16 grid, the player's icons are too thin for this size
    painter.translate(rect.topLeft());
    painter.scale(rect.width() / 16.0, rect.height() / 16.0);

    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPolygon(
        QPolygonF{{2, 6}, {5, 6}, {9, 2.5}, {9, 13.5}, {5, 10}, {2, 10}});

    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap));
    painter.setBrush(Qt::NoBrush);
    if (this->sound_ == Sound::Muted)
    {
        painter.drawLine(QPointF(11, 6), QPointF(15, 10));
        painter.drawLine(QPointF(11, 10), QPointF(15, 6));
    }
    else
    {
        // in 1/16th of a degree
        painter.drawArc(QRectF(6.2, 5.2, 5.6, 5.6), -50 * 16, 100 * 16);
        painter.drawArc(QRectF(3.5, 2.5, 11, 11), -50 * 16, 100 * 16);
    }

    painter.restore();
}

}  // namespace chatterino
