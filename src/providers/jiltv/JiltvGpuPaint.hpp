// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QGradient>
#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QRgb>

#include <array>
#include <memory>
#include <optional>
#include <vector>

// animated JilTV names rendered by a shader. still parts come from the cpu
// renderer once; the shader repeats qt's integer raster math, so linear and
// solid layers are bit-identical. radial/conic need smooth tables.
namespace chatterino::jiltv {

inline constexpr int GPU_LUT_SIZE = 1024;
inline constexpr int GPU_MAX_LAYERS = 6;
inline constexpr int GPU_MAX_ROWS = 320;
inline constexpr int GPU_SMOOTH_DELTA = 2;

enum class GpuKind : int {
    Still = 0,
    Solid = 1,
    Linear = 2,
    Radial = 3,
    Conic = 4
};
enum class GpuBlend : int { SourceOver = 0, Multiply = 1, Screen = 2 };

struct GpuLayer {
    GpuKind kind = GpuKind::Still;
    GpuBlend blend = GpuBlend::SourceOver;
    // 255: no opacity
    int alpha = 255;
    // 0 pad, 1 repeat, 2 reflect
    int spread = 0;
    int lut = -1;
    int still = -1;
    QRgb solid = 0;
    // linear: fixed-point per-pixel increment and row starts
    int inc = 0;
    std::vector<int> rows;
    // radial: sx, sy, cx, cy, r, fr; conic: cx, cy, angle
    std::array<float, 6> geometry{};
};

struct GpuName {
    qint64 id = 0;
    QSize crop;
    QPoint fill;
    QSize fillSize;
    // cpu letters; shown wherever the glyph mask is empty
    QImage outside;
    QImage under;
    QImage stillBase;
    QImage mask;
    std::vector<QImage> stills;
    QImage luts;
    QPixmap placeholder;

    qsizetype bytes() const;
};

struct GpuFrame {
    std::shared_ptr<const GpuName> name;
    std::vector<GpuLayer> layers;
};

class GpuDecorationDevice
{
public:
    virtual ~GpuDecorationDevice() = default;
    // only backends validated against the cpu renderer
    virtual bool acceptsGpuDecorations() const = 0;
};

bool gpuDecorationsEnabled();
void setGpuFrame(qint64 placeholderKey, std::shared_ptr<const GpuFrame> frame);
std::shared_ptr<const GpuFrame> gpuFrameFor(qint64 placeholderKey);

QImage gradientTable(const QGradient &gradient);
bool smoothTable(const QImage &table, int row, bool wraps);

QImage emulateGpuFrame(const GpuFrame &frame);

inline constexpr int GPU_PARAM_WIDTH = 512;
inline constexpr int GPU_ROWS_TEXEL = 32;

// places names' still pictures and color tables in shared textures and writes
// per-job shader parameters; backend independent
class GpuDecorationPlanner
{
public:
    struct Upload {
        QPoint at;
        QImage image;
    };
    struct Job {
        std::shared_ptr<const GpuFrame> frame;
        QPoint statics;
        int lutRow = 0;
    };

    GpuDecorationPlanner(int staticsSide, int lutRows, int maxJobs);
    ~GpuDecorationPlanner();

    // starts a frame; drops all placements when the last frame overflowed
    void begin();
    // job index for the frame, nullopt when it does not fit
    std::optional<int> add(const std::shared_ptr<const GpuFrame> &frame);
    const std::vector<Job> &jobs() const;
    std::vector<Upload> takeStaticUploads();
    std::vector<Upload> takeLutUploads();
    // GPU_PARAM_WIDTH vec4 per job
    void writeParams(std::vector<float> &out) const;
    void clear();

private:
    struct Placed {
        std::shared_ptr<const GpuName> name;
        QPoint origin;
        int lutRow = 0;
    };
    const Placed *place(const std::shared_ptr<const GpuName> &name);

    int staticsSide_;
    int lutRows_;
    int maxJobs_;
    std::unique_ptr<struct GpuPacking> packing_;
    int lutsUsed_ = 0;
    bool reset_ = false;
    QHash<qint64, Placed> placed_;
    std::vector<Upload> staticUploads_;
    std::vector<Upload> lutUploads_;
    std::vector<Job> jobs_;
    QHash<qint64, int> jobOf_;
};

}  // namespace chatterino::jiltv
