// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "mocks/BaseApplication.hpp"
#include "providers/jiltv/JiltvGpuPaint.hpp"
#include "providers/jiltv/JiltvPaint.hpp"
#include "util/AnimatedPaintTick.hpp"

#include <gtest/gtest.h>
#include <QFontMetricsF>
#include <QJsonArray>

#include <algorithm>
#include <cstdlib>

using namespace chatterino;

namespace {

QJsonArray stops(bool hard)
{
    if (hard)
        return {QJsonObject{{"pos", 0}, {"color", "#ff220080"}},
                QJsonObject{{"pos", 37}, {"color", "#fafafa00"}},
                QJsonObject{{"pos", 37}, {"color", "#00ffccaa"}},
                QJsonObject{{"pos", 100}, {"color", "#7700ffff"}}};
    return {QJsonObject{{"pos", 0}, {"color", "#ff2200"}},
            QJsonObject{{"pos", 50}, {"color", "#22ccff"}},
            QJsonObject{{"pos", 100}, {"color", "#aa00ff"}}};
}

/// An animated document: `kind` turned by a rotation track, over a still
/// solid base, optionally under a second moving layer with a blend mode.
QJsonObject animated(const QString &kind, const QString &space,
                     const QString &repeat, bool hard, const QString &blend,
                     double opacity)
{
    QJsonObject layer{{"id", "a"},
                      {"kind", kind},
                      {"space", space},
                      {"angle", 37},
                      {"x", 29},
                      {"y", 64},
                      {"rx", 80},
                      {"ry", 33},
                      {"scale", 73},
                      {"offset", -11},
                      {"repeat", repeat},
                      {"opacity", opacity},
                      {"stops", stops(hard)}};
    QJsonArray layers{
        QJsonObject{{"id", "base"}, {"kind", "solid"}, {"color", "#30405080"}},
        layer};
    if (!blend.isEmpty())
    {
        auto top = layer;
        top["id"] = "b";
        top["kind"] = "linear";
        top["blend"] = blend;
        top["opacity"] = 0.4;
        top["stops"] = stops(false);
        layers.append(top);
    }
    return {{"duration", 2},
            {"layers", layers},
            {"stroke", QJsonObject{{"width", 0.75}, {"color", "#ffffff80"}}},
            {"tracks",
             QJsonArray{QJsonObject{
                 {"target", "paint:rotation"},
                 {"keys", QJsonArray{QJsonObject{{"t", 0}, {"v", 0}},
                                     QJsonObject{{"t", 1}, {"v", 360}}}}}}}};
}

struct Delta {
    int maximum = 0;
    int pixels = 0;
};

Delta compare(const QImage &a, const QImage &b)
{
    Delta d;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
        {
            const auto p = a.pixel(x, y);
            const auto q = b.pixel(x, y);
            const int m = std::max({std::abs(qRed(p) - qRed(q)),
                                    std::abs(qGreen(p) - qGreen(q)),
                                    std::abs(qBlue(p) - qBlue(q)),
                                    std::abs(qAlpha(p) - qAlpha(q))});
            d.maximum = std::max(d.maximum, m);
            d.pixels += m != 0;
        }
    return d;
}

}  // namespace

TEST(JiltvGpuDecorations, ShaderArithmeticMatchesCpuRenderer)
{
    mock::BaseApplication app;
    int cases = 0;
    int gpuCases = 0;
    int curvedGpuCases = 0;
    const QStringList names{"I", "LongUsernameWithManyLetters:",
                            QString::fromUtf8("Jil_\xc3\x84\xe6\x97\xa5"),
                            "Wiiiii:"};
    struct Kind {
        QString kind;
        bool hard;
        QString blend;
        double opacity;
    };
    const std::vector<Kind> kinds{
        {"linear", true, "", 1},         {"linear", false, "", 0.6},
        {"linear", true, "multiply", 1}, {"linear", false, "screen", 0.8},
        {"radial", false, "", 1},        {"radial", true, "", 1},
        {"conic", false, "", 1},         {"conic", true, "", 0.7},
    };
    for (size_t k = 0; k < kinds.size(); ++k)
        for (const auto &repeat : {"none", "repeat", "mirror"})
            for (const auto &space : {"srgb", "oklch"})
            {
                const auto &kind = kinds[k];
                JiltvPaint paint(QStringLiteral("gpu-%1-%2-%3")
                                     .arg(k)
                                     .arg(repeat)
                                     .arg(space),
                                 {},
                                 animated(kind.kind, space, repeat, kind.hard,
                                          kind.blend, kind.opacity),
                                 {});
                for (float dpr : {1.F, 1.25F, 2.F})
                    for (const auto &text : names)
                        for (qint64 tick : {0, 7, 31, 59})
                        {
                            SCOPED_TRACE(
                                QStringLiteral("%1 %2 %3 dpr %4 %5 tick %6")
                                    .arg(kind.kind, repeat, space)
                                    .arg(dpr)
                                    .arg(text)
                                    .arg(tick)
                                    .toStdString());
                            animatedPaintTickOverride() = tick;
                            QFont font(QStringLiteral("Segoe UI"),
                                       text.size() % 2 ? 9 : 14, QFont::Bold);
                            const QFontMetricsF metrics(font);
                            const QSizeF size(metrics.horizontalAdvance(text),
                                              metrics.height());
                            const auto margins = paint.overflowMargins(1.F);
                            const QColor user(153, 85, 204);
                            const auto cpu = paint.getNametagLayers(
                                text, font, user, size, 1.F, dpr, margins);
                            ASSERT_TRUE(cpu.has_value());
                            const auto gpu = paint.getGpuNametagLayers(
                                text, font, user, size, 1.F, dpr, margins);
                            ++cases;
                            if (!gpu)
                            {
                                // radial/conic tables with seams or hard edges stay on the cpu
                                EXPECT_NE(kind.kind, QStringLiteral("linear"));
                                continue;
                            }
                            ++gpuCases;
                            curvedGpuCases +=
                                kind.kind != QStringLiteral("linear");
                            EXPECT_EQ(gpu->nameOffset, cpu->nameOffset);
                            EXPECT_EQ(gpu->size, cpu->size);
                            const auto frame =
                                jiltv::gpuFrameFor(gpu->name.cacheKey());
                            ASSERT_TRUE(frame);
                            const auto emulated =
                                jiltv::emulateGpuFrame(*frame);
                            const auto expected =
                                cpu->name.toImage().convertToFormat(
                                    QImage::Format_ARGB32_Premultiplied);
                            ASSERT_EQ(emulated.size(), expected.size());
                            const auto delta = compare(expected, emulated);
                            if (kind.kind == QStringLiteral("linear"))
                                EXPECT_EQ(delta.maximum, 0);
                            else
                                EXPECT_LE(delta.maximum,
                                          jiltv::GPU_SMOOTH_DELTA);
                        }
            }
    animatedPaintTickOverride().reset();
    std::printf("gpu decoration cases: %d, on the GPU path: %d\n", cases,
                gpuCases);
    EXPECT_GT(gpuCases, cases / 2);
    EXPECT_GT(curvedGpuCases, 0);
}

#ifdef CHATTERINO_JILTV_GPU_DECORATIONS
#    include "widgets/helper/JiltvGpuDecorations.hpp"

#    include <QCanvasPainterFactory>
#    include <rhi/qrhi.h>

TEST(JiltvGpuDecorations, Direct3D11MatchesCpuRenderer)
{
    mock::BaseApplication app;
    QRhiD3D11InitParams init;
    std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::D3D11, &init));
    if (!rhi)
    {
        GTEST_SKIP() << "no Direct3D 11 device";
    }
    QCanvasPainterFactory factory;
    auto *canvas = factory.create(rhi.get());
    ASSERT_NE(canvas, nullptr);
    jiltv::GpuDecorationRenderer renderer;

    struct Case {
        QString kind;
        QString repeat;
        QString space;
        bool hard;
        QString blend;
        double opacity;
    };
    const std::vector<Case> paints{
        {"linear", "repeat", "oklch", true, "", 1},
        {"linear", "mirror", "oklab", false, "multiply", 0.6},
        {"linear", "none", "srgb", true, "screen", 1},
        {"radial", "none", "srgb", false, "", 1},
    };
    const QStringList names{"I", "LongUsernameWithManyLetters:", "Wiiiii:"};
    int compared = 0;
    for (size_t k = 0; k < paints.size(); ++k)
    {
        const auto &c = paints[k];
        JiltvPaint paint(
            QStringLiteral("gpu-render-%1").arg(k), {},
            animated(c.kind, c.space, c.repeat, c.hard, c.blend, c.opacity),
            {});
        for (qint64 tick : {0, 13, 44})
        {
            animatedPaintTickOverride() = tick;
            struct Expected {
                QImage cpu;
                std::shared_ptr<const jiltv::GpuFrame> frame;
                QPoint origin;
            };
            std::vector<Expected> expected;
            renderer.begin(canvas, rhi.get());
            for (float dpr : {1.F, 1.25F, 2.F})
                for (const auto &text : names)
                {
                    QFont font(QStringLiteral("Segoe UI"), 12, QFont::Bold);
                    const QFontMetricsF metrics(font);
                    const QSizeF size(metrics.horizontalAdvance(text),
                                      metrics.height());
                    const auto margins = paint.overflowMargins(1.F);
                    const QColor user(40, 200, 120);
                    const auto cpu = paint.getNametagLayers(
                        text, font, user, size, 1.F, dpr, margins);
                    const auto gpu = paint.getGpuNametagLayers(
                        text, font, user, size, 1.F, dpr, margins);
                    ASSERT_TRUE(cpu && gpu);
                    auto frame = jiltv::gpuFrameFor(gpu->name.cacheKey());
                    ASSERT_TRUE(frame);
                    const auto slot = renderer.add(frame);
                    ASSERT_TRUE(slot.has_value());
                    expected.push_back(
                        {cpu->name.toImage().convertToFormat(
                             QImage::Format_ARGB32_Premultiplied),
                         frame, slot->origin});
                }
            QRhiCommandBuffer *cb = nullptr;
            ASSERT_EQ(rhi->beginOffscreenFrame(&cb), QRhi::FrameOpSuccess);
            renderer.render(cb);
            QRhiReadbackResult readback;
            auto *batch = rhi->nextResourceUpdateBatch();
            batch->readBackTexture({renderer.target()}, &readback);
            cb->resourceUpdate(batch);
            rhi->endOffscreenFrame();
            const QImage target(
                reinterpret_cast<const uchar *>(readback.data.constData()),
                readback.pixelSize.width(), readback.pixelSize.height(),
                QImage::Format_RGBA8888_Premultiplied);
            for (const auto &e : expected)
            {
                const auto gpu =
                    target.copy(QRect(e.origin, e.cpu.size()))
                        .convertToFormat(QImage::Format_ARGB32_Premultiplied);
                const auto emulated = jiltv::emulateGpuFrame(*e.frame);
                const auto vsEmulator = compare(emulated, gpu);
                const auto vsCpu = compare(e.cpu, gpu);
                if (c.kind == QStringLiteral("linear"))
                {
                    EXPECT_EQ(vsEmulator.maximum, 0);
                    EXPECT_EQ(vsCpu.maximum, 0);
                }
                else
                {
                    EXPECT_LE(vsCpu.maximum, jiltv::GPU_SMOOTH_DELTA);
                }
                ++compared;
            }
        }
    }
    animatedPaintTickOverride().reset();
    renderer.clear();
    std::printf("direct3d 11 decoration frames compared: %d\n", compared);
    EXPECT_GT(compared, 0);
}
#endif

TEST(JiltvPaintStroke, FollowsThePaintInTheSameFrame)
{
    mock::BaseApplication app;
    const auto key = [](double t, const char *color) {
        return QJsonObject{{"t", t}, {"v", color}};
    };
    const auto draw = [&](const QJsonObject &stroke, qint64 tick) {
        JiltvPaint paint(
            QStringLiteral("stroke"), {},
            QJsonObject{
                {"duration", 2},
                {"layers", QJsonArray{QJsonObject{{"id", "a"},
                                                  {"kind", "solid"},
                                                  {"opacity", 1},
                                                  {"blend", "normal"},
                                                  {"color", "#ff0000ff"}}}},
                {"stroke", stroke},
                {"tracks", QJsonArray{QJsonObject{
                               {"target", "layer:a:color"},
                               {"keys", QJsonArray{key(0, "#ff0000ff"),
                                                   key(0.5, "#0000ffff"),
                                                   key(1, "#ff0000ff")}}}}}},
            {});
        animatedPaintTickOverride() = tick;
        const QFont font(QStringLiteral("Segoe UI"), 24, QFont::Bold);
        const QFontMetricsF metrics(font);
        const QString text = QStringLiteral("Jilence");
        const auto layers = paint.getNametagLayers(
            text, font, QColor(153, 85, 204),
            QSizeF(metrics.horizontalAdvance(text), metrics.height()), 1.F, 1.F,
            paint.overflowMargins(1.F));
        EXPECT_TRUE(layers.has_value());
        return layers->name.toImage().convertToFormat(QImage::Format_ARGB32);
    };
    // Opaque pixels that match, a small tolerance for rounding.
    const auto count = [](const QImage &img, QColor want) {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
            {
                const QColor c = img.pixelColor(x, y);
                n += c.alpha() == 255 && std::abs(c.red() - want.red()) < 4 &&
                     std::abs(c.green() - want.green()) < 4 &&
                     std::abs(c.blue() - want.blue()) < 4;
            }
        return n;
    };
    const QJsonObject plain{{"width", 4}, {"color", "#00ff00ff"}};
    auto follow = plain;
    follow["fill"] = QJsonObject{
        {"kind", "paint"}, {"hue", 0}, {"saturate", 1}, {"brightness", 0.5}};
    auto unknown = plain;
    unknown["fill"] = QJsonObject{{"kind", "later"}};

    const int outline = count(draw(plain, 0), QColor(0, 255, 0));
    EXPECT_GT(outline, 50);
    EXPECT_EQ(count(draw(unknown, 0), QColor(0, 255, 0)), outline);

    // Half of the loop is ANIMATED_PAINT_FPS ticks (2 seconds long).
    const auto red = draw(follow, 0);
    const auto blue = draw(follow, ANIMATED_PAINT_FPS);
    EXPECT_EQ(count(red, QColor(0, 255, 0)), 0);
    EXPECT_GT(count(red, QColor(255, 0, 0)), 50);
    EXPECT_GT(count(red, QColor(128, 0, 0)), 50);
    EXPECT_GT(count(blue, QColor(0, 0, 255)), 50);
    EXPECT_GT(count(blue, QColor(0, 0, 128)), 50);
}
