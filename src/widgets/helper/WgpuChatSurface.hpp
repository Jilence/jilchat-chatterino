#pragma once

#include <QImage>
#include <QWidget>

#include <functional>
#include <memory>

class QPainter;

namespace chatterino {

// chat view drawn by jiltv-render (wgpu): messages are recorded once as gpu
// instances (glyph/image atlas quads) and replayed every frame
class WgpuChatSurface final : public QWidget
{
public:
    // nullptr when no adapter or window system is usable
    static WgpuChatSurface *create(QWidget *parent,
                                   std::function<void(QPainter &)> draw,
                                   std::function<void()> failed);
    ~WgpuChatSurface() override;

    void requestFrame();
    QPaintEngine *paintEngine() const override;

    // test/diagnostic entry: draws offscreen through the same pipeline;
    // returns BGRA premultiplied pixels
    static QImage renderOffscreen(QSize logicalSize, qreal dpr,
                                  const std::function<void(QPainter &)> &draw);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    WgpuChatSurface(QWidget *parent, std::function<void(QPainter &)> draw,
                    std::function<void()> failed);
    bool ensureSurface();
    void render();

    struct Private;
    std::unique_ptr<Private> d_;
};

}  // namespace chatterino
