// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/jiltv/JiltvGpuPaint.hpp"

#include "widgets/helper/JiltvAtlasPacking.hpp"

#include <QHash>
#include <QLinearGradient>
#include <QPainter>

#include <cmath>
#include <numbers>

namespace chatterino::jiltv {

namespace {

struct Registered {
    std::shared_ptr<const GpuFrame> frame;
    uint64_t generation = 0;
};

QHash<qint64, Registered> &registry()
{
    static QHash<qint64, Registered> frames;
    return frames;
}

uint64_t &generation()
{
    static uint64_t value = 0;
    return value;
}

int div255(int x)
{
    return (x + (x >> 8) + 0x80) >> 8;
}

struct Px {
    int r = 0;
    int g = 0;
    int b = 0;
    int a = 0;
};

Px px(QRgb c)
{
    return {qRed(c), qGreen(c), qBlue(c), qAlpha(c)};
}

Px byteMul(Px c, int a)
{
    return {div255(c.r * a), div255(c.g * a), div255(c.b * a), div255(c.a * a)};
}

Px sourceOver(Px s, Px d)
{
    const auto under = byteMul(d, 255 - s.a);
    return {s.r + under.r, s.g + under.g, s.b + under.b, s.a + under.a};
}

int multiplyOp(int d, int s, int da, int sa)
{
    return div255(s * d + s * (255 - da) + d * (255 - sa));
}

int screenOp(int d, int s)
{
    return 255 - div255((255 - d) * (255 - s));
}

Px blend(GpuBlend mode, Px s, Px d)
{
    switch (mode)
    {
        case GpuBlend::Multiply:
            return {multiplyOp(d.r, s.r, d.a, s.a),
                    multiplyOp(d.g, s.g, d.a, s.a),
                    multiplyOp(d.b, s.b, d.a, s.a),
                    255 - div255((255 - s.a) * (255 - d.a))};
        case GpuBlend::Screen:
            return {screenOp(d.r, s.r), screenOp(d.g, s.g), screenOp(d.b, s.b),
                    screenOp(d.a, s.a)};
        case GpuBlend::SourceOver:
        default:
            return sourceOver(s, d);
    }
}

int clampIndex(int ipos, int spread)
{
    if (ipos >= 0 && ipos < GPU_LUT_SIZE)
        return ipos;
    if (spread == 1)
        return ipos & (GPU_LUT_SIZE - 1);
    if (spread == 2)
    {
        const int m = ipos & (2 * GPU_LUT_SIZE - 1);
        return m >= GPU_LUT_SIZE ? 2 * GPU_LUT_SIZE - 1 - m : m;
    }
    return ipos < 0 ? 0 : GPU_LUT_SIZE - 1;
}

int floatIndex(double pos)
{
    return static_cast<int>(pos * (GPU_LUT_SIZE - 1) + 0.5);
}

Px fetch(const QImage &img, int x, int y)
{
    return px(reinterpret_cast<const QRgb *>(img.constScanLine(y))[x]);
}

Px layerColor(const GpuName &name, const GpuLayer &l, int x, int y)
{
    int ipos = 0;
    switch (l.kind)
    {
        case GpuKind::Still:
            return fetch(name.stills[l.still], x, y);
        case GpuKind::Solid:
            return px(l.solid);
        case GpuKind::Linear:
            ipos = (l.rows[y] + x * l.inc + 128) >> 8;
            break;
        case GpuKind::Radial: {
            const double gx = ((x + 0.5) - l.geometry[2]) / l.geometry[0];
            const double gy = ((y + 0.5) - l.geometry[3]) / l.geometry[1];
            const double d = std::sqrt(gx * gx + gy * gy);
            ipos = floatIndex((d - l.geometry[5]) /
                              (l.geometry[4] - l.geometry[5]));
            break;
        }
        case GpuKind::Conic: {
            const double angle = std::atan2((y + 0.5) - l.geometry[1],
                                            (x + 0.5) - l.geometry[0]) +
                                 l.geometry[2];
            ipos = floatIndex(1 - angle * (0.5 / std::numbers::pi));
            break;
        }
    }
    return fetch(name.luts, clampIndex(ipos, l.spread), l.lut);
}

}  // namespace

qsizetype GpuName::bytes() const
{
    qsizetype total = outside.sizeInBytes() + under.sizeInBytes() +
                      stillBase.sizeInBytes() + mask.sizeInBytes() +
                      luts.sizeInBytes() +
                      qsizetype{placeholder.width()} * placeholder.height() * 4;
    for (const auto &still : stills)
        total += still.sizeInBytes();
    return total;
}

bool gpuDecorationsEnabled()
{
    static const bool enabled =
        !qEnvironmentVariableIsSet("JILCHAT_DISABLE_JILTV_GPU_DECORATIONS");
    return enabled;
}

void setGpuFrame(qint64 placeholderKey, std::shared_ptr<const GpuFrame> frame)
{
    auto &frames = registry();
    const auto now = ++generation();
    frames.insert(placeholderKey, {std::move(frame), now});
    // drop names that left the chat
    if (now % 512 == 0)
    {
        frames.removeIf([now](const auto &it) {
            return it.value().generation + 8192 < now;
        });
    }
}

std::shared_ptr<const GpuFrame> gpuFrameFor(qint64 placeholderKey)
{
    const auto &frames = registry();
    const auto it = frames.constFind(placeholderKey);
    return it == frames.cend() ? nullptr : it->frame;
}

QImage gradientTable(const QGradient &gradient)
{
    // qt's fixed-point linear fetch over 1024 px: pixel x shows entry (255 * (x + 1)) >> 8
    QLinearGradient readout(0, 0, GPU_LUT_SIZE, 0);
    readout.setStops(gradient.stops());
    readout.setInterpolationMode(gradient.interpolationMode());
    QImage strip(GPU_LUT_SIZE + 4, 1, QImage::Format_ARGB32_Premultiplied);
    strip.fill(Qt::transparent);
    {
        QPainter p(&strip);
        p.fillRect(strip.rect(), QBrush(readout));
    }
    QImage table(GPU_LUT_SIZE, 1, QImage::Format_ARGB32_Premultiplied);
    const auto *from = reinterpret_cast<const QRgb *>(strip.constScanLine(0));
    auto *to = reinterpret_cast<QRgb *>(table.scanLine(0));
    for (int x = 0; x < strip.width(); ++x)
    {
        const int entry = (255 * (x + 1)) >> 8;
        if (entry < GPU_LUT_SIZE)
            to[entry] = from[x];
    }
    return table;
}

bool smoothTable(const QImage &table, int row, bool wraps)
{
    const auto *line = reinterpret_cast<const QRgb *>(table.constScanLine(row));
    const auto close = [](QRgb a, QRgb b) {
        return std::abs(qRed(a) - qRed(b)) <= GPU_SMOOTH_DELTA &&
               std::abs(qGreen(a) - qGreen(b)) <= GPU_SMOOTH_DELTA &&
               std::abs(qBlue(a) - qBlue(b)) <= GPU_SMOOTH_DELTA &&
               std::abs(qAlpha(a) - qAlpha(b)) <= GPU_SMOOTH_DELTA;
    };
    for (int i = 1; i < GPU_LUT_SIZE; ++i)
        if (!close(line[i - 1], line[i]))
            return false;
    return !wraps || close(line[0], line[GPU_LUT_SIZE - 1]);
}

QImage emulateGpuFrame(const GpuFrame &frame)
{
    const auto &name = *frame.name;
    QImage out(name.crop, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < name.crop.height(); ++y)
    {
        auto *line = reinterpret_cast<QRgb *>(out.scanLine(y));
        for (int x = 0; x < name.crop.width(); ++x)
        {
            const int fx = x - name.fill.x();
            const int fy = y - name.fill.y();
            const bool inFill = fx >= 0 && fy >= 0 &&
                                fx < name.fillSize.width() &&
                                fy < name.fillSize.height();
            const int coverage = inFill ? fetch(name.mask, fx, fy).a : 0;
            if (coverage == 0)
            {
                line[x] = reinterpret_cast<const QRgb *>(
                    name.outside.constScanLine(y))[x];
                continue;
            }
            auto acc = fetch(name.stillBase, fx, fy);
            for (const auto &l : frame.layers)
            {
                auto src = layerColor(name, l, fx, fy);
                if (l.kind != GpuKind::Still)
                {
                    if (l.alpha != 255)
                        src = byteMul(src, l.alpha);
                    src = byteMul(src, coverage);
                }
                acc = blend(l.blend, src, acc);
            }
            const auto c = sourceOver(acc, fetch(name.under, x, y));
            line[x] = qRgba(c.r, c.g, c.b, c.a);
        }
    }
    return out;
}

struct GpuPacking {
    AtlasPacking packing;
};

GpuDecorationPlanner::GpuDecorationPlanner(int staticsSide, int lutRows,
                                           int maxJobs)
    : staticsSide_(staticsSide)
    , lutRows_(lutRows)
    , maxJobs_(maxJobs)
    , packing_(std::make_unique<GpuPacking>(GpuPacking{AtlasPacking(staticsSide)}))
{
}

GpuDecorationPlanner::~GpuDecorationPlanner() = default;

void GpuDecorationPlanner::begin()
{
    jobs_.clear();
    jobOf_.clear();
    if (reset_)
    {
        placed_.clear();
        packing_->packing = AtlasPacking(staticsSide_);
        lutsUsed_ = 0;
        reset_ = false;
    }
}

const GpuDecorationPlanner::Placed *GpuDecorationPlanner::place(
    const std::shared_ptr<const GpuName> &name)
{
    if (const auto it = placed_.constFind(name->id); it != placed_.cend())
    {
        return &*it;
    }
    const int width = std::max(name->crop.width(), name->fillSize.width());
    const int height = 2 * name->crop.height() +
                       name->fillSize.height() *
                           static_cast<int>(2 + name->stills.size());
    const int rows = name->luts.height();
    if (lutsUsed_ + rows > lutRows_)
    {
        reset_ = true;
        return nullptr;
    }
    const auto rect = packing_->packing.insert({width, height});
    if (!rect)
    {
        reset_ = true;
        return nullptr;
    }
    const auto rgba = [](const QImage &image) {
        return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    };
    QPoint at = rect->topLeft();
    staticUploads_.push_back({at, rgba(name->outside)});
    at.ry() += name->crop.height();
    staticUploads_.push_back({at, rgba(name->under)});
    at.ry() += name->crop.height();
    staticUploads_.push_back({at, rgba(name->stillBase)});
    at.ry() += name->fillSize.height();
    staticUploads_.push_back({at, rgba(name->mask)});
    for (const auto &still : name->stills)
    {
        at.ry() += name->fillSize.height();
        staticUploads_.push_back({at, rgba(still)});
    }
    if (rows > 0)
    {
        lutUploads_.push_back({QPoint(0, lutsUsed_), rgba(name->luts)});
    }
    Placed entry{name, rect->topLeft(), lutsUsed_};
    lutsUsed_ += rows;
    return &*placed_.insert(name->id, entry);
}

std::optional<int> GpuDecorationPlanner::add(
    const std::shared_ptr<const GpuFrame> &frame)
{
    if (!frame || !frame->name)
    {
        return std::nullopt;
    }
    const auto &name = *frame->name;
    if (const auto it = jobOf_.constFind(name.id); it != jobOf_.cend())
    {
        if (jobs_[*it].frame == frame)
        {
            return *it;
        }
        return std::nullopt;
    }
    if (static_cast<int>(jobs_.size()) >= maxJobs_ ||
        static_cast<int>(frame->layers.size()) > GPU_MAX_LAYERS ||
        name.fillSize.height() > GPU_MAX_ROWS)
    {
        return std::nullopt;
    }
    const auto *placed = this->place(frame->name);
    if (placed == nullptr)
    {
        return std::nullopt;
    }
    const int index = static_cast<int>(jobs_.size());
    jobOf_.insert(name.id, index);
    jobs_.push_back({frame, placed->origin, placed->lutRow});
    return index;
}

const std::vector<GpuDecorationPlanner::Job> &GpuDecorationPlanner::jobs() const
{
    return jobs_;
}

std::vector<GpuDecorationPlanner::Upload>
    GpuDecorationPlanner::takeStaticUploads()
{
    return std::exchange(staticUploads_, {});
}

std::vector<GpuDecorationPlanner::Upload> GpuDecorationPlanner::takeLutUploads()
{
    return std::exchange(lutUploads_, {});
}

void GpuDecorationPlanner::writeParams(std::vector<float> &out) const
{
    out.assign(size_t{GPU_PARAM_WIDTH} * 4 * jobs_.size(), 0.F);
    for (size_t j = 0; j < jobs_.size(); ++j)
    {
        const auto &job = jobs_[j];
        const auto &name = *job.frame->name;
        float *row = out.data() + size_t{GPU_PARAM_WIDTH} * 4 * j;
        const auto set = [row](int texel, float a, float b, float c, float d) {
            row[texel * 4 + 0] = a;
            row[texel * 4 + 1] = b;
            row[texel * 4 + 2] = c;
            row[texel * 4 + 3] = d;
        };
        set(0, float(job.statics.x()), float(job.statics.y()),
            float(name.crop.width()), float(name.crop.height()));
        set(1, float(name.fill.x()), float(name.fill.y()),
            float(name.fillSize.width()), float(name.fillSize.height()));
        set(2, float(job.frame->layers.size()), float(job.lutRow), 0, 0);
        for (size_t i = 0; i < job.frame->layers.size(); ++i)
        {
            const auto &l = job.frame->layers[i];
            const int base = 3 + 4 * static_cast<int>(i);
            set(base, float(static_cast<int>(l.kind)),
                float(static_cast<int>(l.blend)), float(l.alpha),
                float(l.spread));
            set(base + 1, float(l.lut), float(l.still), float(l.inc), 0);
            if (l.kind == GpuKind::Solid)
            {
                set(base + 2, float(qRed(l.solid)), float(qGreen(l.solid)),
                    float(qBlue(l.solid)), float(qAlpha(l.solid)));
            }
            else
            {
                set(base + 2, l.geometry[0], l.geometry[1], l.geometry[2],
                    l.geometry[3]);
            }
            set(base + 3, l.geometry[4], l.geometry[5], 0, 0);
            for (size_t y = 0; y < l.rows.size(); ++y)
            {
                const auto index = static_cast<int>(i) * GPU_MAX_ROWS +
                                   static_cast<int>(y);
                row[(GPU_ROWS_TEXEL + index / 4) * 4 + index % 4] =
                    float(l.rows[y]);
            }
        }
    }
}

void GpuDecorationPlanner::clear()
{
    placed_.clear();
    packing_->packing = AtlasPacking(staticsSide_);
    lutsUsed_ = 0;
    reset_ = false;
    staticUploads_.clear();
    lutUploads_.clear();
    jobs_.clear();
    jobOf_.clear();
}

}  // namespace chatterino::jiltv
