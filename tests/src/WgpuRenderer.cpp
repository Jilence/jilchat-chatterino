#ifdef CHATTERINO_WGPU_CHAT
#    include "messages/layouts/MessagePaintRecorder.hpp"
#    include "mocks/BaseApplication.hpp"
#    include "providers/jiltv/JiltvGpuPaint.hpp"
#    include "providers/jiltv/JiltvPaint.hpp"
#    include "util/AnimatedPaintTick.hpp"
#    include "widgets/helper/WgpuChatSurface.hpp"

#    include <gtest/gtest.h>
#    include <QFontMetricsF>
#    include <QJsonArray>
#    include <QJsonObject>
#    include <QPainter>
#    include <QPainterPath>

#    include <algorithm>
#    include <cstdio>

using namespace chatterino;

namespace {

struct Delta {
    int maximum = 0;
    int pixels = 0;
};

Delta compare(const QImage &a, const QImage &b)
{
    Delta d;
    if (a.size() != b.size())
        return {255, a.width() * a.height()};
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

QImage raster(QSize size, qreal dpr,
              const std::function<void(QPainter &)> &draw)
{
    QImage image((QSizeF(size) * dpr).toSize(),
                 QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter p(&image);
    draw(p);
    return image;
}

QImage gpu(QSize size, qreal dpr, const std::function<void(QPainter &)> &draw)
{
    return WgpuChatSurface::renderOffscreen(size, dpr, draw);
}

QImage sprite(int w, int h, qreal dpr)
{
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            image.setPixel(
                x, y,
                qPremultiply(qRgba((x * 37) & 255, (y * 53) & 255,
                                   (x * y) & 255, (x + y) % 3 ? 255 : 120)));
    image.setDevicePixelRatio(dpr);
    return image;
}

#    define REQUIRE_GPU()                                    \
        if (gpu(QSize(4, 4), 1, [](QPainter &) {}).isNull()) \
        {                                                    \
            GTEST_SKIP() << "no wgpu adapter";               \
        }

}  // namespace

TEST(WgpuRenderer, SolidsImagesAndShapesMatchRaster)
{
    REQUIRE_GPU();
    const QSize size(160, 90);
    for (qreal dpr : {1.0, 1.5, 2.0})
    {
        SCOPED_TRACE(dpr);
        const auto solids = [](QPainter &p) {
            p.fillRect(QRect(0, 0, 160, 90), QColor(24, 26, 31));
            p.fillRect(QRect(3, 4, 50, 20), QColor(200, 30, 90, 140));
            p.fillRect(QRectF(10.5, 30.25, 40.5, 11.75), QColor(30, 200, 90));
            p.fillRect(QRect(0, 60, 160, 1), QColor(255, 255, 255, 40));
        };
        auto d = compare(raster(size, dpr, solids), gpu(size, dpr, solids));
        EXPECT_EQ(d.maximum, 0) << "solids";

        const QPixmap pm =
            QPixmap::fromImage(sprite(int(28 * dpr), int(28 * dpr), dpr));
        const auto images = [&](QPainter &p) {
            p.fillRect(QRect(0, 0, 160, 90), QColor(24, 26, 31));
            p.drawPixmap(QPoint(7, 9), pm);
            p.setOpacity(0.5);
            p.drawPixmap(QPoint(60, 9), pm);
        };
        d = compare(raster(size, dpr, images), gpu(size, dpr, images));
        EXPECT_LE(d.maximum, 1) << "images 1:1";

        const auto shapes = [](QPainter &p) {
            p.fillRect(QRect(0, 0, 160, 90), QColor(24, 26, 31));
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(90, 160, 255));
            p.drawRoundedRect(QRectF(10, 10, 60, 24), 6, 6);
            p.setBrush(QColor(255, 200, 0, 180));
            p.drawEllipse(QRectF(80, 12, 30, 30));
            p.setPen(QPen(QColor(255, 255, 255), 1.5));
            p.drawLine(QPointF(10, 70), QPointF(150, 80));
        };
        d = compare(raster(size, dpr, shapes), gpu(size, dpr, shapes));
        EXPECT_LE(d.maximum, 1) << "shapes";
    }
}

TEST(WgpuRenderer, TextMatchesRaster)
{
    REQUIRE_GPU();
    const QSize size(320, 60);
    for (qreal dpr : {1.0, 1.5, 2.0})
        for (int px : {12, 13, 17})
        {
            SCOPED_TRACE(
                QStringLiteral("dpr %1 px %2").arg(dpr).arg(px).toStdString());
            const auto text = [px](QPainter &p) {
                p.fillRect(QRect(0, 0, 320, 60), QColor(24, 26, 31));
                QFont font(QStringLiteral("Segoe UI"));
                font.setPixelSize(px);
                p.setFont(font);
                p.setPen(QColor(230, 230, 235));
                p.drawText(QPointF(4.0, 20.0),
                           QStringLiteral(
                               "Wiiiii: hello chat, KEKW 123 \xe2\x9c\x93"));
                font.setBold(true);
                p.setFont(font);
                p.setPen(QColor(153, 85, 204));
                p.drawText(QPointF(5.5, 45.25),
                           QStringLiteral("JilUser_42 xyz"));
            };
            const auto r = raster(size, dpr, text);
            const auto g = gpu(size, dpr, text);
            const auto d = compare(r, g);
            std::printf("text dpr %.2f px %d: max %d, pixels %d\n", dpr, px,
                        d.maximum, d.pixels);
            if (qEnvironmentVariableIsSet("JILCHAT_WGPU_TEST_DUMP"))
            {
                const auto dir = qEnvironmentVariable("JILCHAT_WGPU_TEST_DUMP");
                r.save(QStringLiteral("%1/text-%2-%3-raster.png")
                           .arg(dir)
                           .arg(dpr)
                           .arg(px));
                g.save(QStringLiteral("%1/text-%2-%3-gpu.png")
                           .arg(dir)
                           .arg(dpr)
                           .arg(px));
            }
            // glyph placement and coverage are qt's own; qt blends subpixel
            // text gamma-corrected, the gpu linearly: edges differ slightly
            EXPECT_LE(d.maximum, 12);
        }
}

TEST(WgpuRenderer, RecordedContentReplaysExactly)
{
    REQUIRE_GPU();
    const QSize size(200, 120);
    const auto content = [](QPainter &p) {
        p.fillRect(QRect(0, 0, 200, 30), QColor(40, 40, 50));
        QFont font(QStringLiteral("Segoe UI"));
        font.setPixelSize(13);
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(QPointF(4, 19), QStringLiteral("recorded message"));
    };
    for (qreal dpr : {1.0, 1.5, 2.0})
    {
        std::unique_ptr<MessageRecording> recording;
        const auto at = [&](int y, bool reuse) {
            return [&, y, reuse](QPainter &p) {
                auto *recorder =
                    dynamic_cast<MessagePaintRecorder *>(p.device());
                ASSERT_NE(recorder, nullptr);
                if (reuse && recording && recorder->replay(recording.get(), y))
                    return;
                recording = recorder->record(QRectF(0, y, 200, 30), [&] {
                    p.save();
                    p.translate(0, std::round(y * dpr) / dpr);
                    content(p);
                    p.restore();
                });
            };
        };
        const auto first = gpu(size, dpr, at(10, false));
        ASSERT_FALSE(first.isNull());
        const auto replayed = gpu(size, dpr, at(57, true));
        const auto fresh = gpu(size, dpr, at(57, false));
        EXPECT_EQ(compare(replayed, fresh).maximum, 0) << dpr;
    }
}

TEST(WgpuRenderer, JiltvDecorationsMatchEmulator)
{
    REQUIRE_GPU();
    mock::BaseApplication app;
    QJsonArray stops{QJsonObject{{"pos", 0}, {"color", "#ff2200"}},
                     QJsonObject{{"pos", 50}, {"color", "#22ccff"}},
                     QJsonObject{{"pos", 100}, {"color", "#aa00ff"}}};
    QJsonObject doc{
        {"duration", 2},
        {"layers", QJsonArray{QJsonObject{{"id", "base"},
                                          {"kind", "solid"},
                                          {"color", "#30405080"}},
                              QJsonObject{{"id", "a"},
                                          {"kind", "linear"},
                                          {"space", "oklch"},
                                          {"angle", 37},
                                          {"repeat", "repeat"},
                                          {"stops", stops}}}},
        {"tracks",
         QJsonArray{QJsonObject{
             {"target", "paint:rotation"},
             {"keys", QJsonArray{QJsonObject{{"t", 0}, {"v", 0}},
                                 QJsonObject{{"t", 1}, {"v", 360}}}}}}}};
    JiltvPaint paint(QStringLiteral("wgpu-decoration"), {}, doc, {});
    int compared = 0;
    for (qreal dpr : {1.0, 1.25, 2.0})
        for (qint64 tick : {0, 13, 41})
        {
            animatedPaintTickOverride() = tick;
            QFont font(QStringLiteral("Segoe UI"), 13, QFont::Bold);
            const QString text = QStringLiteral("JilUser:");
            const QFontMetricsF metrics(font);
            const QSizeF nameSize(metrics.horizontalAdvance(text),
                                  metrics.height());
            const auto gpuLayers = paint.getGpuNametagLayers(
                text, font, QColor(153, 85, 204), nameSize, 1.F, float(dpr),
                paint.overflowMargins(1.F));
            ASSERT_TRUE(gpuLayers.has_value());
            const auto frame = jiltv::gpuFrameFor(gpuLayers->name.cacheKey());
            ASSERT_TRUE(frame);
            QImage emulated = jiltv::emulateGpuFrame(*frame);
            emulated.setDevicePixelRatio(dpr);
            const QSize size(160, 40);
            const QPointF at(6, 5);
            const auto expected = raster(size, dpr, [&](QPainter &p) {
                p.drawImage(at, emulated);
            });
            const auto rendered = gpu(size, dpr, [&](QPainter &p) {
                p.drawPixmap(at, gpuLayers->name);
            });
            const auto d = compare(expected, rendered);
            EXPECT_EQ(d.maximum, 0) << "dpr " << dpr << " tick " << tick;
            ++compared;
        }
    animatedPaintTickOverride().reset();
    std::printf("wgpu decoration frames compared: %d\n", compared);
}

#endif
