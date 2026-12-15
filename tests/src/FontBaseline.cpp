// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"
#include "messages/MessageElement.hpp"
#include "mocks/BaseApplication.hpp"
#include "providers/jiltv/JiltvPaint.hpp"
#include "singletons/Resources.hpp"

#include <gtest/gtest.h>
#include <QApplication>
#include <QFontMetricsF>
#include <QImage>
#include <QJsonArray>
#include <QPainter>

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace chatterino;

namespace {
QRect inkBounds(const QImage &image)
{
    QRect bounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(image.pixel(x, y)) > 32)
                bounds |= QRect(x, y, 1, 1);
    return bounds;
}
}  // namespace

TEST(FontBaseline, PlainAndPaintedNamesShareBaseline)
{
    mock::BaseApplication app;
    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(22);
    const QFontMetricsF metrics(font);
    JiltvPaint paint(
        QStringLiteral("baseline"), {},
        {{"layers",
          QJsonArray{QJsonObject{
              {"id", "base"}, {"kind", "solid"}, {"color", "#ffffffff"}}}}},
        {});
    // The font's descent can exceed the normal chat font's descent. The
    // layout then supplies a box shorter than metrics.height(). This must
    // not switch an unpainted name to a different vertical alignment.
    for (const qreal height :
         {std::ceil(metrics.height()) - 4, std::ceil(metrics.height()),
          std::ceil(metrics.height()) + 6})
        for (const qreal shift : {-2.5, 0.0, 3.0})
            for (const qreal dpr : {1.0, 1.25, 2.0})
            {
                SCOPED_TRACE(::testing::Message()
                             << "height=" << height << " shift=" << shift
                             << " dpr=" << dpr);
                QString text = QStringLiteral("Jilence itsjannis");
                const QSizeF size(220, height);
                TextElement creator(text, MessageElementFlag::Text);
                TextLayoutElement plain(
                    creator, text, size, Qt::white, FontStyle::ChatUsername,
                    MessageColor::Text, 1.F, static_cast<float>(dpr));
                plain.setPosition({20, 20});
                plain.setFontOverride(font, shift);
                const QSize pixels = (QSizeF(280, 100) * dpr).toSize();
                QImage actual(pixels, QImage::Format_ARGB32_Premultiplied);
                actual.setDevicePixelRatio(dpr);
                actual.fill(Qt::transparent);
                {
                    QPainter p(&actual);
                    MessageColors colors;
                    static_cast<MessageLayoutElement &>(plain).paint(p, colors);
                }
                QImage expected(pixels, QImage::Format_ARGB32_Premultiplied);
                expected.setDevicePixelRatio(dpr);
                expected.fill(Qt::transparent);
                {
                    QPainter p(&expected);
                    const QMarginsF margins(12, 12, 12, 12);
                    const auto name = paint.getNametagPixmap(
                        text, font, Qt::white, size, 1.F,
                        static_cast<float>(dpr), margins);
                    p.drawPixmap(QPointF(8, 8 + shift), name);
                }
                const auto actualInk = inkBounds(actual);
                const auto expectedInk = inkBounds(expected);
                ASSERT_FALSE(actualInk.isEmpty());
                ASSERT_FALSE(expectedInk.isEmpty());
                EXPECT_NEAR(actualInk.top(), expectedInk.top(), 1);
                EXPECT_NEAR(actualInk.bottom(), expectedInk.bottom(), 1);
            }
}

int main(int argc, char **argv)
{
    QApplication qt(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    initResources();
    const auto result = RUN_ALL_TESTS();
    std::fflush(nullptr);
    std::_Exit(result);  // Static paint caches own QPixmaps.
}
