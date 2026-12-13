// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "../../tests/reference/phase2-jiltv/Phase2JiltvPaint.hpp"
#include "mocks/BaseApplication.hpp"
#include "providers/jiltv/JiltvPaint.hpp"

#include <benchmark/benchmark.h>
#include <QFontMetricsF>
#include <QJsonArray>

using namespace chatterino;

namespace {

template <typename PaintType>
void coldPaint(benchmark::State &state)
{
    mock::BaseApplication app;
    const QStringList kinds{"linear", "radial", "conic"};
    const QJsonObject layer{
        {"id", "base"},
        {"kind", kinds[state.range(0)]},
        {"space", "oklch"},
        {"angle", 37},
        {"stops",
         QJsonArray{QJsonObject{{"pos", 0}, {"color", "#ff220080"}},
                    QJsonObject{{"pos", 50}, {"color", "#fafafaff"}},
                    QJsonObject{{"pos", 100}, {"color", "#2200ffff"}}}}};
    PaintType paint(QStringLiteral("bench"), {},
                    QJsonObject{{"layers", QJsonArray{layer}}}, {});
    QFont font(QStringLiteral("Segoe UI"), 12, QFont::Bold);
    uint64_t index = 0;
    for (auto _ : state)
    {
        const auto text = QStringLiteral("JilTV_User_%1").arg(index++);
        auto pixmap = paint.getNametagPixmap(text, font, Qt::white, {160, 24},
                                             1.F, 1.F, {});
        benchmark::DoNotOptimize(pixmap);
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_Phase3_PaintReference(benchmark::State &state)
{
    coldPaint<Phase2JiltvPaint>(state);
}
void BM_Phase3_PaintOptimized(benchmark::State &state)
{
    coldPaint<JiltvPaint>(state);
}

}  // namespace

BENCHMARK(BM_Phase3_PaintReference)
    ->Arg(0)
    ->Arg(1)
    ->Arg(2)
    ->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_Phase3_PaintOptimized)
    ->Arg(0)
    ->Arg(1)
    ->Arg(2)
    ->Unit(benchmark::kMicrosecond);
