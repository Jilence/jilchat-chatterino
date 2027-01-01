// SPDX-FileCopyrightText: 2016 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/Notebook.hpp"

#include "Application.hpp"
#include "common/Args.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/hotkeys/HotkeyCategory.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "singletons/Settings.hpp"
#include "singletons/StreamerMode.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/buttons/DrawnButton.hpp"
#include "widgets/buttons/InitUpdateButton.hpp"
#include "widgets/buttons/LabelButton.hpp"
#include "widgets/buttons/PixmapButton.hpp"
#include "widgets/buttons/SvgButton.hpp"
#include "widgets/dialogs/SettingsDialog.hpp"
#include "widgets/dialogs/switcher/QuickSwitcherPopup.hpp"
#include "widgets/helper/ChannelSidebar.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/helper/NotebookTab.hpp"
#include "widgets/helper/TabFolder.hpp"
#include "widgets/helper/Transitions.hpp"
#include "widgets/splits/Split.hpp"
#include "widgets/splits/SplitContainer.hpp"
#include "widgets/Window.hpp"

#include <QActionGroup>
#include <QDebug>
#include <QFile>
#include <QFormLayout>
#include <QLayout>
#include <QList>
#include <QPointer>
#include <QStandardPaths>
#include <QUuid>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <ranges>
#include <span>
#include <utility>

namespace chatterino {

namespace {

constexpr double DROP_EDGE = 0.25;
constexpr int DROP_HOLD_MS = 500;

}  // namespace

struct Notebook::LayoutItem {
    NotebookTab *tab = nullptr;
    TabFolder *folder = nullptr;

    decltype(auto) with(auto &&action) const
    {
        return this->tab != nullptr ? action(*this->tab)
                                    : action(*this->folder);
    }

    int minimumTabWidth() const
    {
        return this->with([](const auto &widget) {
            return widget.minimumTabWidth();
        });
    }

    void growWidth(int width) const
    {
        this->with([&](auto &widget) {
            widget.growWidth(width);
        });
    }

    void queueMove(QPoint to, bool animated) const
    {
        this->with([&](auto &widget) {
            widget.queueMove(to, animated);
        });
    }

    void commitMove() const
    {
        this->with([](auto &widget) {
            widget.commitMove();
        });
    }

    void moveAnimated(QPoint to, bool animated) const
    {
        this->with([&](auto &widget) {
            widget.moveAnimated(to, animated);
        });
    }

    void commitSize(bool notify) const
    {
        this->with([&](auto &widget) {
            widget.commitSize(notify);
        });
    }

    void setInLastRow(bool value) const
    {
        this->with([&](auto &widget) {
            widget.setInLastRow(value);
        });
    }

    bool isSelected() const
    {
        return this->tab != nullptr && this->tab->isSelected();
    }
};

struct Notebook::LayoutContext {
    int left = 0;
    int right = 0;
    int bottom = 0;
    float scale = 0;
    int tabHeight = 0;
    int minimumTabAreaSpace = 0;
    int addButtonWidth = 0;
    int lineThickness = 0;
    int tabSpacer = 0;

    int buttonWidth = 0;
    int buttonHeight = 0;

    std::span<LayoutItem> items;
};

Notebook::Notebook(QWidget *parent)
    : BaseWidget(parent)
    , addButton_(new DrawnButton(DrawnButton::Symbol::Plus,
                                 {
                                     .padding = 7,
                                     .thickness = 1,
                                 },
                                 this))
{
    this->dragHoldTimer_.setSingleShot(true);
    this->dragHoldTimer_.setInterval(DROP_HOLD_MS);
    QObject::connect(&this->dragHoldTimer_, &QTimer::timeout, this, [this] {
        this->mergeTarget_ = this->holdTarget_;
        if (this->mergeTarget_)
        {
            this->mergeTarget_->setDropTarget(true);
        }
    });

    this->addButton_->setHidden(true);
    this->addButton_->enableDrops({"chatterino/split"});

    QObject::connect(
        this->addButton_, &Button::dropEvent, this, [this](QDropEvent *event) {
            auto *draggedSplit = dynamic_cast<Split *>(event->source());
            if (!draggedSplit)
            {
                qCDebug(chatterinoWidget) << "Dropped something that wasn't a "
                                             "split onto a notebook button";
                return;
            }

            event->acceptProposedAction();

            auto *page = new SplitContainer(this);
            auto *tab = this->addPage(page);
            page->setTab(tab);

            draggedSplit->setParent(page);
            page->insertSplit(draggedSplit);
        });

    this->lockNotebookLayoutAction_ = new QAction("Lock Tab Layout", this);
    this->lockNotebookLayoutAction_->setCheckable(true);
    this->lockNotebookLayoutAction_->setChecked(this->lockNotebookLayout_);

    // Update lockNotebookLayout_ value anytime the user changes the checkbox state
    QObject::connect(this->lockNotebookLayoutAction_, &QAction::triggered,
                     [this](bool value) {
                         this->setLockNotebookLayout(value);
                     });

    this->toggleTopMostAction_ = new QAction("Top most window", this);
    this->toggleTopMostAction_->setCheckable(true);
    auto *window = dynamic_cast<BaseWindow *>(this->window());
    if (window)
    {
        auto updateTopMost = [this, window] {
            this->toggleTopMostAction_->setChecked(window->isTopMost());
        };
        updateTopMost();
        QObject::connect(this->toggleTopMostAction_, &QAction::triggered,
                         window, [window] {
                             window->setTopMost(!window->isTopMost());
                         });
        QObject::connect(window, &BaseWindow::topMostChanged, this,
                         updateTopMost);
    }
    else
    {
        qCWarning(chatterinoApp)
            << "Notebook must be created within a BaseWindow";
    }

    // Manually resize the add button so the initial paint uses the correct
    // width when computing the maximum width occupied per column in vertical
    // tab rendering.
    this->resizeAddButton();
}

NotebookTab *Notebook::addPage(QWidget *page, QString title, bool select)
{
    return this->addPageAt(page, -1, std::move(title), select);
}

NotebookTab *Notebook::addPageAt(QWidget *page, int position, QString title,
                                 bool select)
{
    auto *tab = new NotebookTab(this);
    tab->page = page;

    tab->setCustomTitle(title);
    tab->setTabLocation(this->tabLocation_);

    Item item;
    item.page = page;
    item.tab = tab;

    if (position == -1)
    {
        this->items_.push_back(item);
    }
    else
    {
        this->items_.insert(position, item);
    }

    page->hide();
    page->setParent(this);

    if (select || this->items_.count() == 1)
    {
        this->select(page);
    }

    this->performLayout();
    tab->setVisible(this->shouldShowTab(tab));
    if (this->isVisible() && tab->isVisible())
    {
        transitions::fadeInWidget(tab);
    }
    this->afterPageAdded();
    return tab;
}

void Notebook::removePage(QWidget *page)
{
    int removingIndex = this->indexOf(page);
    assert(removingIndex != -1);

    if (this->selectedPage_ == page)
    {
        // The page that we are removing is currently selected. We need to determine
        // the best tab to select before we remove this one. We follow a strategy used
        // by many web browsers: select the next tab. If there is no next tab, select
        // the previous tab.
        int countVisible = this->getVisibleTabCount();
        int visibleIndex = this->visibleIndexOf(page);
        assert(visibleIndex != -1);  // A selected page should always be visible

        if (this->items_.count() == 1)
        {
            // Deleting only tab, select nothing
            this->select(nullptr, true, false);
        }
        else if (countVisible == 1)
        {
            // Closing the only visible tab, try to select any tab (even if not visible)
            int nextIndex = (removingIndex + 1) % this->items_.count();
            this->select(this->items_[nextIndex].page, true, false);
        }
        else if (visibleIndex == countVisible - 1)
        {
            // Closing last visible tab, select the previous visible tab
            this->selectPreviousTab(true, false);
        }
        else
        {
            // Otherwise, select the next visible tab
            this->selectNextTab(true, false);
        }
    }

    this->tabHistory_.removePage(page);

    // Remove page and delete resources
    this->items_[removingIndex].page->deleteLater();
    this->items_[removingIndex].tab->deleteLater();
    this->items_.removeAt(removingIndex);
    this->pruneFolders();

    this->performLayout(true);
    this->afterPageRemoved();
}

void Notebook::duplicatePage(QWidget *page)
{
    auto item = this->findItem(page);
    assert(item.has_value());
    if (!item.has_value())
    {
        return;
    }

    auto *container = dynamic_cast<SplitContainer *>(item->page);
    if (!container)
    {
        return;
    }

    auto *newContainer = new SplitContainer(this);
    if (!container->getSplits().empty())
    {
        auto descriptor = container->buildDescriptor();
        newContainer->applyFromDescriptor(descriptor);
    }

    const auto tabPosition = this->indexOf(page);
    auto newTabPosition = -1;
    if (tabPosition != -1)
    {
        newTabPosition = tabPosition + 1;
    }

    QString newTabTitle = "";
    if (item->tab->hasCustomTitle())
    {
        newTabTitle = item->tab->getCustomTitle();
    }

    auto *tab =
        this->addPageAt(newContainer, newTabPosition, newTabTitle, false);
    if (item->tab->hasCustomTabColor())
    {
        tab->setCustomTabColor(item->tab->getCustomTabColor());
    }
    tab->copyHighlightStateAndSourcesFrom(item->tab);
    if (item->tab->folder() != nullptr)
    {
        tab->setFolder(item->tab->folder());
        this->refresh();
    }

    newContainer->setTab(tab);
}

void Notebook::removeCurrentPage()
{
    if (this->selectedPage_ != nullptr)
    {
        this->removePage(this->selectedPage_);
    }
}

int Notebook::indexOf(QWidget *page) const
{
    for (int i = 0; i < this->items_.count(); i++)
    {
        if (this->items_[i].page == page)
        {
            return i;
        }
    }

    return -1;
}

int Notebook::visibleIndexOf(QWidget *page) const
{
    if (!this->tabVisibilityFilter_ && this->folders_.empty())
    {
        return this->indexOf(page);
    }

    int i = 0;
    for (const auto &item : this->items_)
    {
        if (item.page == page)
        {
            assert(this->acceptsTab(item.tab));
            return i;
        }
        if (this->acceptsTab(item.tab))
        {
            ++i;
        }
    }

    return -1;
}

int Notebook::getVisibleTabCount() const
{
    if (!this->tabVisibilityFilter_ && this->folders_.empty())
    {
        return this->items_.count();
    }

    int i = 0;
    for (const auto &item : this->items_)
    {
        if (this->acceptsTab(item.tab))
        {
            ++i;
        }
    }
    return i;
}

void Notebook::select(QWidget *page, bool focusPage, bool recordInHistory)
{
    if (page == this->selectedPage_)
    {
        // Nothing has changed
        return;
    }

    if (recordInHistory && this->selectedPage_ != nullptr && page != nullptr)
    {
        this->tabHistory_.recordNavigation(this->selectedPage_, page);
    }

    if (page && this->selectedPage_)
    {
        transitions::slidePages(
            this->selectedPage_, page,
            this->indexOf(page) > this->indexOf(this->selectedPage_)
                ? transitions::PageDirection::Forward
                : transitions::PageDirection::Backward,
            this->tabLocation_ == NotebookTabLocation::Left ||
                this->tabLocation_ == NotebookTabLocation::Right);
    }

    if (page)
    {
        // A new page has been selected, mark it as selected & focus one of its splits
        auto item = this->findItem(page);
        if (!item.has_value())
        {
            return;
        }

        page->show();

        item->tab->setSelected(true);
        item->tab->raise();

        if (focusPage)
        {
            if (item->selectedWidget != nullptr &&
                containsChild(page, item->selectedWidget))
            {
                item->selectedWidget->setFocus(Qt::MouseFocusReason);
            }
            else
            {
                if (item->selectedWidget != nullptr)
                {
                    qCDebug(chatterinoWidget) << "Notebook: selected child of "
                                                 "page doesn't exist anymore";
                }
                page->setFocus();
            }
        }
    }

    if (this->selectedPage_)
    {
        // Hide the previously selected page
        this->selectedPage_->hide();

        auto item =
            std::ranges::find_if(this->items_, [this](const auto &item) {
                return this->selectedPage_ == item.page;
            });
        if (item == this->items_.end())
        {
            return;
        }
        item->tab->setSelected(false);
        item->selectedWidget = this->selectedPage_->focusWidget();
    }

    this->selectedPage_ = page;

    this->performLayout();
    this->updateTabVisibility();
}

void Notebook::selectHistoryBack(bool focusPage)
{
    this->pruneInvalidHistoryEntries();

    for (size_t attempt = 0; attempt < TabHistory::MAX_TAB_HISTORY_SIZE;
         ++attempt)
    {
        auto target = this->tabHistory_.goBack();
        if (!target)
        {
            return;
        }

        if (!this->containsPage(*target))
        {
            continue;
        }

        this->select(*target, focusPage, false);
        return;
    }
}

void Notebook::selectHistoryForward(bool focusPage)
{
    this->pruneInvalidHistoryEntries();

    for (size_t attempt = 0; attempt < TabHistory::MAX_TAB_HISTORY_SIZE;
         ++attempt)
    {
        auto target = this->tabHistory_.goForward();
        if (!target)
        {
            return;
        }

        if (!this->containsPage(*target))
        {
            continue;
        }

        this->select(*target, focusPage, false);
        return;
    }
}

QWidget *Notebook::getPreviousVisitedPage() const
{
    auto previous = this->tabHistory_.peekBack();
    if (!previous || !this->containsPage(*previous))
    {
        return nullptr;
    }

    return *previous;
}

std::vector<QWidget *> Notebook::getVisitHistoryPages() const
{
    return this->tabHistory_.backStackMostRecentFirst();
}

void Notebook::pruneInvalidHistoryEntries()
{
    while (auto peeked = this->tabHistory_.peekBack())
    {
        if (this->containsPage(*peeked))
        {
            break;
        }

        this->tabHistory_.discardBackTop();
    }

    while (auto peeked = this->tabHistory_.peekForward())
    {
        if (this->containsPage(*peeked))
        {
            break;
        }

        this->tabHistory_.discardForwardTop();
    }
}

bool Notebook::containsPage(QWidget *page) const
{
    return std::any_of(this->items_.begin(), this->items_.end(),
                       [page](const auto &item) {
                           return item.page == page;
                       });
}

std::optional<Notebook::Item> Notebook::findItem(QWidget *page)
{
    auto it = std::find_if(this->items_.begin(), this->items_.end(),
                           [page](const auto &item) {
                               return page == item.page;
                           });
    if (it != this->items_.end())
    {
        return *it;
    }
    return std::nullopt;
}

bool Notebook::containsChild(const QObject *obj, const QObject *child)
{
    return std::any_of(obj->children().begin(), obj->children().end(),
                       [child](const QObject *o) {
                           if (o == child)
                           {
                               return true;
                           }

                           return containsChild(o, child);
                       });
}

void Notebook::selectIndex(int index, bool focusPage)
{
    if (index < 0 || this->items_.count() <= index)
    {
        return;
    }

    this->select(this->items_[index].page, focusPage);
}

void Notebook::selectVisibleIndex(int index, bool focusPage)
{
    if (!this->tabVisibilityFilter_ && this->folders_.empty())
    {
        this->selectIndex(index, focusPage);
        return;
    }

    int i = 0;
    for (auto &item : this->items_)
    {
        if (this->acceptsTab(item.tab))
        {
            if (i == index)
            {
                // found the index'th visible page
                this->select(item.page, focusPage);
                return;
            }
            ++i;
        }
    }
}

void Notebook::selectNextTab(bool focusPage, bool recordInHistory)
{
    const int size = this->items_.size();

    if (!this->tabVisibilityFilter_ && this->folders_.empty())
    {
        if (size <= 1)
        {
            return;
        }

        auto index = (this->indexOf(this->selectedPage_) + 1) % size;
        this->select(this->items_[index].page, focusPage, recordInHistory);
        return;
    }

    // find next tab that is permitted by filter
    const int startIndex = this->indexOf(this->selectedPage_);

    auto index = (startIndex + 1) % size;
    while (index != startIndex)
    {
        if (this->acceptsTab(this->items_[index].tab))
        {
            this->select(this->items_[index].page, focusPage, recordInHistory);
            return;
        }
        index = (index + 1) % size;
    }
}

void Notebook::selectPreviousTab(bool focusPage, bool recordInHistory)
{
    const int size = this->items_.size();

    if (!this->tabVisibilityFilter_ && this->folders_.empty())
    {
        if (size <= 1)
        {
            return;
        }

        int index = this->indexOf(this->selectedPage_) - 1;
        if (index < 0)
        {
            index += size;
        }

        this->select(this->items_[index].page, focusPage, recordInHistory);
        return;
    }

    // find next previous tab that is permitted by filter
    const int startIndex = this->indexOf(this->selectedPage_);

    auto index = startIndex == 0 ? size - 1 : startIndex - 1;
    while (index != startIndex)
    {
        if (this->acceptsTab(this->items_[index].tab))
        {
            this->select(this->items_[index].page, focusPage, recordInHistory);
            return;
        }

        index = index == 0 ? size - 1 : index - 1;
    }
}

void Notebook::selectLastTab(bool focusPage)
{
    if (!this->tabVisibilityFilter_ && this->folders_.empty())
    {
        const auto size = this->items_.size();
        if (size <= 1)
        {
            return;
        }

        this->select(this->items_[size - 1].page, focusPage);
        return;
    }

    // find first tab permitted by filter starting from the end
    for (auto it = this->items_.rbegin(); it != this->items_.rend(); ++it)
    {
        if (this->acceptsTab(it->tab))
        {
            this->select(it->page, focusPage);
            return;
        }
    }
}

int Notebook::getPageCount() const
{
    return this->items_.count();
}

QWidget *Notebook::getPageAt(int index) const
{
    return this->items_[index].page;
}

int Notebook::getSelectedIndex() const
{
    return this->indexOf(this->selectedPage_);
}

QWidget *Notebook::getSelectedPage() const
{
    return this->selectedPage_;
}

QWidget *Notebook::tabAt(QPoint point, int &index, int maxWidth)
{
    auto i = 0;

    for (auto &item : this->items_)
    {
        if (!item.tab->isVisible())
        {
            i++;
            continue;
        }

        auto rect = item.tab->getDesiredRect();
        rect.setHeight(int(this->scale() * 24));

        rect.setWidth(std::min(maxWidth, rect.width()));

        if (rect.contains(point))
        {
            index = i;
            return item.page;
        }

        i++;
    }

    index = -1;
    return nullptr;
}

void Notebook::rearrangePage(QWidget *page, int index)
{
    if (this->isNotebookLayoutLocked())
    {
        return;
    }

    const auto from = this->indexOf(page);
    const auto *folder = this->items_[from].tab->folder();
    const auto *target = this->items_[index].tab->folder();
    if (folder != target)
    {
        if (folder != nullptr)
        {
            return;
        }
        const auto [first, last] = this->folderRange(target);
        index = from < index ? last : first;
    }
    this->items_.move(from, index);

    this->performLayout(true);
    this->afterPageMoved();
}

double Notebook::progressIn(const QRect &rect, QPoint point) const
{
    const bool vertical = this->tabLocation_ == NotebookTabLocation::Left ||
                          this->tabLocation_ == NotebookTabLocation::Right;
    return vertical ? static_cast<double>(point.y() - rect.top()) /
                          std::max(1, rect.height())
                    : static_cast<double>(point.x() - rect.left()) /
                          std::max(1, rect.width());
}

void Notebook::placeTab(int from, int to, TabFolder *folder)
{
    auto *tab = this->items_[from].tab;
    this->items_.move(from, to);
    tab->setFolder(folder);
    this->pruneFolders();
    this->performLayout(true);
    this->updateTabVisibility();
    this->afterPageMoved();
}

void Notebook::clearDropTarget()
{
    this->dragHoldTimer_.stop();
    this->holdTarget_ = nullptr;
    if (this->mergeTarget_)
    {
        this->mergeTarget_->setDropTarget(false);
        this->mergeTarget_ = nullptr;
    }
    if (this->dropFolder_)
    {
        this->dropFolder_->setDropTarget(false);
        this->dropFolder_ = nullptr;
    }
}

void Notebook::dragTab(NotebookTab *tab, QPoint point)
{
    const auto own = tab->getDesiredRect();
    if (this->isNotebookLayoutLocked() || own.contains(point))
    {
        this->clearDropTarget();
        this->lastSwapped_ = nullptr;
        return;
    }

    const auto from = this->indexOf(tab->page);
    for (auto *folder : this->folders_)
    {
        const auto rect = folder->getDesiredRect();
        if (folder->isHidden() || !rect.contains(point))
        {
            continue;
        }
        const auto progress = this->progressIn(rect, point);
        const auto [first, last] = this->folderRange(folder);
        if (folder == tab->folder())
        {
            this->clearDropTarget();
            if (progress < DROP_EDGE)
            {
                this->placeTab(from, first, nullptr);
            }
            return;
        }
        const bool forward = from < first;
        if (forward ? folder->collapsed() && progress > 1 - DROP_EDGE
                    : progress < DROP_EDGE)
        {
            this->clearDropTarget();
            this->placeTab(from, forward ? last : first, nullptr);
            return;
        }
        if (this->dropFolder_ != folder)
        {
            this->clearDropTarget();
            this->dropFolder_ = folder;
            folder->setDropTarget(true);
        }
        return;
    }

    int index = -1;
    if (this->tabAt(point, index) == nullptr)
    {
        this->clearDropTarget();
        this->lastSwapped_ = nullptr;
        const bool vertical = this->tabLocation_ == NotebookTabLocation::Left ||
                              this->tabLocation_ == NotebookTabLocation::Right;
        const bool pastEnd =
            vertical ? point.y() > own.bottom() && point.x() >= own.left() &&
                           point.x() <= own.right()
                     : point.x() > own.right() && point.y() >= own.top() &&
                           point.y() <= own.bottom();
        if (tab->folder() != nullptr && pastEnd &&
            from == this->items_.count() - 1)
        {
            this->placeTab(from, from, nullptr);
        }
        return;
    }

    auto *target = this->items_[index].tab;
    if (target == tab)
    {
        this->clearDropTarget();
        return;
    }
    if (this->lastSwapped_ != target)
    {
        this->lastSwapped_ = nullptr;
    }
    if (target->folder() != tab->folder())
    {
        this->clearDropTarget();
        this->placeTab(from, index, target->folder());
        this->lastSwapped_ = target;
        return;
    }
    if (this->mergeTarget_ == target)
    {
        return;
    }
    const auto progress = this->progressIn(target->getDesiredRect(), point);
    if (from < index ? progress > 0.5 : progress < 0.5)
    {
        this->clearDropTarget();
        this->rearrangePage(tab->page, index);
        this->lastSwapped_ = target;
        return;
    }
    if (target->folder() != nullptr || this->lastSwapped_ == target)
    {
        this->clearDropTarget();
    }
    else if (this->holdTarget_ != target)
    {
        this->clearDropTarget();
        this->holdTarget_ = target;
        this->dragHoldTimer_.start();
    }
}

void Notebook::finishTabDrag(NotebookTab *tab)
{
    const auto folder = this->dropFolder_;
    const auto target = this->mergeTarget_;
    this->clearDropTarget();
    this->lastSwapped_ = nullptr;
    if (folder)
    {
        this->moveToFolder(tab, folder);
    }
    else if (target)
    {
        QTimer::singleShot(
            0, this, [this, target, dragged = QPointer<NotebookTab>(tab)] {
                if (target && dragged)
                {
                    this->askForNewFolder(target, dragged);
                }
            });
    }
}

void Notebook::dragFolder(TabFolder *folder, QPoint point)
{
    if (this->isNotebookLayoutLocked() ||
        folder->getDesiredRect().contains(point))
    {
        return;
    }
    const auto [first, last] = this->folderRange(folder);
    std::pair<int, int> target{-1, -1};
    for (const auto *other : this->folders_)
    {
        const auto rect = other->getDesiredRect();
        if (other == folder || other->isHidden() || !rect.contains(point))
        {
            continue;
        }
        const auto range = this->folderRange(other);
        const auto progress = this->progressIn(rect, point);
        if (first < range.first ? other->collapsed() && progress > 0.5
                                : progress < 0.5)
        {
            target = range;
        }
        break;
    }
    int index = -1;
    if (target.first == -1 && this->tabAt(point, index) != nullptr)
    {
        const auto *tab = this->items_[index].tab;
        const auto *other = tab->folder();
        const auto progress = this->progressIn(tab->getDesiredRect(), point);
        const bool forward = first < index;
        if (other == folder || (forward ? progress <= 0.5 : progress >= 0.5))
        {
            return;
        }
        if (other == nullptr)
        {
            target = {index, index};
        }
        else if (forward && !other->tabs().empty() &&
                 other->tabs().back() == tab)
        {
            target = this->folderRange(other);
        }
    }
    if (target.first == -1)
    {
        return;
    }

    const auto count = last - first + 1;
    const auto members = this->items_.mid(first, count);
    this->items_.remove(first, count);
    auto position =
        first < target.first ? target.second - count + 1 : target.first;
    for (const auto &member : members)
    {
        this->items_.insert(position, member);
        ++position;
    }
    this->performLayout(true);
    this->afterPageMoved();
}

const std::vector<TabFolder *> &Notebook::folders() const
{
    return this->folders_;
}

TabFolder *Notebook::addFolder(const QString &name, const QColor &color,
                               bool collapsed)
{
    auto *folder =
        new TabFolder(this, {.name = name, .color = color}, collapsed);
    this->folders_.push_back(folder);
    return folder;
}

QColor Notebook::nextFolderColor() const
{
    const auto &presets = tabColorPresets();
    for (const auto &[name, color] : presets)
    {
        if (std::ranges::none_of(this->folders_, [&](const auto *folder) {
                return folder->color().rgb() == color.rgb();
            }))
        {
            return color;
        }
    }
    return presets[this->folders_.size() % presets.size()].second;
}

void Notebook::askForNewFolder(NotebookTab *tab, NotebookTab *other)
{
    const QPointer<NotebookTab> guard(tab);
    const QPointer<NotebookTab> otherGuard(other);
    const auto look =
        TabFolder::askForLook(this, QStringLiteral("New Folder"),
                              {.name = {}, .color = this->nextFolderColor()});
    if (!look || !guard)
    {
        return;
    }
    auto *folder = this->addFolder(look->name, look->color);
    this->moveToFolder(tab, folder);
    if (otherGuard)
    {
        this->moveToFolder(otherGuard, folder);
    }
}

void Notebook::moveToFolder(NotebookTab *tab, TabFolder *folder)
{
    if (tab->folder() == folder)
    {
        return;
    }
    if (folder != nullptr)
    {
        const auto from = this->indexOf(tab->page);
        const auto last = this->folderRange(folder).second;
        if (last != -1)
        {
            this->items_.move(from, from < last ? last : last + 1);
        }
    }
    tab->setFolder(folder);
    this->pruneFolders();
    this->performLayout(true);
    this->updateTabVisibility();
    this->afterPageMoved();
}

void Notebook::toggleFolder(TabFolder *folder)
{
    folder->setCollapsed(!folder->collapsed());
    if (!folder->collapsed())
    {
        for (auto *tab : folder->tabs())
        {
            if (tab->isHidden())
            {
                tab->move(folder->pos());
            }
        }
    }
    this->performLayout(true);
    this->updateTabVisibility();
    this->afterPageMoved();
}

void Notebook::dissolveFolder(TabFolder *folder)
{
    for (const auto &item : this->items_)
    {
        if (item.tab->folder() == folder)
        {
            item.tab->setFolder(nullptr);
        }
    }
    this->pruneFolders();
    this->performLayout(true);
    this->updateTabVisibility();
    this->afterPageMoved();
}

void Notebook::closeFolder(TabFolder *folder)
{
    const QPointer<TabFolder> guard(folder);
    const auto [first, last] = this->folderRange(folder);
    const auto reply = QMessageBox::question(
        this, QStringLiteral("Close All Tabs in Folder"),
        QStringLiteral("Are you sure you want to close all %1 tabs in \"%2\"?")
            .arg(last - first + 1)
            .arg(folder->name()),
        QMessageBox::Yes | QMessageBox::Cancel);
    if (reply != QMessageBox::Yes || !guard)
    {
        return;
    }
    std::vector<QWidget *> pages;
    for (const auto &item : this->items_)
    {
        if (item.tab->folder() == folder)
        {
            pages.push_back(item.page);
        }
    }
    for (auto *page : pages)
    {
        this->removePage(page);
    }
    this->refresh();
}

void Notebook::folderChanged()
{
    this->refresh();
    this->afterPageMoved();
}

std::pair<int, int> Notebook::folderRange(const TabFolder *folder) const
{
    int first = -1;
    int last = -1;
    for (int i = 0; i < this->items_.count(); ++i)
    {
        if (this->items_[i].tab->folder() == folder)
        {
            first = first == -1 ? i : first;
            last = i;
        }
    }
    return {first, last};
}

void Notebook::groupFolderItems()
{
    if (this->folders_.empty())
    {
        return;
    }
    QList<Item> grouped;
    grouped.reserve(this->items_.size());
    std::vector<const TabFolder *> seen;
    for (const auto &item : this->items_)
    {
        const auto *folder = item.tab->folder();
        if (folder == nullptr)
        {
            grouped.push_back(item);
            continue;
        }
        if (std::ranges::find(seen, folder) != seen.end())
        {
            continue;
        }
        seen.push_back(folder);
        for (const bool pinned : {true, false})
        {
            for (const auto &member : this->items_)
            {
                if (member.tab->folder() == folder &&
                    member.tab->isPinned() == pinned)
                {
                    grouped.push_back(member);
                }
            }
        }
    }
    this->items_ = std::move(grouped);
}

void Notebook::pruneFolders()
{
    std::erase_if(this->folders_, [this](TabFolder *folder) {
        if (this->folderRange(folder).first != -1)
        {
            return false;
        }
        folder->setTabs({});
        folder->hide();
        folder->deleteLater();
        return true;
    });
}

bool Notebook::passesFilter(const NotebookTab *tab) const
{
    return !this->tabVisibilityFilter_ || this->tabVisibilityFilter_(tab);
}

bool Notebook::showsFolders() const
{
    return this->showTabs_ && this->tabView_ != TabView::CurrentOnly;
}

bool Notebook::isTuckedAway(const NotebookTab *tab) const
{
    return this->showsFolders() && tab->folder() != nullptr &&
           tab->folder()->collapsed() && !tab->isSelected();
}

bool Notebook::acceptsTab(const NotebookTab *tab) const
{
    return !this->isTuckedAway(tab) && this->passesFilter(tab);
}

bool Notebook::getAllowUserTabManagement() const
{
    return this->allowUserTabManagement_;
}

void Notebook::setAllowUserTabManagement(bool value)
{
    this->allowUserTabManagement_ = value;
}

bool Notebook::getShowTabs() const
{
    return this->showTabs_;
}

void Notebook::setShowTabs(bool value)
{
    this->showTabs_ = value;

    this->setShowAddButton(value);
    this->performLayout();

    this->updateTabVisibility();
}

bool Notebook::getShowLine() const
{
    return this->showLine_;
}

void Notebook::setShowLine(bool value)
{
    this->showLine_ = value;
    this->update();
}

void Notebook::setGrowWrappedNotebookLines(bool value)
{
    if (this->growWrappedNotebookLines != value)
    {
        this->growWrappedNotebookLines = value;
        this->performLayout();
    }
}

void Notebook::refresh()
{
    if (this->refreshPaused_)
    {
        this->refreshRequested_ = true;
        return;
    }

    this->performLayout();
    this->updateTabVisibility();
}

void Notebook::updateTabVisibility()
{
    for (auto &item : this->items_)
    {
        item.tab->setVisible(this->shouldShowTab(item.tab) &&
                             !this->usesSidebar() &&
                             std::ranges::find(this->overflowTabs_, item.tab) ==
                                 this->overflowTabs_.end());
    }
}

bool Notebook::getShowAddButton() const
{
    return this->showAddButton_;
}

void Notebook::setShowAddButton(bool value)
{
    this->showAddButton_ = value;

    this->addButton_->setHidden(!value || this->usesSidebar());

    this->refresh();
}

void Notebook::resizeAddButton()
{
    int h = static_cast<int>((notebookTabHeight() - 1) * this->scale());
    this->addButton_->setFixedSize(h, h);
}

void Notebook::scaleChangedEvent(float /*scale*/)
{
    this->resizeAddButton();
    this->refreshPaused_ = true;
    this->refreshRequested_ = false;
    for (auto &i : this->items_)
    {
        i.tab->refreshAndCommitSize(true);
    }
    this->refreshPaused_ = false;
    if (this->refreshRequested_)
    {
        this->refresh();
    }
}

void Notebook::resizeEvent(QResizeEvent *)
{
    this->performLayout();
}

void Notebook::performLayout(bool animated)
{
    this->groupFolderItems();

    std::vector<Item> filteredItems;
    filteredItems.reserve(this->items_.size());
    std::ranges::copy_if(this->items_, std::back_inserter(filteredItems),
                         [this](const auto &item) {
                             return this->passesFilter(item.tab);
                         });
    for (auto *folder : this->folders_)
    {
        std::vector<NotebookTab *> members;
        for (const auto &item : filteredItems)
        {
            if (item.tab->folder() == folder)
            {
                members.push_back(item.tab);
            }
        }
        folder->setTabs(std::move(members));
    }

    this->updateViewWidgets();
    if (this->usesSidebar())
    {
        for (auto *folder : this->folders_)
        {
            folder->hide();
        }
        this->performSidebarLayout(filteredItems);
        return;
    }
    std::vector<LayoutItem> layoutItems;
    if (this->showTabs_ && (this->tabView_ == TabView::SingleRow ||
                            this->tabView_ == TabView::CurrentOnly))
    {
        layoutItems = this->visibleInRow(filteredItems);
    }
    else
    {
        const TabFolder *previous = nullptr;
        for (const auto &item : filteredItems)
        {
            auto *folder = item.tab->folder();
            if (folder != nullptr && folder != previous)
            {
                layoutItems.push_back({.folder = folder});
            }
            previous = folder;
            if (!this->isTuckedAway(item.tab))
            {
                layoutItems.push_back({.tab = item.tab});
            }
        }
    }

    for (std::size_t i = 0; i < layoutItems.size(); ++i)
    {
        layoutItems[i].with([&](auto &widget) {
            widget.setVisibleEdgeFlags(i == 0, i + 1 == layoutItems.size());
        });
    }
    for (auto *folder : this->folders_)
    {
        folder->setVisible(
            this->showTabs_ &&
            std::ranges::any_of(layoutItems, [folder](const auto &item) {
                return item.folder == folder;
            }));
    }

    const auto scale = this->scale();
    const auto tabHeight = int(notebookTabHeight() * scale);
    const auto spacing = static_cast<int>(2 * this->scale());
    auto minimumTabAreaSpace = static_cast<int>(tabHeight * 0.5);
    auto lineThickness = spacing;
    if (!this->showLine_)
    {
        minimumTabAreaSpace = 0;
        lineThickness = 0;
    }
    const LayoutContext ctx{
        .left = spacing,
        .right = this->width() - spacing,
        .bottom = this->height(),
        .scale = scale,
        .tabHeight = tabHeight,
        .minimumTabAreaSpace = minimumTabAreaSpace,
        .addButtonWidth = this->showAddButton_ ? tabHeight : 0,
        .lineThickness = lineThickness,
        .tabSpacer =
            modernstyle::enabled() ? 0 : std::max(1, static_cast<int>(scale)),
        .buttonWidth = tabHeight,
        .buttonHeight = tabHeight - 1,
        .items = layoutItems,
    };

    if (this->tabLocation_ == NotebookTabLocation::Top ||
        this->tabLocation_ == NotebookTabLocation::Bottom)
    {
        this->performHorizontalLayout(ctx, animated);
    }
    else
    {
        this->performVerticalLayout(ctx, animated);
    }

    if (this->showTabs_)
    {
        // raise elements
        for (auto &i : this->items_)
        {
            i.tab->raise();
        }
        for (auto *folder : this->folders_)
        {
            folder->raise();
        }

        if (this->showAddButton_)
        {
            this->addButton_->raise();
        }
        if (this->overflowButton_ != nullptr &&
            !this->overflowButton_->isHidden())
        {
            this->overflowButton_->move(this->addButton_->pos());
            this->addButton_->move(this->addButton_->x() +
                                       this->overflowButton_->width() +
                                       ctx.tabSpacer,
                                   this->addButton_->y());
            this->overflowButton_->raise();
        }
    }
}

void Notebook::performHorizontalLayout(const LayoutContext &ctx, bool animated)
{
    const auto isBottom = this->tabLocation_ == NotebookTabLocation::Bottom;
    const auto reverse = isBottom ? -1 : 1;

    auto x = ctx.left;
    auto y = isBottom ? ctx.bottom - ctx.tabHeight - ctx.tabSpacer : 0;
    auto consumedButtonHeights = 0;

    // set size of custom buttons (settings, user, ...)
    for (auto *btn : this->customButtons_)
    {
        // We use isHidden here since the layout can happen when the button has
        // been added but before it's shown
        if (btn->isHidden())
        {
            continue;
        }

        btn->setFixedSize(ctx.buttonWidth, ctx.buttonHeight);
        btn->move(x, y);
        x += ctx.buttonWidth;

        consumedButtonHeights = ctx.tabHeight;
    }

    if (this->showTabs_)
    {
        auto layoutWrappedLine = [&](std::span<LayoutItem> line, int x,
                                     const int y, int accumulatedWidth) {
            if (line.empty() || !this->growWrappedNotebookLines ||
                this->tabView_ != TabView::AllTabs)
            {
                return;
            }
            int widthPerItem = (ctx.right - x - accumulatedWidth) /
                               static_cast<int>(line.size());

            for (LayoutItem &item : line.subspan(0, line.size() - 1))
            {
                int itemWidth = item.minimumTabWidth() + widthPerItem;
                item.growWidth(itemWidth);
                item.queueMove(QPoint(x, y), animated);
                x += itemWidth + ctx.tabSpacer;
            }

            LayoutItem &lastItem = line.back();
            // The last item gets all the breadcrumbs from rounding down.
            int lastItemWidth = ctx.right - x;
            lastItem.growWidth(lastItemWidth);
            lastItem.queueMove(QPoint(x, y), animated);
        };

        LayoutItem *rowStart = ctx.items.empty() ? nullptr : &ctx.items.front();
        int rowXStart = x;
        for (auto &item : ctx.items)
        {
            /// Break line if element doesn't fit.
            auto isFirst = &item == &ctx.items.front();
            auto isLast = &item == &ctx.items.back();

            auto fitsInLine = ((isLast ? ctx.addButtonWidth : 0) + x +
                               item.minimumTabWidth()) <= ctx.right;

            if (!isFirst && !fitsInLine)
            {
                int accumulatedWidth = x - rowXStart;
                layoutWrappedLine({rowStart, &item}, rowXStart, y,
                                  accumulatedWidth);
                y += ctx.tabHeight * reverse;
                x = ctx.left;
                rowXStart = x;
                rowStart = &item;
            }

            /// Layout tab
            item.growWidth(0);
            item.queueMove(QPoint(x, y), animated);
            x += item.minimumTabWidth() + ctx.tabSpacer;
        }

        /// Update which tabs are in the last row
        auto inLastRow = false;
        for (const auto &item : ctx.items)
        {
            if (&item == rowStart)
            {
                inLastRow = true;
            }
            item.setInLastRow(inLastRow);
            item.commitSize(false);
            item.commitMove();
        }

        // move misc buttons
        if (this->showAddButton_)
        {
            this->addButton_->move(x, y);
        }

        if (!isBottom)
        {
            y += ctx.tabHeight;
        }
    }

    if (isBottom)
    {
        int consumedBottomSpace = std::max(
            {ctx.bottom - y, consumedButtonHeights, ctx.minimumTabAreaSpace});
        int tabsStart = ctx.bottom - consumedBottomSpace - ctx.lineThickness;

        if (this->lineOffset_ != tabsStart)
        {
            this->lineOffset_ = tabsStart;
            this->update();
        }

        if (this->showLine_)
        {
            /// Increment for the line at the bottom
            y += static_cast<int>(2 * ctx.scale);
        }

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(0, 0);
            this->selectedPage_->resize(this->width(), tabsStart);
            this->selectedPage_->raise();
        }
    }
    else
    {
        y = std::max({y, consumedButtonHeights, ctx.minimumTabAreaSpace});

        if (this->lineOffset_ != y)
        {
            this->lineOffset_ = y;
            this->update();
        }

        /// Increment for the line at the bottom
        y += int(2 * ctx.scale);

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(0, y);
            this->selectedPage_->resize(this->width(), this->height() - y);
            this->selectedPage_->raise();
        }
    }
}

void Notebook::performVerticalLayout(const LayoutContext &ctx, bool animated)
{
    int x = 0;
    int y = 0;
    int consumedButtonWidths = 0;

    const bool isRight = this->tabLocation_ == NotebookTabLocation::Right;

    if (isRight)
    {
        x = ctx.right;

        // set size of custom buttons (settings, user, ...)
        for (auto btnIt = this->customButtons_.rbegin();
             btnIt != this->customButtons_.rend(); ++btnIt)
        {
            auto *btn = *btnIt;
            if (btn->isHidden())
            {
                continue;
            }

            x -= ctx.buttonWidth;
            btn->setFixedSize(ctx.buttonWidth, ctx.buttonHeight);
            btn->move(x, y);
        }

        consumedButtonWidths = ctx.right - x;
        x = ctx.right;
    }
    else
    {
        x = ctx.left;

        // set size of custom buttons (settings, user, ...)
        for (auto *btn : this->customButtons_)
        {
            if (btn->isHidden())
            {
                continue;
            }

            btn->setFixedSize(ctx.buttonWidth, ctx.buttonHeight);
            btn->move(x, y);
            x += ctx.buttonWidth;
        }

        consumedButtonWidths = x;
        x = ctx.left;
    }

    if (this->visibleButtonCount() > 0)
    {
        y = ctx.tabHeight + ctx.lineThickness;  // account for divider line
    }

    const int top = y + ctx.tabSpacer;  // add margin

    y = top;

    // zneix: if we were to remove buttons when tabs are hidden
    // stuff below to "set page bounds" part should be in conditional statement
    int tabsPerColumn =
        (this->height() - top) / (ctx.tabHeight + ctx.tabSpacer);
    if (tabsPerColumn == 0)  // window hasn't properly rendered yet
    {
        return;
    }
    int count = ctx.items.size() + (this->showAddButton_ ? 1 : 0);
    int columnCount = ceil((float)count / tabsPerColumn);

    // only add width of all the tabs if they are not hidden
    if (this->showTabs_)
    {
        for (int col = 0; col < columnCount; col++)
        {
            bool isLastColumn = col == columnCount - 1;
            auto largestWidth = 0;
            int tabStart = col * tabsPerColumn;
            int tabEnd =
                std::min(static_cast<size_t>((col + 1) * tabsPerColumn),
                         ctx.items.size());

            for (int i = tabStart; i < tabEnd; i++)
            {
                largestWidth =
                    std::max(ctx.items[i].minimumTabWidth(), largestWidth);
            }

            if (isLastColumn && this->showAddButton_)
            {
                largestWidth =
                    std::max(largestWidth, this->addButton_->width());
            }

            if (isLastColumn)
            {
                if (isRight)
                {
                    int distanceFromRight = ctx.right - x;
                    largestWidth = std::max(
                        largestWidth, consumedButtonWidths - distanceFromRight);
                }
                else
                {
                    largestWidth =
                        std::max(largestWidth, consumedButtonWidths - x);
                }
            }

            if (isRight)
            {
                x -= largestWidth;
                if (col != 0)
                {
                    x -= ctx.lineThickness;
                }
            }

            for (int i = tabStart; i < tabEnd; i++)
            {
                auto item = ctx.items[i];

                /// Layout tab
                item.growWidth(largestWidth);
                item.commitSize(false);
                item.moveAnimated(QPoint(x, y), animated);
                item.setInLastRow(isLastColumn);
                y += ctx.tabHeight + ctx.tabSpacer;
            }

            if (isLastColumn && this->showAddButton_)
            {
                this->addButton_->move(x, y);
            }

            if (!isRight)
            {
                x += largestWidth + ctx.lineThickness;
            }

            y = top;
        }
    }

    if (isRight)
    {
        // subtract another lineThickness to account for vertical divider
        x -= ctx.lineThickness;
        int consumedRightSpace = std::max(
            {ctx.right - x, consumedButtonWidths, ctx.minimumTabAreaSpace});
        int tabsStart = ctx.right - consumedRightSpace;

        if (this->lineOffset_ != tabsStart)
        {
            this->lineOffset_ = tabsStart;
            this->update();
        }

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(0, 0);
            this->selectedPage_->resize(tabsStart, this->height());
            this->selectedPage_->raise();
        }
    }
    else
    {
        x = std::max({x, consumedButtonWidths, ctx.minimumTabAreaSpace});

        if (this->lineOffset_ != x - ctx.lineThickness)
        {
            this->lineOffset_ = x - ctx.lineThickness;
            this->update();
        }

        // set page bounds
        if (this->selectedPage_ != nullptr)
        {
            this->selectedPage_->move(x, 0);
            this->selectedPage_->resize(this->width() - x, this->height());
            this->selectedPage_->raise();
        }
    }
}

void Notebook::mousePressEvent(QMouseEvent *event)
{
    this->update();

    switch (event->button())
    {
        case Qt::RightButton: {
            event->accept();

            if (!this->menu_)
            {
                this->menu_ = new QMenu(this);
                this->addNotebookActionsToMenu(this->menu_);
            }
            this->menu_->popup(event->globalPosition().toPoint() +
                               QPoint(0, 8));
        }
        break;
        default:;
    }
}

void Notebook::wheelEvent(QWheelEvent *event)
{
    if (this->selectedPage_ != nullptr &&
        this->selectedPage_->geometry().contains(event->position().toPoint()))
    {
        event->ignore();
        return;
    }

    this->scrollTabs(event);
}

void Notebook::scrollTabs(QWheelEvent *event)
{
    const auto defaultMouseDelta = 120;
    const auto verticalDelta = event->angleDelta().y();
    const auto selectTab = [this](int delta) {
        delta > 0 ? this->selectPreviousTab() : this->selectNextTab();
    };
    // If it's true
    // Then the user uses the trackpad or perhaps the most accurate mouse
    // Which has small delta.
    if (std::abs(verticalDelta) < defaultMouseDelta)
    {
        this->mouseWheelDelta_ += verticalDelta;
        if (std::abs(this->mouseWheelDelta_) >= defaultMouseDelta)
        {
            selectTab(this->mouseWheelDelta_);
            this->mouseWheelDelta_ = 0;
        }
    }
    else
    {
        selectTab(verticalDelta);
    }
}

void Notebook::setTabLocation(NotebookTabLocation location)
{
    this->requestedTabLocation_ = location;
    this->applyTabLocation();
}

NotebookTabLocation Notebook::tabLocation() const
{
    return this->tabLocation_;
}

NotebookTabLocation Notebook::effectiveTabLocation() const
{
    switch (this->tabView_)
    {
        case TabView::Sidebar:
        case TabView::SidebarPictures:
            return this->requestedTabLocation_ == NotebookTabLocation::Right
                       ? NotebookTabLocation::Right
                       : NotebookTabLocation::Left;
        case TabView::SingleRow:
        case TabView::CurrentOnly:
            return this->requestedTabLocation_ == NotebookTabLocation::Bottom
                       ? NotebookTabLocation::Bottom
                       : NotebookTabLocation::Top;
        case TabView::AllTabs:
        default:
            return this->requestedTabLocation_;
    }
}

void Notebook::applyTabLocation()
{
    const auto location = this->effectiveTabLocation();
    if (location != this->tabLocation_)
    {
        this->tabLocation_ = location;

        // Update all tabs
        for (const auto &item : this->items_)
        {
            item.tab->setTabLocation(location);
        }

        this->performLayout();
    }
}

void Notebook::setTabView(TabView view)
{
    if (this->tabView_ == view)
    {
        return;
    }
    this->tabView_ = view;
    this->applyTabLocation();
    this->refresh();
    this->update();
}

bool Notebook::usesSidebar() const
{
    return this->showTabs_ && (this->tabView_ == TabView::Sidebar ||
                               this->tabView_ == TabView::SidebarPictures);
}

void Notebook::updateViewWidgets()
{
    this->overflowTabs_.clear();
    const bool sidebar = this->usesSidebar();
    if (sidebar && this->sidebar_ == nullptr)
    {
        this->sidebar_ = new ChannelSidebar(this);
        this->sidebar_->onSelected = [this](NotebookTab *tab) {
            this->select(tab->page);
        };
        this->sidebar_->onFolderToggled = [this](TabFolder *folder) {
            this->toggleFolder(folder);
        };
        this->sidebar_->onAdd = [this] {
            this->addButton_->leftClicked();
        };
        this->sidebar_->onSearch = [this] {
            this->openTabSearch();
        };
    }
    if (this->sidebar_ != nullptr)
    {
        this->sidebar_->setVisible(sidebar);
        if (!sidebar)
        {
            this->sidebar_->setTabs({}, false);
        }
    }
    if (this->overflowButton_ != nullptr)
    {
        this->overflowButton_->hide();
    }
    this->addButton_->setHidden(!this->showAddButton_ || sidebar);
}

void Notebook::performSidebarLayout(const std::vector<Item> &items)
{
    const auto buttonSize = static_cast<int>(
        static_cast<float>(notebookTabHeight()) * this->scale());
    const auto buttons = static_cast<int>(this->visibleButtonCount());
    const bool onlyPictures = this->tabView_ == TabView::SidebarPictures;
    const auto width = std::max(this->sidebar_->preferredWidth(onlyPictures),
                                buttons * buttonSize);
    const bool isRight = this->tabLocation_ == NotebookTabLocation::Right;
    const auto left = isRight ? this->width() - width : 0;
    const auto top = buttons > 0 ? buttonSize : 0;

    auto x = left;
    for (auto *button : this->customButtons_)
    {
        if (button->isHidden())
        {
            continue;
        }
        button->setFixedSize(buttonSize, buttonSize - 1);
        button->move(x, 0);
        x += buttonSize;
    }

    this->sidebar_->setGeometry(left, top, width, this->height() - top);
    std::vector<NotebookTab *> tabs;
    tabs.reserve(items.size());
    for (const auto &item : items)
    {
        tabs.push_back(item.tab);
    }
    this->sidebar_->setTabs(std::move(tabs), onlyPictures);
    this->sidebar_->raise();

    if (this->selectedPage_ != nullptr)
    {
        this->selectedPage_->setGeometry(isRight ? 0 : width, 0,
                                         this->width() - width, this->height());
        this->selectedPage_->raise();
    }
}

std::vector<Notebook::LayoutItem> Notebook::visibleInRow(
    const std::vector<Item> &items)
{
    if (this->overflowButton_ == nullptr)
    {
        this->overflowButton_ = new LabelButton({}, this);
        QObject::connect(this->overflowButton_, &Button::leftClicked, this,
                         [this] {
                             this->openTabSearch();
                         });
    }

    std::vector<LayoutItem> sorted;
    const auto collect = [&](auto &&matches) {
        for (const auto &item : items)
        {
            if (matches(item.tab))
            {
                sorted.push_back({.tab = item.tab});
            }
        }
    };
    if (this->tabView_ == TabView::SingleRow)
    {
        collect([](const NotebookTab *tab) {
            return tab->folder() == nullptr && tab->isPinned();
        });
        const TabFolder *previous = nullptr;
        for (const auto &item : items)
        {
            auto *folder = item.tab->folder();
            if (folder != nullptr && folder != previous)
            {
                sorted.push_back({.folder = folder});
            }
            previous = folder;
            if (folder != nullptr && !this->isTuckedAway(item.tab))
            {
                sorted.push_back({.tab = item.tab});
            }
        }
        collect([](const NotebookTab *tab) {
            return tab->folder() == nullptr && !tab->isPinned() &&
                   tab->isLive();
        });
        collect([](const NotebookTab *tab) {
            return tab->folder() == nullptr && !tab->isPinned() &&
                   !tab->isLive() && tab->isSelected();
        });
    }
    else
    {
        collect([](const NotebookTab *tab) {
            return tab->isSelected();
        });
    }

    const auto scale = this->scale();
    const auto height =
        static_cast<int>(static_cast<float>(notebookTabHeight()) * scale);
    const auto overflowWidth = static_cast<int>(52 * scale);
    const auto spacer = std::max(1, static_cast<int>(scale));
    auto available = this->width() - static_cast<int>(8 * scale) -
                     (static_cast<int>(this->visibleButtonCount()) * height) -
                     (this->showAddButton_ ? height : 0) - overflowWidth;
    for (const auto &item : sorted)
    {
        if (item.folder != nullptr || item.isSelected())
        {
            available -= item.minimumTabWidth() + spacer;
        }
    }

    std::vector<LayoutItem> visible;
    for (const auto &item : sorted)
    {
        const auto width = item.minimumTabWidth() + spacer;
        if (item.folder != nullptr || item.isSelected())
        {
            visible.push_back(item);
        }
        else if (width <= available)
        {
            available -= width;
            visible.push_back(item);
        }
    }

    for (const auto &item : this->items_)
    {
        const bool shown =
            std::ranges::any_of(visible, [&item](const auto &other) {
                return other.tab == item.tab;
            });
        if (!shown && !this->isTuckedAway(item.tab))
        {
            this->overflowTabs_.push_back(item.tab);
        }
        item.tab->setVisible(shown);
    }

    this->overflowButton_->setText(
        QStringLiteral("+%1").arg(this->overflowTabs_.size()));
    this->overflowButton_->setToolTip(QStringLiteral("Search all tabs"));
    this->overflowButton_->setFixedSize(overflowWidth, height - 1);
    this->overflowButton_->setHidden(this->overflowTabs_.empty());
    return visible;
}

void Notebook::tabUpdated()
{
    if (this->tabUpdateQueued_ || !this->usesSidebar() ||
        this->sidebar_ == nullptr)
    {
        return;
    }
    this->tabUpdateQueued_ = true;
    QTimer::singleShot(50, this, [this] {
        this->tabUpdateQueued_ = false;
        if (this->usesSidebar())
        {
            this->performLayout();
        }
    });
}

void Notebook::paintEvent(QPaintEvent *event)
{
    if (modernstyle::enabled() && this->showTabs_ && this->showLine_ &&
        !this->usesSidebar())
    {
        const auto strip = [this]() -> QRect {
            switch (this->tabLocation_)
            {
                case NotebookTabLocation::Bottom:
                    return {0, this->lineOffset_, this->width(),
                            this->height() - this->lineOffset_};
                case NotebookTabLocation::Left:
                    return {0, 0, this->lineOffset_, this->height()};
                case NotebookTabLocation::Right:
                    return {this->lineOffset_, 0,
                            this->width() - this->lineOffset_, this->height()};
                case NotebookTabLocation::Top:
                default:
                    return {0, 0, this->width(), this->lineOffset_};
            }
        }();
        QPainter background(this);
        background.fillRect(strip, modernstyle::colors(*this->theme).surface);
    }
    if (!this->showLine_ || this->usesSidebar())
    {
        return;
    }

    auto scale = this->scale();

    QPainter painter(this);
    if (this->tabLocation_ == NotebookTabLocation::Top ||
        this->tabLocation_ == NotebookTabLocation::Bottom)
    {
        /// horizontal line
        painter.fillRect(0, this->lineOffset_, this->width(), int(2 * scale),
                         this->theme->tabs.dividerLine);
    }
    else if (this->tabLocation_ == NotebookTabLocation::Left ||
             this->tabLocation_ == NotebookTabLocation::Right)
    {
        if (this->visibleButtonCount() > 0)
        {
            if (this->tabLocation_ == NotebookTabLocation::Left)
            {
                painter.fillRect(0, int(notebookTabHeight() * scale),
                                 this->lineOffset_, int(2 * scale),
                                 this->theme->tabs.dividerLine);
            }
            else
            {
                painter.fillRect(this->lineOffset_,
                                 int(notebookTabHeight() * scale),
                                 this->width() - this->lineOffset_,
                                 int(2 * scale), this->theme->tabs.dividerLine);
            }
        }

        /// vertical line
        painter.fillRect(this->lineOffset_, 0, int(2 * scale), this->height(),
                         this->theme->tabs.dividerLine);
    }
}

bool Notebook::isNotebookLayoutLocked() const
{
    return this->lockNotebookLayout_;
}

void Notebook::setLockNotebookLayout(bool value)
{
    this->lockNotebookLayout_ = value;
    this->lockNotebookLayoutAction_->setChecked(value);
}

void Notebook::addNotebookActionsToMenu(QMenu *menu)
{
    menu->addAction(this->lockNotebookLayoutAction_);

    menu->addAction(this->toggleTopMostAction_);
}

NotebookTab *Notebook::getTabFromPage(QWidget *page)
{
    for (auto &it : this->items_)
    {
        if (it.page == page)
        {
            return it.tab;
        }
    }

    return nullptr;
}

size_t Notebook::visibleButtonCount() const
{
    size_t i = 0;
    for (auto *btn : this->customButtons_)
    {
        if (!btn->isHidden())
        {
            ++i;
        }
    }
    return i;
}

void Notebook::setTabVisibilityFilter(TabVisibilityFilter filter)
{
    if (filter)
    {
        // Wrap tab filter to always accept selected tabs. This prevents confusion
        // when jumping to hidden tabs with the quick switcher, for example.
        filter = [originalFilter = std::move(filter)](const NotebookTab *tab) {
            return tab->isSelected() || originalFilter(tab);
        };
    }

    this->tabVisibilityFilter_ = std::move(filter);
    this->performLayout();
    this->updateTabVisibility();
}

bool Notebook::shouldShowTab(const NotebookTab *tab) const
{
    if (!this->showTabs_)
    {
        return false;
    }

    return this->acceptsTab(tab);
}

void Notebook::sortTabsAlphabetically()
{
    assert(!this->isNotebookLayoutLocked() &&
           "sortTabsAlphabetically called while notebook layout is locked");
    std::ranges::sort(this->items_, [](const Item &a, const Item &b) {
        const auto *lhsFolder = a.tab->folder();
        const auto *rhsFolder = b.tab->folder();
        const QString &lhs =
            lhsFolder != nullptr ? lhsFolder->name() : a.tab->getTitle();
        const QString &rhs =
            rhsFolder != nullptr ? rhsFolder->name() : b.tab->getTitle();
        const auto order = lhs.compare(rhs, Qt::CaseInsensitive);
        if (order != 0)
        {
            return order < 0;
        }
        if (lhsFolder != rhsFolder)
        {
            return std::less<>{}(lhsFolder, rhsFolder);
        }
        return a.tab->getTitle().compare(b.tab->getTitle(),
                                         Qt::CaseInsensitive) < 0;
    });

    this->performLayout(true);
    this->afterPageMoved();
}

SplitNotebook::SplitNotebook(Window *parent)
    : Notebook(parent)
{
    QObject::connect(this->addButton_, &Button::leftClicked, [this]() {
        QTimer::singleShot(80, this, [this] {
            this->addPage(true);
        });
    });

    // add custom buttons if they are not in the parent window frame
    if (!parent->hasCustomWindowFrame())
    {
        this->addCustomButtons();
    }

    auto *tabVisibilityActionGroup = new QActionGroup(this);
    tabVisibilityActionGroup->setExclusionPolicy(
        QActionGroup::ExclusionPolicy::Exclusive);

    this->showAllTabsAction = new QAction("Show all tabs", this);
    this->showAllTabsAction->setCheckable(true);
    this->showAllTabsAction->setShortcut(
        getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"on"}}));
    QObject::connect(this->showAllTabsAction, &QAction::triggered, this,
                     [this] {
                         this->setShowTabs(true);
                         getSettings()->tabVisibility.setValue(
                             NotebookTabVisibility::AllTabs);
                         this->showAllTabsAction->setChecked(true);
                     });
    tabVisibilityActionGroup->addAction(this->showAllTabsAction);

    this->onlyShowLiveTabsAction = new QAction("Only show live tabs", this);
    this->onlyShowLiveTabsAction->setCheckable(true);
    this->onlyShowLiveTabsAction->setShortcut(
        getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"liveOnly"}}));
    QObject::connect(this->onlyShowLiveTabsAction, &QAction::triggered, this,
                     [this] {
                         this->setShowTabs(true);
                         getSettings()->tabVisibility.setValue(
                             NotebookTabVisibility::LiveOnly);
                         this->onlyShowLiveTabsAction->setChecked(true);
                     });
    tabVisibilityActionGroup->addAction(this->onlyShowLiveTabsAction);

    this->hideAllTabsAction = new QAction("Hide all tabs", this);
    this->hideAllTabsAction->setCheckable(true);
    this->hideAllTabsAction->setShortcut(
        getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"off"}}));
    QObject::connect(this->hideAllTabsAction, &QAction::triggered, this,
                     [this] {
                         this->setShowTabs(false);
                         getSettings()->tabVisibility.setValue(
                             NotebookTabVisibility::AllTabs);
                         this->hideAllTabsAction->setChecked(true);
                     });
    tabVisibilityActionGroup->addAction(this->hideAllTabsAction);

    this->sortTabsAlphabeticallyAction_ =
        new QAction("Sort Tabs Alphabetically", this);
    if (this->isNotebookLayoutLocked())
    {
        this->sortTabsAlphabeticallyAction_->setEnabled(false);
    }
    QObject::connect(this->sortTabsAlphabeticallyAction_, &QAction::triggered,
                     [this] {
                         this->sortTabsAlphabetically();
                     });

    switch (getSettings()->tabVisibility.getEnum())
    {
        case NotebookTabVisibility::AllTabs: {
            this->showAllTabsAction->setChecked(true);
        }
        break;

        case NotebookTabVisibility::LiveOnly: {
            this->onlyShowLiveTabsAction->setChecked(true);
        }
        break;
    }

    getSettings()->tabVisibility.connect(
        [this](int val, auto) {
            auto visibility = NotebookTabVisibility(val);
            // Set the correct TabVisibilityFilter for the given visibility setting.
            // Note that selected tabs are always shown regardless of what the tab
            // filter returns, so no need to include `tab->isSelected()` in the
            // predicate. See Notebook::setTabVisibilityFilter.
            switch (visibility)
            {
                case NotebookTabVisibility::LiveOnly:
                    this->setTabVisibilityFilter([](const NotebookTab *tab) {
                        if (tab->alwaysShow())
                        {
                            return true;
                        }
                        return tab->isLive();
                    });
                    break;
                case NotebookTabVisibility::AllTabs:
                default:
                    this->setTabVisibilityFilter(nullptr);
                    break;
            }
        },
        this->signalHolder_, true);

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->selectSplit, [this](Split *split) {
            for (auto &&item : this->items())
            {
                if (auto *sc = dynamic_cast<SplitContainer *>(item.page))
                {
                    auto &&splits = sc->getSplits();
                    if (std::find(splits.begin(), splits.end(), split) !=
                        splits.end())
                    {
                        this->select(item.page);
                        split->setFocus();
                        break;
                    }
                }
            }
        });

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->selectSplitContainer,
        [this](SplitContainer *sc) {
            this->select(sc);
        });

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->scrollToMessageSignal,
        [this](const MessagePtr &message) {
            for (auto &&item : this->items())
            {
                if (auto *sc = dynamic_cast<SplitContainer *>(item.page))
                {
                    for (auto *split : sc->getSplits())
                    {
                        auto type = split->getChannel()->getType();
                        if (type != Channel::Type::TwitchMentions &&
                            type != Channel::Type::TwitchAutomod)
                        {
                            if (split->getChannelView().scrollToMessage(
                                    message))
                            {
                                return;
                            }
                        }
                    }
                }
            }
        });

    getSettings()->tabView.connect(
        [this] {
            this->setTabView(getSettings()->tabView.getEnum());
        },
        this->signalHolder_, true);

    getSettings()->growWrappedNotebookLines.connect(
        [this](bool value) {
            this->setGrowWrappedNotebookLines(value);
        },
        this->signalHolder_, true);

    // Load lock notebook layout state from settings
    this->setLockNotebookLayout(getSettings()->lockNotebookLayout.getValue());
}

void SplitNotebook::addNotebookActionsToMenu(QMenu *menu)
{
    Notebook::addNotebookActionsToMenu(menu);

    menu->addAction(this->sortTabsAlphabeticallyAction_);

    auto *submenu = menu->addMenu("Tab visibility");
    submenu->addAction(this->showAllTabsAction);
    submenu->addAction(this->onlyShowLiveTabsAction);
    submenu->addAction(this->hideAllTabsAction);
}

void SplitNotebook::toggleTabVisibility()
{
    if (this->getShowTabs())
    {
        this->hideAllTabsAction->trigger();
    }
    else
    {
        this->showAllTabsAction->trigger();
    }
}

void SplitNotebook::showEvent(QShowEvent * /*event*/)
{
    if (auto *page = this->getSelectedPage())
    {
        auto *split = page->getSelectedSplit();
        if (!split)
        {
            split = page->findChild<Split *>();
        }

        if (split)
        {
            split->scheduleDeferredTwitchRefresh();
            split->setFocus(Qt::OtherFocusReason);
        }
    }
}

void SplitNotebook::addCustomButtons()
{
    // settings
    auto *settingsBtn = this->addCustomButton<SvgButton>(SvgButton::Src{
        .dark = ":/buttons/settings-darkMode.svg",
        .light = ":/buttons/settings-lightMode.svg",
    });

    settingsBtn->setPadding({0, 0});

    // This is to ensure you can't lock yourself out of the settings
    if (getApp()->getArgs().safeMode)
    {
        settingsBtn->setVisible(true);
    }
    else
    {
        settingsBtn->setVisible(
            !getSettings()->hidePreferencesButton.getValue());

        getSettings()->hidePreferencesButton.connect(
            [this, settingsBtn](bool hide) {
                auto oldVisibility = settingsBtn->isVisible();
                auto newVisibility = !hide;
                settingsBtn->setVisible(newVisibility);
                if (oldVisibility != newVisibility)
                {
                    this->performLayout();
                }
            },
            this->signalHolder_, false);
    }

    QObject::connect(settingsBtn, &Button::leftClicked, [this] {
        getApp()->getWindows()->showSettingsDialog(this);
    });

    // account
    const SvgButton::Src normalAccountSrc{
        .dark = ":/buttons/account-darkMode.svg",
        .light = ":/buttons/account-lightMode.svg",
    };
    const SvgButton::Src expiredAccountSrc{
        .dark = ":/buttons/account-expired.svg",
        .light = ":/buttons/account-expired.svg",
    };

    auto *userBtn = this->addCustomButton<SvgButton>(normalAccountSrc);
    userBtn->setPadding({0, 0});

    userBtn->setVisible(!getSettings()->hideUserButton.getValue());
    getSettings()->hideUserButton.connect(
        [this, userBtn](bool hide) {
            auto oldVisibility = userBtn->isVisible();
            auto newVisibility = !hide;
            userBtn->setVisible(newVisibility);
            if (oldVisibility != newVisibility)
            {
                this->performLayout();
            }
        },
        this->signalHolder_, false);

    this->signalHolder_.managedConnect(
        getApp()->getAccounts()->twitch.loginExpired,
        [this, userBtn, expiredAccountSrc] {
            userBtn->setSource(expiredAccountSrc);
            if (!userBtn->isVisible())
            {
                userBtn->setVisible(true);
                this->performLayout();
            }
        });

    // currentUserChanged is boost::signals2 (leafyrino), not pajlada
    this->currentUserChangedConnection_ =
        getApp()->getAccounts()->twitch.currentUserChanged.connect(
            [this, userBtn, normalAccountSrc] {
                userBtn->setSource(normalAccountSrc);
                auto oldVisibility = userBtn->isVisible();
                auto newVisibility = !getSettings()->hideUserButton.getValue();
                userBtn->setVisible(newVisibility);
                if (oldVisibility != newVisibility)
                {
                    this->performLayout();
                }
            });

    QObject::connect(userBtn, &Button::leftClicked, [this, userBtn] {
        getApp()->getWindows()->showAccountSelectPopup(
            this->mapToGlobal(userBtn->rect().bottomRight()));
    });

    // updates
    auto *updateBtn = this->addCustomButton<SvgButton>(SvgButton::Src{
        .dark = ":/buttons/update-darkMode.svg",
        .light = ":/buttons/update-lightMode.svg",
    });
    initUpdateButton(
        *updateBtn,
        [this] {
            this->performLayout(false);
        },
        this->signalHolder_);

    // streamer mode
    this->streamerModeIcon_ = this->addCustomButton<SvgButton>(SvgButton::Src{
        .dark = ":/buttons/streamerModeEnabledDark.svg",
        .light = ":/buttons/streamerModeEnabledLight.svg",
    });

    QObject::connect(this->streamerModeIcon_, &Button::leftClicked, [this] {
        getApp()->getWindows()->showSettingsDialog(
            this, SettingsDialogPreference::StreamerMode);
    });
    QObject::connect(getApp()->getStreamerMode(), &IStreamerMode::changed, this,
                     &SplitNotebook::updateStreamerModeIcon);
    this->updateStreamerModeIcon();

    this->performLayout(false);
}

void SplitNotebook::updateStreamerModeIcon()
{
    if (this->streamerModeIcon_ == nullptr)
    {
        return;
    }

    auto oldVisibility = this->streamerModeIcon_->isVisible();
    auto newVisibility = getApp()->getStreamerMode()->isEnabled();

    this->streamerModeIcon_->setVisible(newVisibility);

    if (oldVisibility != newVisibility)
    {
        this->performLayout();
    }
}

void SplitNotebook::themeChangedEvent()
{
    this->updateStreamerModeIcon();
}

SplitContainer *SplitNotebook::addPage(bool select)
{
    auto *container = new SplitContainer(this);
    auto *tab = Notebook::addPage(container, QString(), select);
    container->setTab(tab);
    tab->setParent(this);
    return container;
}

void SplitNotebook::addPageToFolder(TabFolder *folder)
{
    this->moveToFolder(this->addPage(true)->getTab(), folder);
}

void SplitNotebook::popupFolder(TabFolder *folder)
{
    Window &window =
        getApp()->getWindows()->createWindow(WindowType::Popup, {});
    auto &notebook = window.getNotebook();
    auto *copy = notebook.addFolder(folder->name(), folder->color());

    SplitContainer *selected = nullptr;
    for (int i = 0; i < this->getPageCount(); i++)
    {
        auto *page = dynamic_cast<SplitContainer *>(this->getPageAt(i));
        if (page == nullptr || page->getTab()->folder() != folder)
        {
            continue;
        }
        auto *target = notebook.addPage();
        notebook.moveToFolder(target->getTab(), copy);
        page->copyTo(*target);
        if (selected == nullptr || page == this->getSelectedPage())
        {
            selected = target;
        }
    }
    if (selected != nullptr)
    {
        notebook.select(selected);
    }
    window.show();
}

SplitContainer *SplitNotebook::getOrAddSelectedPage()
{
    auto *selectedPage = this->getSelectedPage();

    if (selectedPage)
    {
        return dynamic_cast<SplitContainer *>(selectedPage);
    }

    return this->addPage();
}

SplitContainer *SplitNotebook::getSelectedPage()
{
    return dynamic_cast<SplitContainer *>(Notebook::getSelectedPage());
}

void SplitNotebook::select(QWidget *page, bool focusPage, bool recordInHistory)
{
    // If there's a previously selected page, go through its splits and
    // update their "last read message" indicator
    if (auto *selectedPage = this->getSelectedPage())
    {
        if (auto *splitContainer = dynamic_cast<SplitContainer *>(selectedPage))
        {
            for (auto *split : splitContainer->getSplits())
            {
                split->updateLastReadMessage();
            }
        }
    }

    this->Notebook::select(page, focusPage, recordInHistory);

    if (auto *selectedPage = this->getSelectedPage())
    {
        auto *split = selectedPage->getSelectedSplit();
        if (!split)
        {
            split = selectedPage->findChild<Split *>();
        }

        if (split)
        {
            split->scheduleDeferredTwitchRefresh();
        }
    }
}

void SplitNotebook::forEachSplit(const std::function<void(Split *)> &cb)
{
    for (const auto &item : this->items())
    {
        auto *page = dynamic_cast<SplitContainer *>(item.page);
        if (!page)
        {
            continue;
        }
        for (auto *split : page->getSplits())
        {
            cb(split);
        }
    }
}

void SplitNotebook::setLockNotebookLayout(bool value)
{
    Notebook::setLockNotebookLayout(value);
    getSettings()->lockNotebookLayout.setValue(value);
    this->sortTabsAlphabeticallyAction_->setEnabled(!value);
}

void SplitNotebook::setShowTabs(bool value)
{
    Notebook::setShowTabs(value);

    // show a popup upon hiding tabs
    if (!value && getSettings()->informOnTabVisibilityToggle.getValue())
    {
        this->showTabVisibilityInfoPopup();
    }
}

void SplitNotebook::afterPageAdded()
{
    getApp()->getWindows()->queueSave();
}

void SplitNotebook::afterPageRemoved()
{
    getApp()->getWindows()->queueSave();
}

void SplitNotebook::openTabSearch()
{
    if (auto *window = dynamic_cast<Window *>(this->window()))
    {
        auto *switcher = new QuickSwitcherPopup(window);
        switcher->showAllTabs();
        switcher->show();
    }
}

void SplitNotebook::afterPageMoved()
{
    getApp()->getWindows()->queueSave();
}

void SplitNotebook::showTabVisibilityInfoPopup()
{
    auto unhideSeq = getApp()->getHotkeys()->getDisplaySequence(
        HotkeyCategory::Window, "setTabVisibility", {std::vector<QString>()});
    if (unhideSeq.isEmpty())
    {
        unhideSeq = getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"toggle"}});
    }
    if (unhideSeq.isEmpty())
    {
        unhideSeq = getApp()->getHotkeys()->getDisplaySequence(
            HotkeyCategory::Window, "setTabVisibility", {{"on"}});
    }
    QString hotkeyInfo = "(currently unbound)";
    if (!unhideSeq.isEmpty())
    {
        hotkeyInfo =
            "(" + unhideSeq.toString(QKeySequence::SequenceFormat::NativeText) +
            ")";
    }
    QMessageBox msgBox(this->window());
    msgBox.window()->setWindowTitle("JilChat Chatterino - hidden tabs");
    msgBox.setText("You've just hidden your tabs.");
    msgBox.setInformativeText(
        "You can toggle tabs by using the keyboard shortcut " + hotkeyInfo +
        " or right-clicking the tab area and selecting \"Toggle "
        "visibility of tabs\".");
    msgBox.addButton(QMessageBox::Ok);
    auto *dsaButton =
        msgBox.addButton("Don't show again", QMessageBox::YesRole);

    msgBox.setDefaultButton(QMessageBox::Ok);

    msgBox.exec();

    if (msgBox.clickedButton() == dsaButton)
    {
        getSettings()->informOnTabVisibilityToggle.setValue(false);
    }
}

}  // namespace chatterino
