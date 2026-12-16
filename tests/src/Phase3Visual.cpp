// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "../reference/phase2-jiltv/Phase2JiltvPaint.hpp"
#include "mocks/BaseApplication.hpp"
#include "providers/jiltv/JiltvPaint.hpp"
#include "singletons/Resources.hpp"

#include <gtest/gtest.h>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTextStream>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>

using namespace chatterino;

namespace {

QJsonObject layer(const QString &kind, const QString &space)
{
    return {{"id", "base"},
            {"kind", kind},
            {"space", space},
            {"color", "#e03b8088"},
            {"angle", 37},
            {"x", 29},
            {"y", 64},
            {"rx", 80},
            {"ry", 33},
            {"scale", 73},
            {"offset", -11},
            {"stops",
             QJsonArray{QJsonObject{{"pos", 0}, {"color", "#ff220080"}},
                        QJsonObject{{"pos", 37}, {"color", "#fafafa00"}},
                        QJsonObject{{"pos", 37}, {"color", "#00ffccaa"}},
                        QJsonObject{{"pos", 100}, {"color", "#7700ffff"}}}}};
}

QJsonObject fixture(int index, double t)
{
    const QStringList kinds{"solid",   "linear",  "radial",  "conic",
                            "pattern", "pattern", "pattern", "shader"};
    auto l = layer(kinds[index % kinds.size()], index % 3 == 0   ? "srgb"
                                                : index % 3 == 1 ? "oklab"
                                                                 : "oklch");
    l["pattern"] = index % 8 == 4   ? "stripes"
                   : index % 8 == 5 ? "dots"
                                    : "checker";
    l["a"] = "#ee115580";
    l["b"] = "#2233ffaa";
    l["effect"] = "plasma";
    l["colors"] = QJsonArray{"#ff0000", "#00ffff", "#8000ff"};
    l["size"] = 7;
    l["repeat"] = index % 2 == 0 ? "mirror" : "repeat";
    l["hue"] = "longer";
    QJsonObject doc{{"duration", 2}, {"layers", QJsonArray{l}}};
    if (index >= 8)
    {
        auto top = layer("linear", "oklch");
        top["id"] = "top";
        top["blend"] = index % 2 ? "screen" : "multiply";
        top["opacity"] = 0.4;
        doc["layers"] = QJsonArray{l, top};
        doc["shadows"] = QJsonArray{
            QJsonObject{
                {"x", -2}, {"y", 3}, {"blur", 4}, {"color", "#ff00aa88"}},
            QJsonObject{
                {"x", 1}, {"y", -1}, {"blur", 2}, {"color", "#00ffffff"}}};
        doc["stroke"] = QJsonObject{{"width", 0.75}, {"color", "#ffffff80"}};
        doc["filters"] =
            QJsonObject{{"hue", 27}, {"saturate", 0.7}, {"brightness", 1.15}};
        doc["mapping"] = QJsonObject{{"mode", "tile"}, {"width", 47}};
        doc["base"] = QJsonObject{{"mode", "contrast"},
                                  {"onLight", "#00000080"},
                                  {"onDark", "#ffffff99"}};
    }
    // Sample an animated rotation into a static document. Both renderers see
    // precisely the same loop time, independent of wall-clock/cache state.
    doc["rotation"] = t * 360;
    return doc;
}

struct Difference {
    int maximum = 0;
    int alpha = 0;
    double mean = 0;
};

Difference compare(const QImage &reference, const QImage &actual, QImage &diff)
{
    Difference result;
    diff = QImage(reference.size(), QImage::Format_ARGB32);
    uint64_t sum = 0;
    for (int y = 0; y < reference.height(); ++y)
    {
        for (int x = 0; x < reference.width(); ++x)
        {
            const auto a = reference.pixelColor(x, y);
            const auto b = actual.pixelColor(x, y);
            const int r = std::abs(a.red() - b.red());
            const int g = std::abs(a.green() - b.green());
            const int blue = std::abs(a.blue() - b.blue());
            const int alpha = std::abs(a.alpha() - b.alpha());
            result.maximum = std::max({result.maximum, r, g, blue, alpha});
            result.alpha = std::max(result.alpha, alpha);
            sum += r + g + blue + alpha;
            diff.setPixelColor(x, y, QColor(r, g, blue));
        }
    }
    result.mean =
        static_cast<double>(sum) / (reference.width() * reference.height() * 4);
    return result;
}
}  // namespace

TEST(Phase3Visual, DecorationMatrixPixelExact)
{
    mock::BaseApplication app;
    const QString out = qEnvironmentVariable("JILCHAT_VISUAL_REPORT");
    QJsonArray results;
    int number = 0;
    qint64 referenceNs = 0;
    qint64 optimizedNs = 0;
    std::array<std::unique_ptr<Phase2JiltvPaint>, 64> references;
    std::array<std::unique_ptr<JiltvPaint>, 64> paints;
    if (!out.isEmpty())
        ASSERT_TRUE(QDir().mkpath(out));
    const QStringList names{
        "I", "LongUsernameWithManyLetters:",
        QString::fromUtf8("Jil_\xc3\x84\xe6\x97\xa5\xf0\x9f\x8c\xbf"),
        "Wiiiii"};
    for (int type = 0; type < 16; ++type)
        for (double t : {0.0, 0.25, 0.999, 1.0})
            for (float dpr : {1.F, 1.25F, 2.F})
                for (const auto &family :
                     {QStringLiteral("Segoe UI"), QStringLiteral("Consolas")})
                    for (const auto &name : names)
                    {
                        SCOPED_TRACE(number);
                        const int moment = t == 0       ? 0
                                           : t == 0.25  ? 1
                                           : t == 0.999 ? 2
                                                        : 3;
                        const auto slot = type * 4 + moment;
                        if (!references[slot])
                        {
                            const auto doc = fixture(type, t);
                            references[slot] =
                                std::make_unique<Phase2JiltvPaint>(
                                    QStringLiteral("ref"), QString{}, doc,
                                    QString{});
                            paints[slot] = std::make_unique<JiltvPaint>(
                                QStringLiteral("opt"), QString{}, doc,
                                QString{});
                        }
                        auto &reference = *references[slot];
                        auto &optimized = *paints[slot];
                        QFont font(family, type % 2 ? 8 : 14, QFont::Bold);
                        const QFontMetricsF metrics(font);
                        const QSizeF size(metrics.horizontalAdvance(name),
                                          metrics.height());
                        const auto margins = reference.overflowMargins(1.F);
                        EXPECT_EQ(margins, optimized.overflowMargins(1.F));
                        QElapsedTimer timer;
                        timer.start();
                        const auto refPixmap = reference.getNametagPixmap(
                            name, font, QColor(153, 85, 204, 128), size, 1.F,
                            dpr, margins);
                        referenceNs += timer.nsecsElapsed();
                        timer.restart();
                        const auto optPixmap = optimized.getNametagPixmap(
                            name, font, QColor(153, 85, 204, 128), size, 1.F,
                            dpr, margins);
                        optimizedNs += timer.nsecsElapsed();
                        EXPECT_EQ(refPixmap.size(), optPixmap.size());
                        EXPECT_EQ(refPixmap.devicePixelRatio(),
                                  optPixmap.devicePixelRatio());
                        const auto ref = refPixmap.toImage();
                        const auto opt = optPixmap.toImage();
                        ASSERT_EQ(ref.size(), opt.size());
                        QImage diff;
                        const auto delta = compare(ref, opt, diff);
                        EXPECT_EQ(delta.maximum, 0);
                        EXPECT_EQ(delta.alpha, 0);
                        const QString id =
                            QString::number(number++).rightJustified(4, '0');
                        if (!out.isEmpty())
                        {
                            ASSERT_TRUE(
                                ref.save(out + '/' + id + "-reference.png"));
                            ASSERT_TRUE(
                                opt.save(out + '/' + id + "-optimized.png"));
                            ASSERT_TRUE(
                                diff.save(out + '/' + id + "-difference.png"));
                            // Transparent output is also composed on both themes. Comparison
                            // above tests alpha itself, before opaque backgrounds hide it.
                            QImage preview(ref.width() * 2, ref.height() * 2,
                                           QImage::Format_ARGB32_Premultiplied);
                            QPainter p(&preview);
                            p.fillRect(preview.rect(), QColor(20, 20, 25));
                            p.fillRect(0, ref.height(), preview.width(),
                                       ref.height(), QColor(245, 245, 240));
                            p.drawImage(0, 0, ref);
                            p.drawImage(ref.width(), 0, opt);
                            p.drawImage(0, ref.height(), ref);
                            p.drawImage(ref.width(), ref.height(), opt);
                            p.end();
                            ASSERT_TRUE(
                                preview.save(out + '/' + id + "-themes.png"));
                        }
                        results.append(QJsonObject{
                            {"id", id},
                            {"type", type},
                            {"time", t},
                            {"dpr", dpr},
                            {"font", family},
                            {"text", name},
                            {"max_pixel_difference", delta.maximum},
                            {"max_alpha_difference", delta.alpha},
                            {"mean_pixel_difference", delta.mean},
                            {"geometry_difference",
                             refPixmap.size() == optPixmap.size() ? 0 : 1},
                            {"pass", delta.maximum == 0}});
                    }
    if (!out.isEmpty())
    {
        QFile report(out + "/report.json");
        ASSERT_TRUE(report.open(QIODevice::WriteOnly));
        report.write(
            QJsonDocument(
                QJsonObject{
                    {"fixtures", results},
                    {"reference_ns", referenceNs},
                    {"optimized_ns", optimizedNs},
                    {"timing_note",
                     "Cold-name raster preparation, reference first; not "
                     "presentation frame time or a randomized benchmark."}})
                .toJson());
    }
}

TEST(Phase3Visual, TimelineMatchesFrozenReference)
{
    for (const auto &ease :
         {"linear", "step", "ease", "ease-in", "ease-out", "ease-in-out"})
    {
        auto doc = fixture(1, 0);
        doc["tracks"] = QJsonArray{QJsonObject{
            {"target", "paint:rotation"},
            {"keys",
             QJsonArray{QJsonObject{{"t", 0}, {"v", 0}, {"ease", ease}},
                        QJsonObject{{"t", 0.5}, {"v", 180}, {"ease", ease}},
                        QJsonObject{{"t", 1}, {"v", 360}}}}}};
        const auto reference = phase2jiltv::Doc::parse(doc);
        const auto optimized = jiltv::Doc::parse(doc);
        for (double time :
             {0.0, 0.000001, 0.25, 0.499999, 0.5, 0.500001, 0.999999, 1.0})
            EXPECT_DOUBLE_EQ(reference.frameAt(time).rotation,
                             optimized.frameAt(time).rotation);
    }
}

TEST(Phase3Visual, AnimatedDocumentsReuseOnlyUnchangedGradientLayers)
{
    mock::BaseApplication app;
    auto doc = fixture(9, 0);
    doc["tracks"] = QJsonArray{QJsonObject{
        {"target", "shadow:0:color"},
        {"keys", QJsonArray{QJsonObject{{"t", 0}, {"v", "#ff00aa88"}},
                            QJsonObject{{"t", 1}, {"v", "#ff00aa88"}}}}}};
    auto tracks = doc["tracks"].toArray();
    tracks.append(
        QJsonObject{{"target", "layer:base:angle"},
                    {"keys", QJsonArray{QJsonObject{{"t", 0}, {"v", 37}},
                                        QJsonObject{{"t", 1}, {"v", 37}}}}});
    doc["tracks"] = tracks;
    Phase2JiltvPaint reference(QStringLiteral("animated-ref"), {}, doc, {});
    JiltvPaint optimized(QStringLiteral("animated-opt"), {}, doc, {});
    for (int i = 0; i < 8; ++i)
    {
        const auto name = QStringLiteral("JilTV_%1:").arg(i);
        QFont font(QStringLiteral("Segoe UI"), 8 + i, QFont::Bold);
        const QFontMetricsF metrics(font);
        const QSizeF size(metrics.horizontalAdvance(name), metrics.height());
        const float dpr = i % 2 ? 1.25F : 2.F;
        const auto margins = reference.overflowMargins(1.F);
        const auto expected = reference
                                  .getNametagPixmap(name, font, Qt::white, size,
                                                    1.F, dpr, margins)
                                  .toImage();
        const auto actual = optimized
                                .getNametagPixmap(name, font, Qt::white, size,
                                                  1.F, dpr, margins)
                                .toImage();
        ASSERT_EQ(expected.size(), actual.size());
        QImage difference;
        EXPECT_EQ(compare(expected, actual, difference).maximum, 0);
    }
}

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    initResources();
    const int result = RUN_ALL_TESTS();
    std::fflush(nullptr);
    // Same lifetime constraint as the existing benchmark executable: static
    // paint caches own QPixmaps which must not outlive QApplication shutdown.
    std::_Exit(result);
}
