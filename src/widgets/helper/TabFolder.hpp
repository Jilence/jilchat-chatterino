// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/Common.hpp"
#include "widgets/BaseWidget.hpp"
#include "widgets/NotebookEnums.hpp"

#include <QColor>
#include <QIcon>
#include <QPropertyAnimation>
#include <QString>

#include <optional>
#include <utility>
#include <vector>

class QLineEdit;

namespace chatterino {

class Notebook;
class NotebookTab;

const std::vector<std::pair<QString, QColor>> &tabColorPresets();
QIcon tabColorIcon(QColor color);

class TabFolder : public BaseWidget
{
public:
    struct Look {
        QString name;
        QColor color;
    };

    TabFolder(Notebook *notebook, Look look, bool collapsed);

    static std::optional<Look> askForLook(QWidget *parent, const QString &title,
                                          const Look &initial);
    static void paintLine(QPainter &painter, const QRect &rect,
                          NotebookTabLocation location, const QColor &color);

    static void paintDropTarget(QPainter &painter, const QRect &rect,
                                float scale, const QColor &color);

    void setDropTarget(bool value);
    const QString &name() const;
    const QColor &color() const;
    bool collapsed() const;
    void setCollapsed(bool value);

    void setTabs(std::vector<NotebookTab *> tabs);
    const std::vector<NotebookTab *> &tabs() const;
    bool isLive() const;
    HighlightState highlightState() const;

    void showContextMenu(QPoint position);
    void paintTile(QPainter &painter, const QRectF &rect) const;

    int minimumTabWidth() const;
    void growWidth(int width);
    void commitSize(bool notify);
    void queueMove(QPoint to, bool animated);
    void commitMove();
    void moveAnimated(QPoint to, bool animated);
    void setInLastRow(bool value);
    void setVisibleEdgeFlags(bool first, bool last);
    QRect getDesiredRect() const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    int px(double value) const;
    void paintClassicBackground(QPainter &painter, HighlightState state) const;
    void paintModernBackground(QPainter &painter, HighlightState state) const;
    void paintChevron(QPainter &painter, QPointF center) const;
    QFont nameFont() const;
    int pictureSize() const;
    int picturesWidth(size_t count) const;
    std::vector<NotebookTab *> picturedTabs(size_t limit) const;
    void paintPicture(QPainter &painter, const QRectF &rect,
                      const NotebookTab *tab) const;

    Notebook *notebook_;
    Look look_;
    bool collapsed_;
    std::vector<NotebookTab *> tabs_;

    int growWidth_ = 0;
    bool isInLastRow_ = false;
    bool dropTarget_ = false;
    bool pressed_ = false;
    bool dragging_ = false;
    QPoint pressPosition_;
    bool isFirstVisible_ = false;
    bool isLastVisible_ = false;
    QPoint desiredPosition_;
    bool queuedMoveAnimated_ = false;
    QPoint queuedMove_;
    QPropertyAnimation moveAnimation_;
};

class TabFolderEditor : public QWidget
{
public:
    explicit TabFolderEditor(const TabFolder::Look &initial,
                             QWidget *parent = nullptr);

    TabFolder::Look look() const;

private:
    QLineEdit *name_;
    QColor color_;
};

}  // namespace chatterino
