// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QCanvasImage>
#include <QImage>
#include <QPoint>

#include <memory>
#include <optional>

class QCanvasPainter;
class QRhi;
class QRhiCommandBuffer;

namespace chatterino::jiltv {

class TextureAtlas
{
public:
    struct Image {
        QCanvasImage page;
        QPoint origin;
    };
    TextureAtlas();
    ~TextureAtlas();
    void begin(QCanvasPainter *canvas, QRhi *rhi, uint64_t frame);
    std::optional<Image> find(qint64 key);
    /// Only provenance-tagged JilTV keys are accepted, including on cache hits.
    /// Draw within the original pixel bounds; out-of-bounds source rectangles
    /// require the standalone path to retain its texture-clamp semantics.
    std::optional<Image> get(qint64 key, const QImage &pixels);
    void upload(QRhiCommandBuffer *commands);
    void clear();
    qsizetype allocatedBytes() const;

private:
    struct Private;
    std::unique_ptr<Private> d_;
};

}  // namespace chatterino::jiltv
