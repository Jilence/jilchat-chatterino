// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/BaseWidget.hpp"

#include <pajlada/signals/signalholder.hpp>

#include <functional>
#include <optional>
#include <vector>

namespace chatterino {

class NotebookTab;
class TabFolder;

class ChannelSidebar : public BaseWidget
{
public:
    explicit ChannelSidebar(QWidget *parent = nullptr);

    void setTabs(std::vector<NotebookTab *> tabs, bool onlyPictures);
    int preferredWidth(bool onlyPictures) const;

    std::function<void(NotebookTab *)> onSelected;
    std::function<void(TabFolder *)> onFolderToggled;
    std::function<void()> onAdd;
    std::function<void()> onSearch;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool event(QEvent *event) override;

private:
    enum class RowType {
        Header,
        OfflineHeader,
        Folder,
        Tab,
    };

    struct Row {
        RowType type = RowType::Tab;
        QString title;
        NotebookTab *tab = nullptr;
        TabFolder *folder = nullptr;
        int top = 0;
        int height = 0;
    };

    enum class Action {
        None,
        Search,
        Add,
        ToggleWidth,
    };

    int px(double value) const;
    int footerHeight() const;
    int maxOffset() const;
    void rebuild();
    void revealSelected();
    void setHovered(const QPoint &position);
    std::optional<size_t> rowAt(const QPoint &position) const;
    Action actionAt(const QPoint &position) const;
    void paintRow(QPainter &painter, const Row &row, bool hovered) const;
    void paintFolder(QPainter &painter, const Row &row, bool hovered) const;
    void paintFooter(QPainter &painter) const;

    std::vector<NotebookTab *> tabs_;
    std::vector<Row> rows_;
    std::optional<size_t> hovered_;
    Action hoveredAction_ = Action::None;
    NotebookTab *pressed_ = nullptr;
    NotebookTab *lastSelected_ = nullptr;
    bool onlyPictures_ = false;
    int contentHeight_ = 0;
    int offset_ = 0;

    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
