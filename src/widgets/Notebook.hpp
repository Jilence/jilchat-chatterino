// SPDX-FileCopyrightText: 2016 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "util/TabHistory.hpp"
#include "widgets/BaseWidget.hpp"
#include "widgets/NotebookEnums.hpp"

#include <boost/signals2.hpp>
#include <pajlada/signals/signal.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QList>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace chatterino {

class Button;
class SvgButton;
class Window;
class DrawnButton;
class NotebookTab;
class TabFolder;
class SplitContainer;
class ChannelSidebar;
class LabelButton;
enum class TabView : std::uint8_t;
class Split;

using TabVisibilityFilter = std::function<bool(const NotebookTab *)>;

class Notebook : public BaseWidget
{
    Q_OBJECT

    friend class TwitchChatDock;

public:
    explicit Notebook(QWidget *parent);
    ~Notebook() override = default;

    NotebookTab *addPage(QWidget *page, QString title = QString(),
                         bool select = false);

    /**
     * @brief Adds a page to the Notebook at a given position.
     *
     * @param position if set to -1, adds the page to the end
     **/
    NotebookTab *addPageAt(QWidget *page, int position,
                           QString title = QString(), bool select = false);
    void removePage(QWidget *page);
    void duplicatePage(QWidget *page);
    void removeCurrentPage();

    /**
     * @brief Returns index of page in Notebook, or -1 if not found.
     **/
    int indexOf(QWidget *page) const;

    /**
     * @brief Returns the visible index of page in Notebook, or -1 if not found.
     * Given page should be visible according to the set TabVisibilityFilter.
     **/
    int visibleIndexOf(QWidget *page) const;

    /**
     * @brief Returns the number of visible tabs in Notebook.
     **/
    int getVisibleTabCount() const;

    /**
     * @brief Selects the Notebook tab containing the given page.
     **/
    virtual void select(QWidget *page, bool focusPage = true,
                        bool recordInHistory = true);

    void selectHistoryBack(bool focusPage);
    void selectHistoryForward(bool focusPage);
    QWidget *getPreviousVisitedPage() const;
    std::vector<QWidget *> getVisitHistoryPages() const;

    /**
     * @brief Selects the Notebook tab at the given index. Ignores whether tabs
     * are visible or not.
     **/
    void selectIndex(int index, bool focusPage = true);

    /**
     * @brief Selects the index'th visible tab in the Notebook.
     *
     * For example, selecting the 0th visible tab selects the first tab in this
     * Notebook that is visible according to the TabVisibilityFilter. If no filter
     * is set, equivalent to Notebook::selectIndex.
     **/
    void selectVisibleIndex(int index, bool focusPage = true);

    /**
     * @brief Selects the next visible tab. Wraps to the start if required.
     **/
    void selectNextTab(bool focusPage = true, bool recordInHistory = true);

    /**
     * @brief Selects the previous visible tab. Wraps to the end if required.
     **/
    void selectPreviousTab(bool focusPage = true, bool recordInHistory = true);

    void scrollTabs(QWheelEvent *event);

    /**
     * @brief Selects the last visible tab.
     **/
    void selectLastTab(bool focusPage = true);

    int getPageCount() const;
    QWidget *getPageAt(int index) const;
    int getSelectedIndex() const;
    QWidget *getSelectedPage() const;

    QWidget *tabAt(QPoint point, int &index, int maxWidth = 2000000000);
    void rearrangePage(QWidget *page, int index);
    void dragTab(NotebookTab *tab, QPoint point);
    void finishTabDrag(NotebookTab *tab);
    void dragFolder(TabFolder *folder, QPoint point);

    const std::vector<TabFolder *> &folders() const;
    TabFolder *addFolder(const QString &name, const QColor &color,
                         bool collapsed = false);
    QColor nextFolderColor() const;
    void askForNewFolder(NotebookTab *tab, NotebookTab *other = nullptr);
    void moveToFolder(NotebookTab *tab, TabFolder *folder);
    void toggleFolder(TabFolder *folder);
    void dissolveFolder(TabFolder *folder);
    void closeFolder(TabFolder *folder);
    void folderChanged();
    /// Opens copies of the folder's tabs in a new window.
    virtual void popupFolder(TabFolder * /*folder*/)
    {
    }
    virtual void addPageToFolder(TabFolder * /*folder*/)
    {
    }

    bool getAllowUserTabManagement() const;
    void setAllowUserTabManagement(bool value);

    bool getShowAddButton() const;
    void setShowAddButton(bool value);

    void setTabLocation(NotebookTabLocation location);
    NotebookTabLocation tabLocation() const;

    bool isNotebookLayoutLocked() const;
    virtual void setLockNotebookLayout(bool value);

    virtual void addNotebookActionsToMenu(QMenu *menu);

    // Update layout and tab visibility
    void refresh();
    void tabUpdated();

protected:
    void setTabView(TabView view);
    virtual void openTabSearch()
    {
    }

    bool getShowTabs() const;
    virtual void setShowTabs(bool value);

    bool getShowLine() const;
    void setShowLine(bool value);

    void setGrowWrappedNotebookLines(bool value);

    void scaleChangedEvent(float scale_) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void paintEvent(QPaintEvent *) override;

    virtual void afterPageAdded()
    {
    }
    virtual void afterPageRemoved()
    {
    }
    virtual void afterPageMoved()
    {
    }

    DrawnButton *addButton_;

    template <typename T>
    T *addCustomButton(auto &&...args)
    {
        auto *btn = new T(std::forward<decltype(args)>(args)..., this);
        this->customButtons_.push_back(btn);

        return btn;
    }

    struct Item {
        NotebookTab *tab{};
        QWidget *page{};
        QWidget *selectedWidget{};
    };

    const QList<Item> items()
    {
        return this->items_;
    }

    /**
     * @brief Apply the given tab visibility filter
     *
     * An empty function can be provided to denote that no filter will be applied
     *
     * Tabs will be redrawn after this function is called.
     **/
    void setTabVisibilityFilter(TabVisibilityFilter filter);

    /**
     * @brief shouldShowTab has the final say whether a tab should be visible right now.
     **/
    bool shouldShowTab(const NotebookTab *tab) const;

    void performLayout(bool animate = false);

    void sortTabsAlphabetically();

private:
    struct LayoutItem;
    struct LayoutContext;

    void performHorizontalLayout(const LayoutContext &ctx, bool animated);
    void performVerticalLayout(const LayoutContext &ctx, bool animated);

    /**
     * @brief Updates the visibility state of all tabs
     **/
    void updateTabVisibility();
    bool usesSidebar() const;
    NotebookTabLocation effectiveTabLocation() const;
    void applyTabLocation();
    void updateViewWidgets();
    void performSidebarLayout(const std::vector<Item> &items);
    std::vector<LayoutItem> visibleInRow(const std::vector<Item> &items);

    bool passesFilter(const NotebookTab *tab) const;
    bool acceptsTab(const NotebookTab *tab) const;
    bool showsFolders() const;
    bool isTuckedAway(const NotebookTab *tab) const;
    void groupFolderItems();
    std::pair<int, int> folderRange(const TabFolder *folder) const;
    void pruneFolders();
    void placeTab(int from, int to, TabFolder *folder);
    void clearDropTarget();
    double progressIn(const QRect &rect, QPoint point) const;
    void resizeAddButton();

    bool containsPage(QWidget *page) const;
    std::optional<Item> findItem(QWidget *page);

    void pruneInvalidHistoryEntries();

    static bool containsChild(const QObject *obj, const QObject *child);
    NotebookTab *getTabFromPage(QWidget *page);

    // Returns the number of buttons in `customButtons_` that are visible
    size_t visibleButtonCount() const;

    QList<Item> items_;
    std::vector<TabFolder *> folders_;

    QTimer dragHoldTimer_;
    QPointer<NotebookTab> holdTarget_;
    QPointer<NotebookTab> mergeTarget_;
    QPointer<NotebookTab> lastSwapped_;
    QPointer<TabFolder> dropFolder_;
    QMenu *menu_ = nullptr;
    QWidget *selectedPage_ = nullptr;

    TabHistory tabHistory_;

    std::vector<Button *> customButtons_;

    bool allowUserTabManagement_ = false;
    bool showTabs_ = true;
    bool showLine_ = true;
    bool showAddButton_ = false;
    int lineOffset_ = 20;
    int mouseWheelDelta_ = 0;
    bool lockNotebookLayout_ = false;
    bool growWrappedNotebookLines = false;

    bool refreshPaused_ = false;
    bool refreshRequested_ = false;

    NotebookTabLocation tabLocation_ = NotebookTabLocation::Top;
    NotebookTabLocation requestedTabLocation_ = NotebookTabLocation::Top;
    TabView tabView_{};
    ChannelSidebar *sidebar_{};
    LabelButton *overflowButton_{};
    std::vector<const NotebookTab *> overflowTabs_;
    bool tabUpdateQueued_ = false;

    QAction *lockNotebookLayoutAction_;
    QAction *toggleTopMostAction_;

    // This filter, if set, is used to figure out the visibility of
    // the tabs in this notebook.
    TabVisibilityFilter tabVisibilityFilter_;
};

class SplitNotebook : public Notebook
{
    /// Hides the tabs while docked over Twitch chat
    friend class TwitchChatDock;

public:
    SplitNotebook(Window *parent);

    SplitContainer *addPage(bool select = false);
    SplitContainer *getOrAddSelectedPage();
    /// Returns `nullptr` when no page is selected.
    SplitContainer *getSelectedPage();
    void select(QWidget *page, bool focusPage = true,
                bool recordInHistory = true) override;
    void themeChangedEvent() override;

    void addNotebookActionsToMenu(QMenu *menu) override;
    void addPageToFolder(TabFolder *folder) override;
    void popupFolder(TabFolder *folder) override;

    void forEachSplit(const std::function<void(Split *)> &cb);

    /**
     * Toggles between the "Show all tabs" and "Hide all tabs" tab visibility states
     */
    void toggleTabVisibility();

    QAction *showAllTabsAction;
    QAction *onlyShowLiveTabsAction;
    QAction *hideAllTabsAction;

protected:
    void showEvent(QShowEvent *event) override;

    void setShowTabs(bool value) override;

    void afterPageAdded() override;
    void afterPageRemoved() override;
    void afterPageMoved() override;
    void openTabSearch() override;

private:
    QAction *sortTabsAlphabeticallyAction_;

    void addCustomButtons();

    pajlada::Signals::SignalHolder signalHolder_;
    boost::signals2::scoped_connection currentUserChangedConnection_;

    // Main window on Windows has basically a duplicate of this in Window
    SvgButton *streamerModeIcon_{};
    void updateStreamerModeIcon();

    void setLockNotebookLayout(bool value) override;

    /**
     * @brief Show a popup informing the user of some big tab visibility changes
     **/
    void showTabVisibilityInfoPopup();
};

}  // namespace chatterino
