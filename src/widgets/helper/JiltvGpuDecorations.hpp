// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QCanvasImage>
#include <QPoint>

#include <memory>
#include <optional>

class QCanvasPainter;
class QRhi;
class QRhiCommandBuffer;
class QRhiTexture;

namespace chatterino::jiltv {

struct GpuFrame;

class GpuDecorationRenderer
{
public:
    struct Slot {
        QCanvasImage image;
        QPoint origin;
    };
    GpuDecorationRenderer();
    ~GpuDecorationRenderer();
    // validated on direct3d 11 only
    static bool supports(QRhi *rhi);
    void begin(QCanvasPainter *canvas, QRhi *rhi);
    // nullopt when it does not fit: draw jiltv::emulateGpuFrame instead
    std::optional<Slot> add(const std::shared_ptr<const GpuFrame> &frame);
    // before endCanvasPainting, the canvas pass samples the result
    void render(QRhiCommandBuffer *commands);
    void clear();
    QRhiTexture *target() const;

private:
    struct Private;
    std::unique_ptr<Private> d_;
};

}  // namespace chatterino::jiltv
