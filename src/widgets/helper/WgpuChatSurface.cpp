#include "widgets/helper/WgpuChatSurface.hpp"

#include "messages/layouts/MessagePaintRecorder.hpp"
#include "providers/jiltv/JiltvGpuPaint.hpp"
#include "util/DebugCount.hpp"
#include "widgets/helper/JiltvAtlasPacking.hpp"

#include <jiltv_render.h>
#include <private/qfontengine_p.h>
#include <private/qtextengine_p.h>
#include <QBuffer>
#include <QDataStream>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEngine>
#include <QPaintEvent>
#include <QPointer>
#include <QSet>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace chatterino {

namespace {

constexpr int IMAGE_PADDING = 1;
constexpr int GLYPH_PADDING = 1;
constexpr uint32_t NEAREST_BIT = 1U << 7;

uint32_t metaOf(uint32_t kind, uint32_t blend, uint32_t clip = 0)
{
    return kind | (blend << 4) | (clip << 8);
}

uint32_t blendOf(uint32_t meta)
{
    return (meta >> 4) & 7;
}

std::array<uint8_t, 4> premultiplied(const QColor &color, qreal opacity)
{
    const auto rgba = color.toRgb();
    const int a = qBound(0, qRound(rgba.alphaF() * opacity * 255), 255);
    const auto mul = [a](int c) {
        return static_cast<uint8_t>((c * a + 127) / 255);
    };
    return {mul(rgba.red()), mul(rgba.green()), mul(rgba.blue()),
            static_cast<uint8_t>(a)};
}

struct GlyphKey {
    QFontEngine *engine;
    glyph_t glyph;
    int subX;
    int subY;
    qint32 scaleX;
    qint32 scaleY;
    bool operator==(const GlyphKey &o) const
    {
        return engine == o.engine && glyph == o.glyph && subX == o.subX &&
               subY == o.subY && scaleX == o.scaleX && scaleY == o.scaleY;
    }
};

size_t qHash(const GlyphKey &k, size_t seed = 0)
{
    return qHashMulti(seed, quintptr(k.engine), k.glyph, k.subX, k.subY,
                      k.scaleX, k.scaleY);
}

struct GlyphSlot {
    QRect rect;  // atlas texels; empty: blank glyph
    QPoint offset;
    bool color = false;
};

// one shared set of atlases for every surface (one device)
constexpr int FRAME_PAGE = JR_INITIAL_SIDE;
// a page drawn in the last frames is still on screen: grow
// instead of evicting it
constexpr quint64 THRASH_FRAMES = 2;

struct FramePage {
    QPoint origin;
    jiltv::AtlasPacking packing{FRAME_PAGE};
    quint64 lastUsed = 0;
    std::vector<qint64> keys;
};

struct Atlases {
    jiltv::AtlasPacking glyphPacking{JR_INITIAL_SIDE};
    QHash<GlyphKey, GlyphSlot> glyphs;
    QSet<QFontEngine *> engines;
    jiltv::AtlasPacking imagePacking{JR_INITIAL_SIDE};
    QHash<qint64, QRect> images;
    // animated frames: pages of FRAME_PAGE², least recently drawn page
    // evicted first
    int frameSide = JR_INITIAL_SIDE;
    std::vector<FramePage> pages;
    QHash<qint64, std::pair<QRect, int>> frames;
    quint64 frameNumber = 1;
    jiltv::GpuDecorationPlanner planner{JR_STATICS_SIDE, JR_LUT_ROWS,
                                        JR_MAX_JOBS};
    quint64 generation = 1;
    bool staticFull = false;
    bool framesFull = false;

    ~Atlases()
    {
        this->releaseEngines();
    }

    void releaseEngines()
    {
        for (auto *engine : std::as_const(this->engines))
        {
            if (!engine->ref.deref())
            {
                delete engine;
            }
        }
        this->engines.clear();
    }

    // static content (glyphs, recorded images) is referenced by recordings:
    // dropping it invalidates them through the generation
    void resetStatic()
    {
        this->glyphPacking = jiltv::AtlasPacking(JR_INITIAL_SIDE);
        this->glyphs.clear();
        this->releaseEngines();
        this->imagePacking = jiltv::AtlasPacking(JR_INITIAL_SIDE);
        this->images.clear();
        jr_texture_resize(JR_TEX_GLYPHS, JR_INITIAL_SIDE, JR_INITIAL_SIDE, false);
        jr_texture_resize(JR_TEX_IMAGES, JR_INITIAL_SIDE, JR_INITIAL_SIDE, false);
        ++this->generation;
        this->staticFull = false;
        DebugCount::increase(DebugObject::WgpuAtlasResets);
    }

    void resetFrames()
    {
        this->pages.clear();
        this->frames.clear();
        this->frameSide = JR_INITIAL_SIDE;
        jr_texture_resize(JR_TEX_FRAMES, JR_INITIAL_SIDE, JR_INITIAL_SIDE, false);
        this->framesFull = false;
        DebugCount::increase(DebugObject::WgpuAtlasResets);
    }

    static QImage padded(const QImage &source)
    {
        const QImage image =
            source.format() == QImage::Format_ARGB32_Premultiplied
                ? source
                : source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const int w = image.width();
        const int h = image.height();
        QImage out(w + 2 * IMAGE_PADDING, h + 2 * IMAGE_PADDING,
                   QImage::Format_ARGB32_Premultiplied);
        for (int y = -IMAGE_PADDING; y < h + IMAGE_PADDING; ++y)
        {
            const auto *src = reinterpret_cast<const quint32 *>(
                image.constScanLine(std::clamp(y, 0, h - 1)));
            auto *dst = reinterpret_cast<quint32 *>(
                out.scanLine(y + IMAGE_PADDING));
            for (int x = 0; x < IMAGE_PADDING; ++x)
            {
                dst[x] = src[0];
                dst[w + IMAGE_PADDING + x] = src[w - 1];
            }
            std::memcpy(dst + IMAGE_PADDING, src, size_t(w) * 4);
        }
        return out;
    }

    // shelf insert that doubles the texture (gpu copy) before giving up
    static std::optional<QRect> insertGrowing(jiltv::AtlasPacking &packing,
                                              uint32_t texture, int maxSide,
                                              QSize size)
    {
        while (true)
        {
            if (auto rect = packing.insert(size))
                return rect;
            const int side = packing.side() * 2;
            if (side > maxSide ||
                !jr_texture_resize(texture, uint32_t(side), uint32_t(side),
                                   true))
                return std::nullopt;
            packing.grow(side);
            DebugCount::increase(DebugObject::WgpuAtlasGrowths);
        }
    }

    std::optional<QRect> framePlace(qint64 key, QSize size)
    {
        for (size_t i = 0; i < this->pages.size(); ++i)
        {
            if (auto rect = this->pages[i].packing.insert(size))
                return this->framePlaced(key, i, *rect);
        }
        const int perRow = this->frameSide / FRAME_PAGE;
        if (int(this->pages.size()) >= perRow * perRow)
        {
            auto lru = std::ranges::min_element(this->pages, {},
                                                &FramePage::lastUsed);
            const bool running =
                lru->lastUsed + THRASH_FRAMES >= this->frameNumber;
            if (running && this->frameSide < JR_IMAGE_SIDE &&
                jr_texture_resize(JR_TEX_FRAMES, uint32_t(this->frameSide * 2),
                                  uint32_t(this->frameSide * 2), true))
            {
                this->frameSide *= 2;
                DebugCount::increase(DebugObject::WgpuAtlasGrowths);
            }
            else if (lru->lastUsed < this->frameNumber)
            {
                for (const auto k : lru->keys)
                    this->frames.remove(k);
                lru->keys.clear();
                lru->packing = jiltv::AtlasPacking(FRAME_PAGE);
                DebugCount::increase(DebugObject::WgpuPageEvictions);
                if (auto rect = lru->packing.insert(size))
                    return this->framePlaced(
                        key, size_t(lru - this->pages.begin()), *rect);
                return std::nullopt;
            }
            else
            {
                return std::nullopt;
            }
        }
        // next free page slot, row by row
        const int perRowNow = this->frameSide / FRAME_PAGE;
        QSet<QPoint> used;
        for (const auto &page : this->pages)
            used.insert(page.origin);
        for (int i = 0; i < perRowNow * perRowNow; ++i)
        {
            const QPoint origin((i % perRowNow) * FRAME_PAGE,
                                (i / perRowNow) * FRAME_PAGE);
            if (used.contains(origin))
                continue;
            this->pages.emplace_back().origin = origin;
            if (auto rect = this->pages.back().packing.insert(size))
                return this->framePlaced(key, this->pages.size() - 1, *rect);
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::optional<QRect> framePlaced(qint64 key, size_t page, QRect rect)
    {
        auto &p = this->pages[page];
        p.lastUsed = this->frameNumber;
        p.keys.push_back(key);
        const QRect atlas = rect.translated(p.origin);
        this->frames.insert(
            key, {atlas.adjusted(IMAGE_PADDING, IMAGE_PADDING, -IMAGE_PADDING,
                                 -IMAGE_PADDING),
                  int(page)});
        return atlas;
    }

    std::optional<QRect> image(bool keep, qint64 key,
                               const std::function<QImage()> &pixels)
    {
        if (keep)
        {
            if (const auto it = this->images.constFind(key);
                it != this->images.cend())
                return *it;
        }
        else if (const auto it = this->frames.constFind(key);
                 it != this->frames.cend())
        {
            this->pages[size_t(it->second)].lastUsed = this->frameNumber;
            return it->first;
        }
        const QImage source = pixels();
        if (source.isNull() || source.width() > JR_IMAGE_SIDE / 2 ||
            source.height() > JR_IMAGE_SIDE / 2)
        {
            return std::nullopt;
        }
        const QSize paddedSize =
            source.size() + QSize(2 * IMAGE_PADDING, 2 * IMAGE_PADDING);
        const auto rect =
            keep ? insertGrowing(this->imagePacking, JR_TEX_IMAGES,
                                 JR_IMAGE_SIDE, paddedSize)
                 : this->framePlace(key, paddedSize);
        if (!rect)
        {
            (keep ? this->staticFull : this->framesFull) = true;
            return std::nullopt;
        }
        const QImage up = padded(source);
        jr_upload(keep ? JR_TEX_IMAGES : JR_TEX_FRAMES,
                  uint32_t(rect->x()), uint32_t(rect->y()),
                  uint32_t(up.width()), uint32_t(up.height()),
                  uint32_t(up.bytesPerLine()), up.constBits());
        DebugCount::increase(DebugObject::WgpuUploadBytes,
                             up.width() * up.height() * 4);
        const QRect inner(rect->topLeft() + QPoint(IMAGE_PADDING, IMAGE_PADDING),
                          source.size());
        if (keep)
            this->images.insert(key, inner);
        return inner;
    }

    std::optional<GlyphSlot> glyph(QFontEngine *engine, glyph_t glyph,
                                   const QFixedPoint &sub,
                                   const QTransform &transform)
    {
        const GlyphKey key{engine,
                           glyph,
                           sub.x.value(),
                           sub.y.value(),
                           qint32(qRound(transform.m11() * 4096)),
                           qint32(qRound(transform.m22() * 4096))};
        if (const auto it = this->glyphs.constFind(key);
            it != this->glyphs.cend())
        {
            return *it;
        }
        if (!this->engines.contains(engine))
        {
            engine->ref.ref();
            this->engines.insert(engine);
        }
        GlyphSlot slot;
        if (engine->glyphFormat == QFontEngine::Format_ARGB)
        {
            const QImage bitmap =
                engine->bitmapForGlyph(glyph, sub, transform, QColor());
            const auto metrics = engine->alphaMapBoundingBox(
                glyph, sub, transform, QFontEngine::Format_ARGB);
            slot.offset = QPoint(metrics.x.truncate(), metrics.y.truncate());
            slot.color = true;
            if (!bitmap.isNull())
            {
                const auto key64 = qint64(qHash(key)) | (qint64(1) << 62);
                const auto rect =
                    this->image(true, key64, [&] { return bitmap; });
                if (!rect)
                {
                    return std::nullopt;
                }
                slot.rect = *rect;
            }
            this->glyphs.insert(key, slot);
            return slot;
        }
        // qt's raster engine draws text from the subpixel (rgb) mask:
        // per channel on opaque pixels, averaged on translucent ones
        const QImage mask = engine->alphaRGBMapForGlyph(glyph, sub, transform);
        const auto metrics = engine->alphaMapBoundingBox(
            glyph, sub, transform, QFontEngine::Format_A32);
        const int margin = engine->glyphMargin(QFontEngine::Format_A32);
        slot.offset = QPoint(metrics.x.truncate() - margin,
                             metrics.y.truncate() - margin);
        if (!mask.isNull() && !mask.size().isEmpty())
        {
            const int w = mask.width();
            const int h = mask.height();
            const auto rect = insertGrowing(
                this->glyphPacking, JR_TEX_GLYPHS, JR_GLYPH_SIDE,
                QSize(w + 2 * GLYPH_PADDING, h + 2 * GLYPH_PADDING));
            if (!rect)
            {
                this->staticFull = true;
                return std::nullopt;
            }
            const int stride = (w + 2 * GLYPH_PADDING) * 4;
            std::vector<uint8_t> bytes(size_t(stride) * (h + 2 * GLYPH_PADDING),
                                       0);
            const QImage rgb = mask.format() == QImage::Format_RGB32 ||
                                       mask.format() == QImage::Format_ARGB32
                                   ? mask
                                   : mask.convertToFormat(QImage::Format_RGB32);
            for (int y = 0; y < h; ++y)
            {
                const auto *src =
                    reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
                auto *dst = bytes.data() + size_t(y + GLYPH_PADDING) * stride +
                            GLYPH_PADDING * 4;
                for (int x = 0; x < w; ++x)
                {
                    const int r = qRed(src[x]);
                    const int g = qGreen(src[x]);
                    const int b = qBlue(src[x]);
                    dst[x * 4 + 0] = uint8_t(r);
                    dst[x * 4 + 1] = uint8_t(g);
                    dst[x * 4 + 2] = uint8_t(b);
                    dst[x * 4 + 3] = uint8_t((r + g + b) / 3);
                }
            }
            jr_upload(JR_TEX_GLYPHS, uint32_t(rect->x()), uint32_t(rect->y()),
                      uint32_t(w + 2 * GLYPH_PADDING),
                      uint32_t(h + 2 * GLYPH_PADDING), uint32_t(stride),
                      bytes.data());
            DebugCount::increase(DebugObject::WgpuUploadBytes,
                                 qint64(bytes.size()));
            slot.rect = QRect(rect->topLeft() + QPoint(GLYPH_PADDING, GLYPH_PADDING),
                              QSize(w, h));
        }
        this->glyphs.insert(key, slot);
        return slot;
    }
};

Atlases &atlases()
{
    static Atlases instance;
    return instance;
}

struct FrameData {
    std::vector<JrInstance> instances;
    std::vector<JrBatch> batches;
    std::vector<float> clips;
    QHash<QRect, uint32_t> clipIndex;

    void clear()
    {
        this->instances.clear();
        this->batches.clear();
        this->clips.clear();
        this->clipIndex.clear();
    }

    uint32_t clip(const QRect &rect)
    {
        if (const auto it = this->clipIndex.constFind(rect);
            it != this->clipIndex.cend())
        {
            return *it;
        }
        const auto index = uint32_t(this->clipIndex.size() + 1);
        this->clipIndex.insert(rect, index);
        this->clips.insert(this->clips.end(),
                           {float(rect.left()), float(rect.top()),
                            float(rect.left() + rect.width()),
                            float(rect.top() + rect.height())});
        return index;
    }

    void add(const JrInstance &instance)
    {
        const auto blend = blendOf(instance.meta);
        if (this->batches.empty() || this->batches.back().blend != blend)
        {
            this->batches.push_back(
                {uint32_t(this->instances.size()), 0, blend});
        }
        ++this->batches.back().count;
        this->instances.push_back(instance);
    }
};

struct WgpuRecording final : MessageRecording {
    std::vector<JrInstance> instances;
    QRect bounds;  // device pixels
    quint64 generation = 0;
};

class WgpuEngine final : public QPaintEngine
{
public:
    WgpuEngine(FrameData &frame, bool decorations)
        : QPaintEngine(PrimitiveTransform | PixmapTransform | AlphaBlend |
                       ConstantOpacity | Antialiasing | PainterPaths |
                       BrushStroke | PatternBrush | LinearGradientFill |
                       RadialGradientFill | ConicalGradientFill)
        , frame_(frame)
        , decorations_(decorations)
    {
    }

    bool begin(QPaintDevice *) override
    {
        setActive(true);
        return true;
    }
    bool end() override
    {
        setActive(false);
        return true;
    }
    Type type() const override
    {
        return User;
    }
    void updateState(const QPaintEngineState &changed) override
    {
        if (changed.state() &
            (DirtyClipPath | DirtyClipRegion | DirtyClipEnabled))
        {
            this->clipDirty_ = true;
        }
    }

    void beginRecording(WgpuRecording *recording)
    {
        this->recording_ = recording;
    }
    void endRecording()
    {
        this->recording_ = nullptr;
    }

    void replay(const WgpuRecording &recording, int dy)
    {
        const QRect bounds = recording.bounds.translated(0, dy);
        this->updateClip();
        std::vector<QRect> areas;
        if (this->clipping_)
        {
            for (const auto &rect : this->clipRects_)
            {
                const auto area = rect & bounds;
                if (!area.isEmpty())
                    areas.push_back(area);
            }
        }
        else
        {
            areas.push_back(bounds);
        }
        for (const auto &area : areas)
        {
            const auto clip = this->frame_.clip(area);
            for (auto instance : recording.instances)
            {
                instance.rect[1] += float(dy);
                instance.rect[3] += float(dy);
                if (instance.rect[3] <= float(area.top()) ||
                    instance.rect[1] >= float(area.bottom() + 1))
                    continue;
                instance.meta = (instance.meta & 0xFF) | (clip << 8);
                this->frame_.add(instance);
            }
        }
    }

    void drawRects(const QRectF *rects, int count) override
    {
        const auto brush = state->brush();
        const auto pen = state->pen();
        const auto transform = state->transform();
        const bool solid = brush.style() == Qt::SolidPattern;
        if (transform.type() <= QTransform::TxScale &&
            (solid || brush.style() == Qt::NoBrush) &&
            pen.style() == Qt::NoPen)
        {
            if (!solid)
                return;
            const auto color = premultiplied(brush.color(), state->opacity());
            for (int i = 0; i < count; ++i)
            {
                this->solidRect(transform.mapRect(rects[i]), color);
            }
            return;
        }
        for (int i = 0; i < count; ++i)
        {
            QPainterPath path;
            path.addRect(rects[i]);
            this->drawPath(path);
        }
    }

    void drawLines(const QLineF *lines, int count) override
    {
        const auto pen = state->pen();
        const auto transform = state->transform();
        for (int i = 0; i < count; ++i)
        {
            const auto &line = lines[i];
            const bool axis = line.x1() == line.x2() || line.y1() == line.y2();
            if (axis && pen.style() == Qt::SolidLine &&
                pen.brush().style() == Qt::SolidPattern &&
                transform.type() <= QTransform::TxScale &&
                pen.capStyle() != Qt::RoundCap)
            {
                const qreal width = pen.widthF() <= 0 ? 1 : pen.widthF();
                const auto a = transform.map(line.p1());
                const auto b = transform.map(line.p2());
                const qreal w = pen.isCosmetic() ? width
                                                 : width * transform.m11();
                QRectF rect;
                if (line.y1() == line.y2())
                {
                    const qreal extend =
                        pen.capStyle() == Qt::SquareCap ? w / 2 : 0;
                    rect = QRectF(QPointF(std::min(a.x(), b.x()) - extend,
                                          a.y() - w / 2),
                                  QPointF(std::max(a.x(), b.x()) + extend +
                                              (pen.capStyle() ==
                                                       Qt::FlatCap
                                                   ? 0
                                                   : 0),
                                          a.y() + w / 2));
                }
                else
                {
                    const qreal extend =
                        pen.capStyle() == Qt::SquareCap ? w / 2 : 0;
                    rect = QRectF(QPointF(a.x() - w / 2,
                                          std::min(a.y(), b.y()) - extend),
                                  QPointF(a.x() + w / 2,
                                          std::max(a.y(), b.y()) + extend));
                }
                this->solidRect(rect, premultiplied(pen.color(),
                                                    state->opacity()));
                continue;
            }
            QPainterPath path(line.p1());
            path.lineTo(line.p2());
            this->drawPath(path);
        }
    }

    void drawPolygon(const QPointF *points, int count,
                     PolygonDrawMode mode) override
    {
        QPainterPath path;
        path.addPolygon(QPolygonF(QList<QPointF>(points, points + count)));
        if (mode != PolylineMode)
            path.closeSubpath();
        path.setFillRule(mode == WindingMode ? Qt::WindingFill
                                             : Qt::OddEvenFill);
        if (mode == PolylineMode)
        {
            const auto brush = state->brush();
            this->rasterized(path, state->pen(), QBrush());
            return;
        }
        this->drawPath(path);
    }

    void drawPath(const QPainterPath &path) override
    {
        this->rasterized(path, state->pen(), state->brush());
    }

    void drawPixmap(const QRectF &destination, const QPixmap &pixmap,
                    const QRectF &source) override
    {
        if (pixmap.isNull())
            return;
        if (this->recording_ == nullptr && this->decorations_)
        {
            if (auto frame = jiltv::gpuFrameFor(pixmap.cacheKey()))
            {
                if (this->decoration(destination, frame))
                    return;
                this->image(destination, jiltv::emulateGpuFrame(*frame),
                            source, pixmap.cacheKey() ^ (qint64(1) << 61),
                            true);
                return;
            }
        }
        this->image(destination, pixmap.cacheKey(), source,
                    [&] { return pixmap.toImage(); }, pixmap.size());
    }

    void drawImage(const QRectF &destination, const QImage &pixels,
                   const QRectF &source, Qt::ImageConversionFlags) override
    {
        if (pixels.isNull())
            return;
        this->image(destination, pixels.cacheKey(), source,
                    [&] { return pixels; }, pixels.size());
    }

    void drawTextItem(const QPointF &position, const QTextItem &item) override
    {
        const auto &ti = static_cast<const QTextItemInt &>(item);
        if (ti.glyphs.numGlyphs == 0 || ti.fontEngine == nullptr)
            return;
        const auto transform = state->transform();
        const auto pen = state->pen();
        if (transform.type() > QTransform::TxScale ||
            pen.brush().style() != Qt::SolidPattern ||
            !ti.fontEngine->supportsTransformation(transform))
        {
            QPainterPath path;
            path.addText(position, ti.font(), ti.text());
            this->rasterized(path, Qt::NoPen, pen.brush());
            return;
        }
        const auto color = premultiplied(pen.color(), state->opacity());
        QVarLengthArray<QFixedPoint> positions;
        QVarLengthArray<glyph_t> glyphs;
        const QTransform matrix =
            QTransform::fromTranslate(position.x(), position.y()) * transform;
        ti.fontEngine->getGlyphPositions(ti.glyphs, matrix, ti.flags, glyphs,
                                         positions);
        QTransform scale(transform.m11(), 0, 0, transform.m22(), 0, 0);
        auto *multi = ti.fontEngine->type() == QFontEngine::Multi
                          ? static_cast<QFontEngineMulti *>(ti.fontEngine)
                          : nullptr;
        for (qsizetype i = 0; i < glyphs.size(); ++i)
        {
            QFontEngine *engine = ti.fontEngine;
            glyph_t glyph = glyphs[i];
            if (multi != nullptr)
            {
                const int which = int(glyph >> 24);
                multi->ensureEngineAt(which);
                engine = multi->engine(which);
                glyph &= 0x00ffffff;
            }
            if (engine == nullptr)
                continue;
            const QFixedPoint sub = engine->subPixelPositionFor(positions[i]);
            const auto slot = atlases().glyph(engine, glyph, sub, scale);
            if (!slot || slot->rect.isEmpty())
                continue;
            const int x = positions[i].x.floor().toInt() + slot->offset.x();
            const int y = positions[i].y.round().toInt() + slot->offset.y();
            JrInstance instance{};
            instance.rect[0] = float(x);
            instance.rect[1] = float(y);
            instance.rect[2] = float(x + slot->rect.width());
            instance.rect[3] = float(y + slot->rect.height());
            instance.uv[0] = uint16_t(slot->rect.left());
            instance.uv[1] = uint16_t(slot->rect.top());
            instance.uv[2] = uint16_t(slot->rect.left() + slot->rect.width());
            instance.uv[3] = uint16_t(slot->rect.top() + slot->rect.height());
            if (slot->color)
            {
                const auto a = uint8_t(qBound(
                    0, qRound(state->opacity() * 255), 255));
                std::memcpy(instance.color, std::array<uint8_t, 4>{a, a, a, a}.data(), 4);
                this->emit(instance, JR_KIND_IMAGE | NEAREST_BIT);
            }
            else
            {
                std::memcpy(instance.color, color.data(), 4);
                this->emit(instance, JR_KIND_GLYPH);
            }
        }
    }

    bool overflowed() const
    {
        return atlases().staticFull || atlases().framesFull;
    }

private:
    bool keep() const
    {
        return this->recording_ != nullptr;
    }

    uint32_t blend() const
    {
        const auto mode = state->compositionMode();
        if (mode == QPainter::CompositionMode_DestinationOut ||
            mode == QPainter::CompositionMode_Clear)
            return JR_BLEND_DESTINATION_OUT;
        if (mode != QPainter::CompositionMode_SourceOver)
            DebugCount::increase(DebugObject::WgpuUnsupportedDraws);
        return JR_BLEND_SOURCE_OVER;
    }

    void updateClip()
    {
        if (!this->clipDirty_)
            return;
        this->clipDirty_ = false;
        this->clipRects_.clear();
        this->clipping_ = painter()->hasClipping();
        if (this->clipping_)
        {
            const auto toDevice = state->transform();
            for (const auto &rect : painter()->clipRegion())
            {
                this->clipRects_.push_back(
                    toDevice.mapRect(QRectF(rect)).toAlignedRect());
            }
        }
    }

    void emit(JrInstance instance, uint32_t kind)
    {
        uint32_t blend = this->blend();
        if (state->compositionMode() == QPainter::CompositionMode_Clear)
        {
            instance.color[0] = instance.color[1] = instance.color[2] = 0;
            instance.color[3] = 255;
        }
        if (this->recording_ != nullptr)
        {
            instance.meta = metaOf(kind, blend);
            this->recording_->instances.push_back(instance);
            return;
        }
        this->updateClip();
        if (!this->clipping_)
        {
            instance.meta = metaOf(kind, blend);
            this->frame_.add(instance);
            return;
        }
        const QRectF box(QPointF(instance.rect[0], instance.rect[1]),
                         QPointF(instance.rect[2], instance.rect[3]));
        for (const auto &rect : this->clipRects_)
        {
            if (!QRectF(rect).intersects(box))
                continue;
            const bool inside = QRectF(rect).contains(box);
            instance.meta =
                metaOf(kind, blend, inside ? 0 : this->frame_.clip(rect));
            this->frame_.add(instance);
            if (inside)
                break;
        }
    }

    void solidRect(const QRectF &device, const std::array<uint8_t, 4> &color)
    {
        if (color[3] == 0 &&
            state->compositionMode() != QPainter::CompositionMode_Clear)
            return;
        const int x0 = qRound(device.left());
        const int y0 = qRound(device.top());
        const int x1 = qRound(device.right());
        const int y1 = qRound(device.bottom());
        if (x1 <= x0 || y1 <= y0)
            return;
        JrInstance instance{};
        instance.rect[0] = float(x0);
        instance.rect[1] = float(y0);
        instance.rect[2] = float(x1);
        instance.rect[3] = float(y1);
        std::memcpy(instance.color, color.data(), 4);
        this->emit(instance, JR_KIND_SOLID);
    }

    void image(const QRectF &destination, qint64 key, const QRectF &source,
               const std::function<QImage()> &pixels, QSize size)
    {
        const auto transform = state->transform();
        if (transform.type() > QTransform::TxScale)
        {
            QPainterPath path;
            path.addRect(destination);
            QImage image = pixels();
            QBrush brush(image);
            brush.setTransform(QTransform::fromTranslate(destination.x(),
                                                         destination.y())
                                   .scale(destination.width() / source.width(),
                                          destination.height() /
                                              source.height()));
            this->rasterized(path, Qt::NoPen, brush);
            return;
        }
        const bool keep = this->keep() ||
                          size.width() + 2 * IMAGE_PADDING > FRAME_PAGE ||
                          size.height() + 2 * IMAGE_PADDING > FRAME_PAGE;
        auto slot = atlases().image(keep, key, pixels);
        if (!slot)
        {
            DebugCount::increase(DebugObject::WgpuAtlasMisses);
            return;
        }
        const QRectF src = source.isNull() ? QRectF(QPointF(), size) : source;
        QRectF device = transform.mapRect(destination);
        const bool oneToOne = std::abs(device.width() - src.width()) < 0.01 &&
                              std::abs(device.height() - src.height()) < 0.01;
        if (oneToOne)
        {
            device.moveTopLeft(
                QPointF(qRound(device.left()), qRound(device.top())));
            device.setSize(src.size());
        }
        JrInstance instance{};
        instance.rect[0] = float(device.left());
        instance.rect[1] = float(device.top());
        instance.rect[2] = float(device.right());
        instance.rect[3] = float(device.bottom());
        instance.uv[0] = uint16_t(slot->left() + qRound(src.left()));
        instance.uv[1] = uint16_t(slot->top() + qRound(src.top()));
        instance.uv[2] = uint16_t(slot->left() + qRound(src.right()));
        instance.uv[3] = uint16_t(slot->top() + qRound(src.bottom()));
        const auto a =
            uint8_t(qBound(0, qRound(state->opacity() * 255), 255));
        instance.color[0] = instance.color[1] = instance.color[2] =
            instance.color[3] = a;
        uint32_t kind = keep ? JR_KIND_IMAGE : JR_KIND_FRAME;
        const bool smooth = (state->renderHints() &
                             QPainter::SmoothPixmapTransform) != 0;
        if (oneToOne || !smooth)
            kind |= NEAREST_BIT;
        this->emit(instance, kind);
    }

    void image(const QRectF &destination, const QImage &pixels,
               const QRectF &source, qint64 key, bool)
    {
        this->image(destination, key, source, [&] { return pixels; },
                    pixels.size());
    }

    bool decoration(const QRectF &destination,
                    const std::shared_ptr<const jiltv::GpuFrame> &frame)
    {
        const auto transform = state->transform();
        if (transform.type() > QTransform::TxScale)
            return false;
        const auto job = atlases().planner.add(frame);
        if (!job)
        {
            DebugCount::increase(DebugObject::JiltvGpuDecorationFallbacks);
            return false;
        }
        const auto crop = frame->name->crop;
        const QRectF device = transform.mapRect(destination);
        const int x = qRound(device.left());
        const int y = qRound(device.top());
        JrInstance instance{};
        instance.rect[0] = float(x);
        instance.rect[1] = float(y);
        instance.rect[2] = float(x + crop.width());
        instance.rect[3] = float(y + crop.height());
        instance.uv[0] = uint16_t(*job);
        const auto a =
            uint8_t(qBound(0, qRound(state->opacity() * 255), 255));
        instance.color[0] = instance.color[1] = instance.color[2] =
            instance.color[3] = a;
        this->emit(instance, JR_KIND_DECORATION);
        DebugCount::increase(DebugObject::JiltvGpuDecorations);
        return true;
    }

    void rasterized(const QPainterPath &path, const QPen &pen,
                    const QBrush &brush)
    {
        if (path.isEmpty() ||
            (pen.style() == Qt::NoPen && brush.style() == Qt::NoBrush))
            return;
        const auto transform = state->transform();
        QRectF bounds = transform.map(path).boundingRect();
        if (pen.style() != Qt::NoPen)
        {
            const qreal w = (pen.widthF() <= 0 ? 1 : pen.widthF()) *
                            (pen.isCosmetic() ? 1 : std::max(
                                                        std::abs(transform.m11()),
                                                        std::abs(transform.m22())));
            bounds.adjust(-w - 1, -w - 1, w + 1, w + 1);
        }
        const QRect area = bounds.toAlignedRect();
        if (area.isEmpty() || area.width() > JR_IMAGE_SIDE / 2 ||
            area.height() > JR_IMAGE_SIDE / 2)
            return;
        QByteArray identity;
        {
            QDataStream stream(&identity, QIODevice::WriteOnly);
            const QTransform local =
                transform * QTransform::fromTranslate(-area.x(), -area.y());
            stream << path << pen << brush << local
                   << int(state->renderHints());
        }
        const qint64 key = qint64(qHash(identity)) | (qint64(1) << 60);
        const auto make = [&] {
            QImage image(area.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter p(&image);
            p.setRenderHints(state->renderHints());
            p.translate(-area.x(), -area.y());
            p.setTransform(transform, true);
            p.setPen(pen);
            p.setBrush(brush);
            p.setBrushOrigin(state->brushOrigin());
            p.drawPath(path);
            DebugCount::increase(DebugObject::WgpuRasterizedShapes);
            return image;
        };
        const bool keep = this->keep() ||
                          area.width() + 2 * IMAGE_PADDING > FRAME_PAGE ||
                          area.height() + 2 * IMAGE_PADDING > FRAME_PAGE;
        const auto slot = atlases().image(keep, key, make);
        if (!slot)
            return;
        JrInstance instance{};
        instance.rect[0] = float(area.left());
        instance.rect[1] = float(area.top());
        instance.rect[2] = float(area.left() + area.width());
        instance.rect[3] = float(area.top() + area.height());
        instance.uv[0] = uint16_t(slot->left());
        instance.uv[1] = uint16_t(slot->top());
        instance.uv[2] = uint16_t(slot->left() + slot->width());
        instance.uv[3] = uint16_t(slot->top() + slot->height());
        const auto a =
            uint8_t(qBound(0, qRound(state->opacity() * 255), 255));
        instance.color[0] = instance.color[1] = instance.color[2] =
            instance.color[3] = a;
        this->emit(instance,
                   (keep ? JR_KIND_IMAGE : JR_KIND_FRAME) | NEAREST_BIT);
    }

    FrameData &frame_;
    bool decorations_;
    WgpuRecording *recording_ = nullptr;
    bool clipDirty_ = true;
    bool clipping_ = false;
    std::vector<QRect> clipRects_;
};

class WgpuDevice final : public QPaintDevice,
                         public jiltv::GpuDecorationDevice,
                         public MessagePaintRecorder
{
public:
    WgpuDevice(QSize size, qreal dpr, FrameData &frame)
        : size_(size)
        , dpr_(dpr)
        , engine_(frame, jiltv::gpuDecorationsEnabled())
    {
    }

    bool acceptsGpuDecorations() const override
    {
        return jiltv::gpuDecorationsEnabled();
    }
    QPaintEngine *paintEngine() const override
    {
        return const_cast<WgpuEngine *>(&engine_);
    }

    bool replay(const MessageRecording *recording, int y) override
    {
        const auto *rec = static_cast<const WgpuRecording *>(recording);
        if (rec == nullptr || rec->generation != atlases().generation)
            return false;
        const int top = int(std::lround(y * dpr_));
        engine_.replay(*rec, top - rec->bounds.top());
        DebugCount::increase(DebugObject::WgpuReplays);
        return true;
    }

    std::unique_ptr<MessageRecording> record(
        const QRectF &bounds, const std::function<void()> &paint) override
    {
        auto rec = std::make_unique<WgpuRecording>();
        rec->generation = atlases().generation;
        const int top = int(std::lround(bounds.top() * dpr_));
        rec->bounds = QRect(QPoint(0, top),
                            QSize(int(std::lround(bounds.width() * dpr_)),
                                  int(std::lround(bounds.height() * dpr_))));
        engine_.beginRecording(rec.get());
        paint();
        engine_.endRecording();
        rec->instances.shrink_to_fit();
        engine_.replay(*rec, 0);
        DebugCount::increase(DebugObject::WgpuRecords);
        return rec;
    }

protected:
    int metric(PaintDeviceMetric m) const override
    {
        switch (m)
        {
            case PdmWidth:
                return size_.width();
            case PdmHeight:
                return size_.height();
            case PdmWidthMM:
                return qRound(size_.width() * 25.4 / 96);
            case PdmHeightMM:
                return qRound(size_.height() * 25.4 / 96);
            case PdmDpiX:
            case PdmDpiY:
            case PdmPhysicalDpiX:
            case PdmPhysicalDpiY:
                return 96;
            case PdmDepth:
                return 32;
            case PdmNumColors:
                return 0;
            case PdmDevicePixelRatio:
                return qRound(dpr_);
            case PdmDevicePixelRatioScaled:
                return qRound(dpr_ * devicePixelRatioFScale());
            case PdmDevicePixelRatioF_EncodedA:
            case PdmDevicePixelRatioF_EncodedB:
                return encodeMetricF(m, dpr_);
        }
        return 0;
    }

private:
    QSize size_;
    qreal dpr_;
    WgpuEngine engine_;
};

// records one frame; retries once after an atlas overflow (the atlases are
// reset at the start of the retry and every recording is made again)
void recordFrame(FrameData &frame, QSize size, qreal dpr,
                 const std::function<void(QPainter &)> &draw)
{
    auto &a = atlases();
    ++a.frameNumber;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        if (a.staticFull)
            a.resetStatic();
        if (a.framesFull)
            a.resetFrames();
        a.planner.begin();
        frame.clear();
        {
            WgpuDevice device(size, dpr, frame);
            QPainter painter(&device);
            draw(painter);
        }
        if (!a.staticFull && !a.framesFull)
            break;
    }
    for (const auto &[at, image] : a.planner.takeStaticUploads())
    {
        jr_upload(JR_TEX_STATICS, uint32_t(at.x()), uint32_t(at.y()),
                  uint32_t(image.width()), uint32_t(image.height()),
                  uint32_t(image.bytesPerLine()), image.constBits());
    }
    for (const auto &[at, image] : a.planner.takeLutUploads())
    {
        jr_upload(JR_TEX_LUTS, uint32_t(at.x()), uint32_t(at.y()),
                  uint32_t(image.width()), uint32_t(image.height()),
                  uint32_t(image.bytesPerLine()), image.constBits());
    }
    if (!a.planner.jobs().empty())
    {
        std::vector<float> params;
        a.planner.writeParams(params);
        jr_decoration_params(params.data(), uint32_t(params.size()));
    }
}

}  // namespace

struct WgpuChatSurface::Private {
    std::function<void(QPainter &)> draw;
    std::function<void()> failed;
    JrSurface *surface = nullptr;
    FrameData frame;
    QSize pixels;
    bool broken = false;
    bool pending = false;
};

WgpuChatSurface *WgpuChatSurface::create(QWidget *parent,
                                         std::function<void(QPainter &)> draw,
                                         std::function<void()> failed)
{
    JrInfo info{};
    if (!jr_available(&info))
    {
        qWarning() << "jiltv-render: no usable GPU adapter";
        return nullptr;
    }
    const auto platform = QGuiApplication::platformName();
    if (platform != QStringLiteral("windows") &&
        platform != QStringLiteral("cocoa") &&
        platform != QStringLiteral("xcb"))
    {
        qWarning() << "jiltv-render: unsupported platform" << platform;
        return nullptr;
    }
    qInfo().noquote() << "jiltv-render:" << info.adapter_name << "backend"
                      << info.backend;
    return new WgpuChatSurface(parent, std::move(draw), std::move(failed));
}

WgpuChatSurface::WgpuChatSurface(QWidget *parent,
                                 std::function<void(QPainter &)> draw,
                                 std::function<void()> failed)
    : QWidget(parent)
    , d_(std::make_unique<Private>())
{
    d_->draw = std::move(draw);
    d_->failed = std::move(failed);
    this->setObjectName(QStringLiteral("wgpuChatSurface"));
    this->setAttribute(Qt::WA_DontCreateNativeAncestors);
    this->setAttribute(Qt::WA_NativeWindow);
    // not opaque to qt: the chat view below keeps receiving paint events,
    // which request frames here
    this->setAttribute(Qt::WA_PaintOnScreen);
    this->setAttribute(Qt::WA_TransparentForMouseEvents);
    this->setFocusPolicy(Qt::NoFocus);
    this->setGeometry(parent->rect());
    // siblings painted over the chat (scrollbar, overlays) need their own
    // native windows to stay above the surface
    for (auto *child : parent->findChildren<QWidget *>(
             Qt::FindDirectChildrenOnly))
    {
        if (child != this && !child->isWindow())
        {
            child->setAttribute(Qt::WA_DontCreateNativeAncestors);
            child->setAttribute(Qt::WA_NativeWindow);
            child->raise();
        }
    }
    parent->installEventFilter(this);
    this->lower();
}

WgpuChatSurface::~WgpuChatSurface()
{
    if (d_->surface != nullptr)
    {
        jr_surface_destroy(d_->surface);
    }
}

QPaintEngine *WgpuChatSurface::paintEngine() const
{
    return nullptr;
}

bool WgpuChatSurface::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == this->parentWidget() &&
        event->type() == QEvent::ChildPolished)
    {
        auto *child = qobject_cast<QWidget *>(
            static_cast<QChildEvent *>(event)->child());
        if (child != nullptr && child != this && !child->isWindow() &&
            !child->testAttribute(Qt::WA_NativeWindow))
        {
            child->setAttribute(Qt::WA_DontCreateNativeAncestors);
            child->setAttribute(Qt::WA_NativeWindow);
            child->raise();
        }
    }
    return false;
}

void WgpuChatSurface::requestFrame()
{
    DebugCount::increase(DebugObject::WgpuFrameRequests);
    if (!this->isVisible() || d_->pending)
        return;
    // one frame per event loop pass, outside qt's widget painting: the
    // native window presents through its own swapchain
    d_->pending = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            d_->pending = false;
            if (this->isVisible())
                this->render();
        },
        Qt::QueuedConnection);
}

bool WgpuChatSurface::ensureSurface()
{
    if (d_->surface != nullptr)
        return true;
    if (d_->broken)
        return false;
    const auto id = this->winId();
    if (auto *window = this->windowHandle())
    {
        window->setFlag(Qt::WindowTransparentForInput, true);
    }
    const auto dpr = this->devicePixelRatioF();
    d_->pixels = (QSizeF(this->size()) * dpr).toSize();
    const auto platform = QGuiApplication::platformName();
    void *display = nullptr;
    uint32_t kind = JR_WINDOW_WIN32;
    if (platform == QStringLiteral("cocoa"))
    {
        kind = JR_WINDOW_APPKIT;
    }
    else if (platform == QStringLiteral("xcb"))
    {
        kind = JR_WINDOW_XLIB;
#if QT_CONFIG(xcb)
        if (auto *x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
        {
            display = x11->display();
        }
#endif
    }
    d_->surface = jr_surface_create(
        kind, reinterpret_cast<void *>(id), display,
        uint32_t(std::max(1, d_->pixels.width())),
        uint32_t(std::max(1, d_->pixels.height())));
    if (d_->surface == nullptr)
    {
        d_->broken = true;
        if (d_->failed)
            d_->failed();
        return false;
    }
    return true;
}

void WgpuChatSurface::render()
{
    if (!this->ensureSurface())
        return;
    QElapsedTimer timer;
    timer.start();
    const auto dpr = this->devicePixelRatioF();
    const QSize pixels = (QSizeF(this->size()) * dpr).toSize();
    if (pixels != d_->pixels)
    {
        d_->pixels = pixels;
        jr_surface_resize(d_->surface, uint32_t(std::max(1, pixels.width())),
                          uint32_t(std::max(1, pixels.height())));
    }
    recordFrame(d_->frame, this->size(), dpr, d_->draw);
    DebugCount::increase(DebugObject::WgpuRecordUs, timer.nsecsElapsed() / 1000);
    QElapsedTimer present;
    present.start();
    const float clear[4] = {0, 0, 0, 1};
    const auto result = jr_surface_render(
        d_->surface, d_->frame.instances.data(),
        uint32_t(d_->frame.instances.size()), d_->frame.batches.data(),
        uint32_t(d_->frame.batches.size()), d_->frame.clips.data(),
        uint32_t(d_->frame.clips.size() / 4), clear);
    DebugCount::increase(DebugObject::WgpuPresentUs, present.nsecsElapsed() / 1000);
    if (result == 1)
        DebugCount::increase(DebugObject::WgpuSkippedFrames);
    DebugCount::increase(DebugObject::ChatSurfacePaints);
    DebugCount::increase(DebugObject::ChatSurfacePaintUs,
                         timer.nsecsElapsed() / 1000);
    DebugCount::increase(DebugObject::WgpuInstances,
                         qint64(d_->frame.instances.size()));
    if (result < 0)
    {
        d_->broken = true;
        qWarning() << "jiltv-render: rendering failed; using raster";
        if (d_->failed)
            d_->failed();
    }
}

void WgpuChatSurface::paintEvent(QPaintEvent * /*event*/)
{
    this->requestFrame();
}

void WgpuChatSurface::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    this->requestFrame();
}

void WgpuChatSurface::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    this->requestFrame();
}

QImage WgpuChatSurface::renderOffscreen(
    QSize logicalSize, qreal dpr, const std::function<void(QPainter &)> &draw)
{
    if (!jr_available(nullptr))
        return {};
    FrameData frame;
    recordFrame(frame, logicalSize, dpr, draw);
    const QSize pixels = (QSizeF(logicalSize) * dpr).toSize();
    QImage out(pixels, QImage::Format_ARGB32_Premultiplied);
    const float clear[4] = {0, 0, 0, 0};
    if (!jr_render_offscreen(uint32_t(pixels.width()), uint32_t(pixels.height()),
                             frame.instances.data(),
                             uint32_t(frame.instances.size()),
                             frame.batches.data(), uint32_t(frame.batches.size()),
                             frame.clips.data(), uint32_t(frame.clips.size() / 4),
                             clear, out.bits()))
    {
        return {};
    }
    return out;
}

}  // namespace chatterino
