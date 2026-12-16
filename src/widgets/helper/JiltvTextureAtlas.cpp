// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/JiltvTextureAtlas.hpp"

#include "providers/jiltv/JiltvTexture.hpp"
#include "util/DebugCount.hpp"
#include "widgets/helper/JiltvAtlasPacking.hpp"

#include <QCanvasPainter>
#include <QHash>
#include <rhi/qrhi.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace chatterino::jiltv {
namespace {
constexpr int PADDING = 2;
constexpr int64_t MAX_BYTES = int64_t{16} * 1024 * 1024;
constexpr size_t MAX_PAGES = 64;

QImage padded(const QImage &source)
{
    const auto pixels =
        source.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    QImage out(pixels.size() + QSize(2 * PADDING, 2 * PADDING),
               pixels.format());
    if (out.isNull())
    {
        return {};
    }
    for (int y = 0; y < out.height(); ++y)
    {
        const auto *row = pixels.constScanLine(
            std::clamp(y - PADDING, 0, pixels.height() - 1));
        auto *dest = out.scanLine(y);
        std::memcpy(dest + PADDING * 4, row, pixels.width() * 4);
        for (int x = 0; x < PADDING; ++x)
        {
            std::memcpy(dest + x * 4, row, 4);
            std::memcpy(dest + (out.width() - 1 - x) * 4,
                        row + (pixels.width() - 1) * 4, 4);
        }
    }
    return out;
}
}  // namespace

struct TextureAtlas::Private {
    struct Page {
        QRhiTexture *texture = nullptr;
        QCanvasImage image;
        AtlasPacking packing;
        uint64_t lastFrame = 0;
        qsizetype bytes = 0;
    };
    struct Entry {
        size_t page;
        QPoint origin;
    };
    QCanvasPainter *canvas = nullptr;
    QRhi *rhi = nullptr;
    uint64_t frame = 0;
    std::vector<Page> pages;
    QHash<qint64, Entry> entries;
    QRhiResourceUpdateBatch *updates = nullptr;
    int64_t reportedUsed = 0;
    int64_t reportedWaste = 0;
    bool pressure = false;

    void release(size_t index)
    {
        auto &page = pages[index];
        if (!page.texture)
            return;
        for (auto it = entries.begin(); it != entries.end();)
        {
            if (it->page == index)
                it = entries.erase(it);
            else
                ++it;
        }
        canvas->removeImage(page.image);
        page.texture->deleteLater();
        DebugCount::decrease(DebugObject::JiltvAtlasBytes, page.bytes);
        page.texture = nullptr;
        page.image = {};
        page.packing = AtlasPacking();
        page.lastFrame = 0;
        page.bytes = 0;
        DebugCount::decrease(DebugObject::JiltvAtlasPages);
    }
};

TextureAtlas::TextureAtlas()
    : d_(std::make_unique<Private>())
{
}
TextureAtlas::~TextureAtlas()
{
    this->clear();
}

void TextureAtlas::begin(QCanvasPainter *canvas, QRhi *rhi, uint64_t frame)
{
    d_->canvas = canvas;
    d_->rhi = rhi;
    d_->frame = frame;
    // Reclaim cold pages only between frames. No entry used in the previous
    // frame can be invalidated while the next frame is being recorded.
    for (size_t i = 0; i < d_->pages.size(); ++i)
    {
        if (d_->pages[i].texture && d_->pages[i].lastFrame + 300 < frame)
        {
            d_->release(i);
            DebugCount::increase(DebugObject::JiltvAtlasEvictions);
        }
    }
    if (d_->pressure)
    {
        auto oldest = d_->pages.size();
        for (size_t i = 0; i < d_->pages.size(); ++i)
        {
            const auto &page = d_->pages[i];
            if (page.texture && page.lastFrame + 1 < frame &&
                (oldest == d_->pages.size() ||
                 page.lastFrame < d_->pages[oldest].lastFrame))
                oldest = i;
        }
        if (oldest < d_->pages.size())
        {
            d_->release(oldest);
            DebugCount::increase(DebugObject::JiltvAtlasEvictions);
        }
        d_->pressure = false;
    }
}

std::optional<TextureAtlas::Image> TextureAtlas::get(qint64 key,
                                                     const QImage &pixels)
{
    // Qt samples straight RGBA8888 before premultiplying in its shader. Such
    // images need the original standalone path; mixing them into a premultiplied
    // page would change interpolation at translucent edges.
    if (!ownsTexture(key) || !d_->rhi || pixels.isNull() ||
        pixels.format() == QImage::Format_RGBA8888 || pixels.width() > 512 ||
        pixels.height() > 256)
    {
        return std::nullopt;
    }
    if (auto hit = this->find(key))
        return hit;
    const QSize size = pixels.size() + QSize(2 * PADDING, 2 * PADDING);
    size_t index = 0;
    std::optional<QRect> rect;
    for (; index < d_->pages.size(); ++index)
    {
        if (d_->pages[index].texture &&
            (rect = d_->pages[index].packing.insert(size)))
            break;
    }
    if (!rect)
    {
        int side = 256;
        while (side < size.width() || side < size.height())
            side *= 2;
        const qsizetype cost = qsizetype{side} * side * 4;
        if (this->allocatedBytes() + cost > MAX_BYTES)
        {
            d_->pressure = true;
            DebugCount::increase(DebugObject::JiltvAtlasFallbacks);
            return std::nullopt;
        }
        index = d_->pages.size();
        for (size_t i = 0; i < d_->pages.size(); ++i)
        {
            if (!d_->pages[i].texture)
            {
                index = i;
                break;
            }
        }
        if (index == d_->pages.size() && index >= MAX_PAGES)
        {
            // Bounded growth: an active full atlas falls back to standalone
            // textures. Never evict resources already referenced this frame.
            DebugCount::increase(DebugObject::JiltvAtlasFallbacks);
            d_->pressure = true;
            return std::nullopt;
        }
        if (index == d_->pages.size())
            d_->pages.emplace_back();
        auto &page = d_->pages[index];
        page.texture = d_->rhi->newTexture(QRhiTexture::RGBA8, {side, side});
        if (!page.texture->create())
        {
            delete page.texture;
            page.texture = nullptr;
            return std::nullopt;
        }
        page.image = d_->canvas->addImage(
            page.texture, QCanvasPainter::ImageFlag::Premultiplied);
        if (page.image.isNull())
        {
            page.texture->deleteLater();
            page.texture = nullptr;
            return std::nullopt;
        }
        DebugCount::increase(DebugObject::JiltvAtlasPages);
        page.bytes = cost;
        DebugCount::increase(DebugObject::JiltvAtlasBytes, cost);
        page.packing = AtlasPacking(side);
        rect = page.packing.insert(size);
    }
    auto &page = d_->pages[index];
    const auto uploadPixels = padded(pixels);
    if (uploadPixels.isNull())
        return std::nullopt;
    if (!d_->updates)
        d_->updates = d_->rhi->nextResourceUpdateBatch();
    QRhiTextureSubresourceUploadDescription upload(uploadPixels);
    upload.setDestinationTopLeft(rect->topLeft());
    d_->updates->uploadTexture(
        page.texture,
        QRhiTextureUploadDescription{QRhiTextureUploadEntry(0, 0, upload)});
    const auto origin = rect->topLeft() + QPoint(PADDING, PADDING);
    d_->entries.insert(key, {index, origin});
    page.lastFrame = d_->frame;
    DebugCount::increase(DebugObject::JiltvAtlasUploads);
    DebugCount::increase(DebugObject::JiltvAtlasUploadBytes,
                         uploadPixels.sizeInBytes());
    return Image{page.image, origin};
}

std::optional<TextureAtlas::Image> TextureAtlas::find(qint64 key)
{
    if (ownsTexture(key))
    {
        if (const auto it = d_->entries.constFind(key);
            it != d_->entries.cend())
        {
            auto &page = d_->pages[it->page];
            page.lastFrame = d_->frame;
            DebugCount::increase(DebugObject::JiltvAtlasHits);
            return Image{page.image, it->origin};
        }
    }
    return std::nullopt;
}

void TextureAtlas::upload(QRhiCommandBuffer *commands)
{
    if (d_->updates)
    {
        commands->resourceUpdate(d_->updates);
        d_->updates = nullptr;
    }
    int64_t used = 0;
    int64_t reserved = 0;
    for (const auto &page : d_->pages)
    {
        used += page.packing.usedArea();
        reserved += page.packing.reservedArea();
    }
    DebugCount::increase(DebugObject::JiltvAtlasUsedPixels,
                         used - d_->reportedUsed);
    DebugCount::increase(DebugObject::JiltvAtlasShelfWastePixels,
                         reserved - used - d_->reportedWaste);
    d_->reportedUsed = used;
    d_->reportedWaste = reserved - used;
}

void TextureAtlas::clear()
{
    if (d_->updates)
    {
        d_->updates->release();
        d_->updates = nullptr;
    }
    for (size_t i = 0; i < d_->pages.size(); ++i)
        d_->release(i);
    d_->pages.clear();
    d_->entries.clear();
    DebugCount::decrease(DebugObject::JiltvAtlasUsedPixels, d_->reportedUsed);
    DebugCount::decrease(DebugObject::JiltvAtlasShelfWastePixels,
                         d_->reportedWaste);
    d_->reportedUsed = 0;
    d_->reportedWaste = 0;
    d_->pressure = false;
    d_->canvas = nullptr;
    d_->rhi = nullptr;
}

qsizetype TextureAtlas::allocatedBytes() const
{
    qsizetype bytes = 0;
    for (const auto &page : d_->pages)
        bytes += page.bytes;
    return bytes;
}

}  // namespace chatterino::jiltv
