// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#if defined(CHATTERINO_CANVAS_PAINTER) && \
    defined(CHATTERINO_WITH_PRIVATE_QT_API)
#    include "providers/jiltv/JiltvTexture.hpp"
#    include "util/DebugCount.hpp"
#    include "widgets/helper/JiltvTextureAtlas.hpp"

#    include <gtest/gtest.h>
#    include <QCanvasPainter>
#    include <QCanvasPainterFactory>
#    include <QCanvasRhiPaintDriver>
#    include <QCoreApplication>
#    include <QDir>
#    include <QElapsedTimer>
#    include <QFile>
#    include <QHash>
#    include <QJsonArray>
#    include <QJsonDocument>
#    include <QJsonObject>
#    include <QThread>
#    include <rhi/qrhi.h>
#    include <rhi/qrhi_platform.h>
#    ifdef Q_OS_WIN
// clang-format off
#        include <Windows.h>
#        include <dxgi1_4.h>
#        include <psapi.h>
// clang-format on
#    endif

using namespace chatterino;

TEST(Phase3Atlas, GpuPixelsLifetimeAndProviderIsolation)
{
#    ifdef Q_OS_WIN
    QRhiD3D11InitParams params;
    auto rhi = std::unique_ptr<QRhi>(QRhi::create(QRhi::D3D11, &params));
#    else
    GTEST_SKIP() << "D3D11 diagnostic is Windows-only; other backends require "
                    "their own runs";
    std::unique_ptr<QRhi> rhi;
#    endif
    ASSERT_TRUE(rhi) << "GPU initialization failed";
    QCanvasPainterFactory factory;
    auto *canvas = factory.create(rhi.get());
    ASSERT_TRUE(canvas);
    auto *driver = factory.paintDriver();
    auto target = canvas->createCanvas({384, 256});
    ASSERT_FALSE(target.isNull());
    jiltv::TextureAtlas atlas;
    std::vector<QPixmap> pixmaps;
    for (int i = 0; i < 8; ++i)
    {
        QImage pixels(19 + i * 3, 17 + i % 3,
                      QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < pixels.height(); ++y)
            for (int x = 0; x < pixels.width(); ++x)
                pixels.setPixelColor(x, y,
                                     QColor((x * 17) % 256, (y * 23) % 256,
                                            i * 31, (x * 13 + y * 7) % 256));
        pixmaps.push_back(QPixmap::fromImage(pixels));
        jiltv::markTexture(pixmaps.back());
    }
    QImage outputs[2];
    for (int mode = 0; mode < 2; ++mode)
    {
        QRhiCommandBuffer *commands = nullptr;
        ASSERT_EQ(rhi->beginOffscreenFrame(&commands), QRhi::FrameOpSuccess);
        driver->resetForNewFrame();
        atlas.begin(canvas, rhi.get(), mode + 1);
        driver->beginPaint(target, commands);
        for (size_t i = 0; i < pixmaps.size(); ++i)
        {
            const auto &pixmap = pixmaps[i];
            const QRectF source(1, 2, pixmap.width() - 3, pixmap.height() - 4);
            const QRectF dest(8 + (i % 4) * 90.0, 7 + (i / 4) * 100.0,
                              source.width() * 1.25, source.height() * 1.25);
            if (mode == 0)
                canvas->drawImage(canvas->addImage(pixmap.toImage()), source,
                                  dest);
            else
            {
                const auto entry =
                    atlas.get(pixmap.cacheKey(), pixmap.toImage());
                ASSERT_TRUE(entry);
                canvas->drawImage(entry->page, source.translated(entry->origin),
                                  dest);
            }
        }
        atlas.upload(commands);
        driver->endPaint();
        ASSERT_EQ(rhi->endOffscreenFrame(), QRhi::FrameOpSuccess);
        driver->grabCanvas(target, QCoreApplication::instance(),
                           [&, mode](const QImage &pixels) {
                               outputs[mode] = pixels.copy();
                           });
        rhi->finish();
    }
    ASSERT_FALSE(outputs[0].isNull());
    ASSERT_EQ(outputs[0].size(), outputs[1].size());
    int maximum = 0;
    uint64_t changed = 0;
    for (int y = 0; y < outputs[0].height(); ++y)
        for (int x = 0; x < outputs[0].width(); ++x)
        {
            const auto a = outputs[0].pixelColor(x, y);
            const auto b = outputs[1].pixelColor(x, y);
            const int difference = std::max({std::abs(a.red() - b.red()),
                                             std::abs(a.green() - b.green()),
                                             std::abs(a.blue() - b.blue()),
                                             std::abs(a.alpha() - b.alpha())});
            maximum = std::max(maximum, difference);
            changed += difference > 0;
        }
    const auto report = qEnvironmentVariable("JILCHAT_VISUAL_REPORT");
    if (!report.isEmpty())
    {
        QDir().mkpath(report);
        outputs[0].save(report + "/atlas-reference.png");
        outputs[1].save(report + "/atlas-optimized.png");
    }
    EXPECT_EQ(maximum, 0) << "Changed pixels: " << changed;
    QPixmap seventv(28, 28);
    seventv.fill(Qt::red);
    EXPECT_FALSE(atlas.get(seventv.cacheKey(), seventv.toImage()));
    EXPECT_FALSE(atlas.find(seventv.cacheKey()));
    EXPECT_FALSE(atlas.get(
        pixmaps[0].cacheKey(),
        pixmaps[0].toImage().convertToFormat(QImage::Format_RGBA8888)));
    EXPECT_EQ(atlas.allocatedBytes(), 256 * 256 * 4);
    EXPECT_TRUE(atlas.find(pixmaps[0].cacheKey()));
    atlas.clear();
    EXPECT_EQ(atlas.allocatedBytes(), 0);
    EXPECT_FALSE(atlas.find(pixmaps[0].cacheKey()));
    // Recreate after invalidation; old handles must not survive a clear.
    QRhiCommandBuffer *commands = nullptr;
    ASSERT_EQ(rhi->beginOffscreenFrame(&commands), QRhi::FrameOpSuccess);
    driver->resetForNewFrame();
    atlas.begin(canvas, rhi.get(), 3);
    EXPECT_TRUE(atlas.get(pixmaps[0].cacheKey(), pixmaps[0].toImage()));
    atlas.upload(commands);
    atlas.clear();
    ASSERT_EQ(rhi->endOffscreenFrame(), QRhi::FrameOpSuccess);
    canvas->destroyCanvas(target);
    factory.destroy();
}

namespace {
QJsonObject processMemory()
{
    QJsonObject result;
#    ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (K32GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory),
            sizeof(memory)))
    {
        result["working_set_bytes"] =
            static_cast<double>(memory.WorkingSetSize);
        result["private_commit_bytes"] =
            static_cast<double>(memory.PrivateUsage);
    }
#    endif
    return result;
}

QJsonObject processGpuMemory()
{
    QJsonObject result;
#    ifdef Q_OS_WIN
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),
                                  reinterpret_cast<void **>(&factory))))
        return result;
    uint64_t localBytes = 0;
    uint64_t nonlocalBytes = 0;
    bool available = false;
    for (UINT index = 0;; ++index)
    {
        IDXGIAdapter1 *adapter = nullptr;
        if (factory->EnumAdapters1(index, &adapter) != S_OK)
            break;
        IDXGIAdapter3 *adapter3 = nullptr;
        if (SUCCEEDED(adapter->QueryInterface(
                __uuidof(IDXGIAdapter3), reinterpret_cast<void **>(&adapter3))))
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                    0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
            {
                localBytes += info.CurrentUsage;
                available = true;
            }
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(
                    0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &info)))
                nonlocalBytes += info.CurrentUsage;
            adapter3->Release();
        }
        adapter->Release();
    }
    factory->Release();
    if (available)
    {
        result["local_bytes"] = static_cast<double>(localBytes);
        result["nonlocal_bytes"] = static_cast<double>(nonlocalBytes);
    }
#    endif
    return result;
}

uint64_t threadCycles()
{
#    ifdef Q_OS_WIN
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return cycles;
#    else
    return 0;
#    endif
}
}  // namespace

TEST(Phase3Atlas, FirstPartyResourceDiagnostic)
{
#    ifdef Q_OS_WIN
    const bool useAtlas =
        qEnvironmentVariable("JILCHAT_GPU_DIAGNOSTIC_MODE") != "reference";
    QJsonObject report{
        {"workload_version", 2},
        {"mode", useAtlas ? "atlas" : "reference"},
        {"before_gpu", processMemory()},
        {"note",
         "Offscreen synthetic JilTV workload, not presentation frame time"}};
    QRhiD3D11InitParams params;
    auto rhi = std::unique_ptr<QRhi>(
        QRhi::create(QRhi::D3D11, &params, QRhi::EnableTimestamps));
    ASSERT_TRUE(rhi);
    report["gpu_timestamps_supported"] =
        rhi->isFeatureSupported(QRhi::Timestamps);
    report["device"] = QString::fromUtf8(rhi->driverInfo().deviceName);
    QCanvasPainterFactory factory;
    auto *canvas = factory.create(rhi.get());
    ASSERT_TRUE(canvas);
    auto *driver = factory.paintDriver();
    auto target = canvas->createCanvas({1024, 256});
    ASSERT_FALSE(target.isNull());
    report["after_gpu_initialization"] = processMemory();
    report["gpu_memory_after_initialization"] = processGpuMemory();
    constexpr int IMAGES = 256;
    constexpr int FRAMES = 8;
    std::vector<QPixmap> frames;
    frames.reserve(IMAGES * FRAMES);
    for (int i = 0; i < IMAGES * FRAMES; ++i)
    {
        const int asset = i % IMAGES;
        const int frame = i / IMAGES;
        QImage pixels(32, 32, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                pixels.setPixelColor(
                    x, y,
                    QColor((asset + x * 7 + frame * 31) % 256,
                           (asset * 3 + y * 11 + frame * 17) % 256,
                           (asset * 13 + x + y + frame * 47) % 256,
                           (x * 3 + y * 5 + asset + frame * 13) % 256));
        frames.push_back(QPixmap::fromImage(std::move(pixels)));
        jiltv::markTexture(frames.back());
    }
    EXPECT_NE(frames[0].toImage(), frames[IMAGES].toImage());
    report["after_cpu_frames"] = processMemory();
    report["cpu_frame_pixel_bytes"] = IMAGES * FRAMES * 32 * 32 * 4;
    report["target_texture_bytes"] = 1024 * 256 * 4;
    jiltv::TextureAtlas atlas;
    QHash<qint64, QCanvasImage> textures;
    const auto uploadsBefore = DebugCount::get(DebugObject::JiltvAtlasUploads);
    QJsonArray warmWall, reuseWall, warmCycles, reuseCycles, gpuTimes;
    for (int tick = 0; tick < FRAMES * 2; ++tick)
    {
        QElapsedTimer timer;
        timer.start();
        const auto cyclesBefore = threadCycles();
        QRhiCommandBuffer *commands = nullptr;
        ASSERT_EQ(rhi->beginOffscreenFrame(&commands), QRhi::FrameOpSuccess);
        driver->resetForNewFrame();
        if (useAtlas)
            atlas.begin(canvas, rhi.get(), tick + 1);
        driver->beginPaint(target, commands);
        for (int i = 0; i < IMAGES; ++i)
        {
            const auto &pixmap = frames[(tick % FRAMES) * IMAGES + i];
            const QRectF dest((i % 32) * 32, (i / 32) * 32, 32, 32);
            if (useAtlas)
            {
                auto entry = atlas.find(pixmap.cacheKey());
                if (!entry)
                    entry = atlas.get(pixmap.cacheKey(), pixmap.toImage());
                ASSERT_TRUE(entry);
                canvas->drawImage(entry->page,
                                  QRectF(entry->origin, QSize(32, 32)), dest);
            }
            else
            {
                auto it = textures.find(pixmap.cacheKey());
                if (it == textures.end())
                    it = textures.insert(pixmap.cacheKey(),
                                         canvas->addImage(pixmap.toImage()));
                canvas->drawImage(*it, QRectF(0, 0, 32, 32), dest);
            }
        }
        if (useAtlas)
            atlas.upload(commands);
        driver->endPaint();
        ASSERT_EQ(rhi->endOffscreenFrame(), QRhi::FrameOpSuccess);
        (tick < FRAMES ? warmWall : reuseWall)
            .append(static_cast<double>(timer.nsecsElapsed()));
        (tick < FRAMES ? warmCycles : reuseCycles)
            .append(static_cast<double>(threadCycles() - cyclesBefore));
        const auto gpuTime = commands->lastCompletedGpuTime();
        if (gpuTime > 0)
            gpuTimes.append(gpuTime * 1e9);
        if (tick == FRAMES - 1)
        {
            report["after_warm_uploads"] = processMemory();
            report["gpu_memory_after_warm_uploads"] = processGpuMemory();
        }
    }
    report["after_reuse"] = processMemory();
    report["gpu_memory_after_reuse"] = processGpuMemory();
    report["warm_frame_wall_ns"] = warmWall;
    report["reuse_frame_wall_ns"] = reuseWall;
    report["warm_thread_cycles"] = warmCycles;
    report["reuse_thread_cycles"] = reuseCycles;
    report["completed_gpu_frame_ns"] = gpuTimes;
    report["gpu_image_allocation_bytes"] =
        useAtlas ? static_cast<double>(atlas.allocatedBytes())
                 : IMAGES * FRAMES * 32 * 32 * 4;
    report["image_texture_count"] =
        useAtlas
            ? static_cast<int>(DebugCount::get(DebugObject::JiltvAtlasPages))
            : textures.size();
    if (useAtlas)
    {
        EXPECT_EQ(
            DebugCount::get(DebugObject::JiltvAtlasUploads) - uploadsBefore,
            IMAGES * FRAMES);
        report["image_upload_count"] = static_cast<double>(
            DebugCount::get(DebugObject::JiltvAtlasUploads) - uploadsBefore);
        EXPECT_LE(atlas.allocatedBytes(), 16 * 1024 * 1024);
    }
    else
    {
        EXPECT_EQ(textures.size(), IMAGES * FRAMES);
        report["image_upload_count"] = textures.size();
    }
    const QString folder = qEnvironmentVariable("JILCHAT_VISUAL_REPORT");
    if (!folder.isEmpty())
    {
        QDir().mkpath(folder);
        QFile file(folder + (useAtlas ? "/gpu-diagnostic-atlas.json"
                                      : "/gpu-diagnostic-reference.json"));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(report).toJson());
    }
    // Optional bounded hold for external, per-process driver memory sampling.
    const auto hold = std::clamp(
        qEnvironmentVariableIntValue("JILCHAT_GPU_DIAGNOSTIC_HOLD_MS"), 0,
        5000);
    if (hold)
        QThread::msleep(hold);
    atlas.clear();
    for (const auto &image : textures)
        canvas->removeImage(image);
    canvas->destroyCanvas(target);
    factory.destroy();
#    else
    GTEST_SKIP() << "Windows-only process-memory and D3D11 diagnostic";
#    endif
}
#endif
