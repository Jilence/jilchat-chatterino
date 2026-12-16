// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

// Baseline benchmarks for a possible rewrite. They read a synthetic,
// deterministic corpus made by benchmarks/baseline/gen_corpus.py, so another
// implementation can run the exact same input.
//
//   JILCHAT_BENCH_CORPUS_DIR  folder with synthetic-a{0,25,50,100}.irc
//   JILCHAT_BENCH_IMAGE_DIR   folder with static-*.{png,webp}, anim-*.{gif,webp}
//
// Without these variables the benchmarks skip themselves.

#include "MessageBuilding.hpp"
#include "messages/Image.hpp"
#include "messages/layouts/MessageLayout.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/Message.hpp"
#include "messages/Selection.hpp"
#include "providers/colors/ColorProvider.hpp"
#include "providers/recentmessages/Impl.hpp"
#include "providers/seventv/paints/LinearGradientPaint.hpp"
#include "providers/seventv/paints/PaintDropShadow.hpp"
#include "providers/seventv/paints/RadialGradientPaint.hpp"
#include "providers/seventv/SeventvPaints.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"

#include <benchmark/benchmark.h>
#include <IrcMessage>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>

#include <memory>
#include <vector>

using namespace chatterino;
using namespace Qt::Literals;

namespace {

constexpr int LAYOUT_WIDTH = 400;
constexpr int PAINT_HEIGHT = 1080;

QString envDir(const char *name)
{
    return qEnvironmentVariable(name);
}

/// Reads one corpus file (one IRC line per line) into a recent-messages root
std::optional<QJsonObject> loadCorpus(int animatedPercent, qsizetype limit)
{
    auto dir = envDir("JILCHAT_BENCH_CORPUS_DIR");
    if (dir.isEmpty())
    {
        return std::nullopt;
    }
    QFile file(QDir(dir).filePath(u"synthetic-a%1.irc"_s.arg(animatedPercent)));
    if (!file.open(QFile::ReadOnly))
    {
        return std::nullopt;
    }
    QJsonArray lines;
    while (!file.atEnd() && lines.size() < limit)
    {
        auto line = QString::fromUtf8(file.readLine()).trimmed();
        if (!line.isEmpty())
        {
            lines.append(line);
        }
    }
    return QJsonObject{{u"messages"_s, lines}};
}

class BaselineApplication : public bench::MockMessageApplication
{
public:
    BaselineApplication()
        : windowManager(this->args, this->paths_, this->settings, this->theme,
                        this->fonts)
    {
    }

    WindowManager *getWindows() override
    {
        return &this->windowManager;
    }

    // name paints are looked up while painting
    SeventvPaints *getSeventvPaints() override
    {
        return &this->seventvPaints;
    }

    WindowManager windowManager;
    SeventvPaints seventvPaints;
};

/// Same channel set-up as the other message benchmarks ("nymn" 7TV emotes),
/// so emote names in the corpus resolve to static or animated emotes.
class CorpusBench
{
public:
    CorpusBench()
        : chan(std::make_shared<TwitchChannel>(u"nymn"_s))
    {
        auto doc = QFile(u":/bench/seventvemotes-nymn.json"_s);
        if (doc.open(QFile::ReadOnly))
        {
            auto json = QJsonDocument::fromJson(doc.readAll());
            this->chan->setSeventvEmotes(std::make_shared<const EmoteMap>(
                seventv::detail::parseEmotes(json.object()["emote_set"_L1]
                                                 .toObject()["emotes"_L1]
                                                 .toArray(),
                                             SeventvEmoteSetKind::Channel)));
        }
    }

    ~CorpusBench()
    {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    CorpusBench(const CorpusBench &) = delete;
    CorpusBench &operator=(const CorpusBench &) = delete;
    CorpusBench(CorpusBench &&) = delete;
    CorpusBench &operator=(CorpusBench &&) = delete;

    std::vector<MessagePtr> build(const QJsonObject &root)
    {
        auto parsed = recentmessages::detail::parseRecentMessages(root);
        auto built = recentmessages::detail::buildRecentMessages(
            parsed, this->chan.get());
        return built;
    }

    MessageLayoutContext layoutContext(const Message &msg, int width)
    {
        return {
            .messageColors = this->colors,
            .flags = this->app.windowManager.getWordFlags(),
            .width = width,
            .scale = 1,
            .imageScale = 1,
            .selectedChannel = this->chan.get(),
            .message = msg,
        };
    }

    BaselineApplication app;
    std::shared_ptr<TwitchChannel> chan;
    MessageColors colors;
};

constexpr qsizetype CORPUS_MESSAGES = 1000;

// --- Message parsing: raw IRC line -> Communi::IrcMessage ---------------------

void BM_Baseline_IrcParse(benchmark::State &state)
{
    auto root = loadCorpus(static_cast<int>(state.range(0)), CORPUS_MESSAGES);
    if (!root)
    {
        state.SkipWithError(
            "JILCHAT_BENCH_CORPUS_DIR not set or corpus missing");
        return;
    }
    CorpusBench bench;
    size_t count = 0;
    for (auto _ : state)
    {
        auto parsed = recentmessages::detail::parseRecentMessages(*root);
        count += parsed.size();
        for (auto *msg : parsed)
        {
            delete msg;
        }
    }
    state.SetItemsProcessed(static_cast<int64_t>(count));
}

// --- Processing: parse + MessageBuilder (emotes, badges, highlights) -------

void BM_Baseline_ParseAndBuild(benchmark::State &state)
{
    auto root = loadCorpus(static_cast<int>(state.range(0)), CORPUS_MESSAGES);
    if (!root)
    {
        state.SkipWithError(
            "JILCHAT_BENCH_CORPUS_DIR not set or corpus missing");
        return;
    }
    CorpusBench bench;
    size_t count = 0;
    for (auto _ : state)
    {
        auto built = bench.build(*root);
        count += built.size();
        benchmark::DoNotOptimize(built);
    }
    state.SetItemsProcessed(static_cast<int64_t>(count));
}

// --- Layout of freshly built messages (what a visible tab does) ------------

void BM_Baseline_Layout(benchmark::State &state)
{
    auto root = loadCorpus(static_cast<int>(state.range(0)), CORPUS_MESSAGES);
    if (!root)
    {
        state.SkipWithError(
            "JILCHAT_BENCH_CORPUS_DIR not set or corpus missing");
        return;
    }
    CorpusBench bench;
    auto built = bench.build(*root);
    size_t count = 0;
    for (auto _ : state)
    {
        for (const auto &msg : built)
        {
            MessageLayout layout(msg);
            layout.layout(bench.layoutContext(*msg, LAYOUT_WIDTH), false);
            benchmark::DoNotOptimize(layout.getHeight());
        }
        count += built.size();
    }
    state.SetItemsProcessed(static_cast<int64_t>(count));
}

// --- Tab switch proxy: re-layout of a full screen of messages at a new width

void BM_Baseline_RelayoutScreen(benchmark::State &state)
{
    auto root = loadCorpus(50, CORPUS_MESSAGES);
    if (!root)
    {
        state.SkipWithError(
            "JILCHAT_BENCH_CORPUS_DIR not set or corpus missing");
        return;
    }
    CorpusBench bench;
    auto built = bench.build(*root);
    std::vector<std::unique_ptr<MessageLayout>> layouts;
    for (const auto &msg : built)
    {
        layouts.push_back(std::make_unique<MessageLayout>(msg));
        layouts.back()->layout(bench.layoutContext(*msg, LAYOUT_WIDTH), false);
    }
    const auto onScreen =
        std::min<size_t>(static_cast<size_t>(state.range(0)), layouts.size());
    int width = LAYOUT_WIDTH;
    for (auto _ : state)
    {
        // alternate widths so every iteration has to lay out again
        width = width == LAYOUT_WIDTH ? LAYOUT_WIDTH + 1 : LAYOUT_WIDTH;
        for (size_t i = 0; i < onScreen; i++)
        {
            auto &l = layouts[layouts.size() - 1 - i];
            l->layout(bench.layoutContext(*l->getMessage(), width), false);
        }
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()) *
                            static_cast<int64_t>(onScreen));
}

// --- Paint: software rendering of laid-out messages into a QImage ----------

void BM_Baseline_Paint(benchmark::State &state)
{
    auto root = loadCorpus(static_cast<int>(state.range(0)), 200);
    if (!root)
    {
        state.SkipWithError(
            "JILCHAT_BENCH_CORPUS_DIR not set or corpus missing");
        return;
    }
    CorpusBench bench;
    bench.colors.applyTheme(&bench.app.theme, false, 255);
    auto built = bench.build(*root);
    std::vector<std::unique_ptr<MessageLayout>> layouts;
    for (const auto &msg : built)
    {
        layouts.push_back(std::make_unique<MessageLayout>(msg));
        layouts.back()->layout(bench.layoutContext(*msg, LAYOUT_WIDTH), false);
    }

    QImage target(LAYOUT_WIDTH, PAINT_HEIGHT,
                  QImage::Format_ARGB32_Premultiplied);
    Selection selection;
    MessagePreferences prefs;
    size_t painted = 0;
    for (auto _ : state)
    {
        target.fill(Qt::black);
        QPainter painter(&target);
        int y = 0;
        for (size_t i = 0; i < layouts.size() && y < PAINT_HEIGHT; i++)
        {
            auto &l = layouts[i];
            // no cached pixmap: measure the real draw every frame
            l->invalidateBuffer();
            MessagePaintContext ctx{
                .painter = painter,
                .selection = selection,
                .colorProvider = ColorProvider::instance(),
                .messageColors = bench.colors,
                .preferences = prefs,
                .canvasWidth = LAYOUT_WIDTH,
                .y = y,
                .messageIndex = i,
            };
            auto res = l->paint(ctx);
            benchmark::DoNotOptimize(res);
            y += l->getHeight();
            painted++;
        }
    }
    state.SetItemsProcessed(static_cast<int64_t>(painted));
    state.counters["frames_per_s"] = benchmark::Counter(
        static_cast<double>(state.iterations()), benchmark::Counter::kIsRate);
}

// --- Emote decoding: the real readFrames path --------------------------------

void decodeImages(benchmark::State &state, const QString &pattern)
{
    auto dir = envDir("JILCHAT_BENCH_IMAGE_DIR");
    if (dir.isEmpty())
    {
        state.SkipWithError("JILCHAT_BENCH_IMAGE_DIR not set");
        return;
    }
    std::vector<QByteArray> blobs;
    for (const auto &info :
         QDir(dir).entryInfoList({pattern}, QDir::Files, QDir::Name))
    {
        QFile f(info.filePath());
        if (f.open(QFile::ReadOnly))
        {
            blobs.push_back(f.readAll());
        }
    }
    if (blobs.empty())
    {
        state.SkipWithError("no images match");
        return;
    }
    int64_t frames = 0;
    int64_t bytes = 0;
    for (auto _ : state)
    {
        for (auto &blob : blobs)
        {
            QBuffer buf(&blob);
            buf.open(QIODevice::ReadOnly);
            QImageReader reader(&buf);
            auto parsed =
                chatterino::detail::readFrames(reader, Url{u"bench"_s});
            frames += parsed.size();
            bytes += blob.size();
            benchmark::DoNotOptimize(parsed);
        }
    }
    state.SetItemsProcessed(frames);
    state.SetBytesProcessed(bytes);
    state.counters["images"] = static_cast<double>(blobs.size());
}

void BM_Baseline_DecodeStatic(benchmark::State &state)
{
    decodeImages(state, u"static-*"_s);
}

void BM_Baseline_DecodeAnimated(benchmark::State &state)
{
    decodeImages(state, u"anim-*"_s);
}

// --- Paints (7TV-style gradients) on usernames --------------------------------

void BM_Baseline_PaintNametag(benchmark::State &state)
{
    BaselineApplication app;  // paints read settings and the theme
    const bool radial = state.range(0) == 1;
    const bool shadow = state.range(1) == 1;
    std::vector<PaintDropShadow> shadows;
    if (shadow)
    {
        shadows.emplace_back(0.F, 0.F, 4.F, QColor(255, 0, 255), true);
    }
    QGradientStops stops{{0.0, QColor(255, 80, 80)},
                         {0.5, QColor(80, 255, 80)},
                         {1.0, QColor(80, 80, 255)}};
    std::unique_ptr<Paint> paint;
    if (radial)
    {
        paint = std::make_unique<RadialGradientPaint>(
            u"bench"_s, u"bench-radial"_s, stops, false, shadows);
    }
    else
    {
        paint = std::make_unique<LinearGradientPaint>(
            u"bench"_s, u"bench-linear"_s, std::nullopt, stops, true, 45.F,
            shadows);
    }
    QFont font(u"Segoe UI"_s, 10, QFont::Bold);
    // a new name every time: keep pixmap caches from hiding the work
    int i = 0;
    for (auto _ : state)
    {
        auto pix = paint->getNametagPixmap(
            u"BenchUser%1"_s.arg(i++), font, QColor(200, 100, 50),
            QSizeF(90, 18), 1.F, 1.F, paint->overflowMargins(1.F));
        benchmark::DoNotOptimize(pix);
    }
    state.SetItemsProcessed(static_cast<int64_t>(state.iterations()));
}

}  // namespace

BENCHMARK(BM_Baseline_IrcParse)
    ->Arg(0)
    ->Arg(50)
    ->Arg(100)
    ->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_Baseline_ParseAndBuild)
    ->Arg(0)
    ->Arg(25)
    ->Arg(50)
    ->Arg(100)
    ->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Baseline_Layout)
    ->Arg(0)
    ->Arg(50)
    ->Arg(100)
    ->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Baseline_RelayoutScreen)
    ->Arg(25)
    ->Arg(60)
    ->Arg(150)
    ->Unit(benchmark::kMicrosecond);
BENCHMARK(BM_Baseline_Paint)
    ->Arg(0)
    ->Arg(50)
    ->Arg(100)
    ->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Baseline_DecodeStatic)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Baseline_DecodeAnimated)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_Baseline_PaintNametag)
    ->Args({0, 0})
    ->Args({0, 1})
    ->Args({1, 0})
    ->Args({1, 1})
    ->Unit(benchmark::kMicrosecond);
