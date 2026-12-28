// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "widgets/BaseWidget.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace chatterino {

class Image;
using ImagePtr = std::shared_ptr<Image>;
struct TwitchUser;

class EmoteSectionBar : public BaseWidget
{
public:
    struct Section {
        QString key;
        QString title;
        std::shared_ptr<TwitchUser> owner;
        ImagePtr image;
        size_t firstMessage = 0;
    };

    explicit EmoteSectionBar(QWidget *parent = nullptr);

    static int widthForScale(float scale);

    void setSections(std::vector<Section> sections);
    bool isEmpty() const;
    void setCurrentMessage(size_t message);

    std::function<void(size_t)> onSelected;

protected:
    void scaleChangedEvent(float scale) override;
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool event(QEvent *event) override;

private:
    struct Entry {
        Section section;
        ImagePtr image;
    };

    int itemSize() const;
    int maxOffset() const;
    QRect itemRect(size_t index) const;
    std::optional<size_t> entryAt(const QPoint &position) const;
    QString titleOf(const Entry &entry) const;
    void setCurrent(size_t index);

    std::vector<Entry> entries_;
    std::vector<std::pair<size_t, size_t>> starts_;
    std::optional<size_t> hovered_;
    size_t current_ = 0;
    int offset_ = 0;

    pajlada::Signals::SignalHolder signalHolder_;
};

}  // namespace chatterino
