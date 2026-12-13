// Rust (jiltv-core) vs C++ A/B benchmarks. Separate executable
// (jiltv-core-benchmark) so the baseline benchmark stays unchanged.
// Corpus: JILCHAT_BENCH_CORPUS_DIR/synthetic-a50.irc.

#include "messages/Emote.hpp"
#include "providers/jiltv/JiltvEmoteIndex.hpp"

#include "irc_scan_cpp.hpp"
#include "ircmessage_p.h"

#include <benchmark/benchmark.h>
#include <IrcMessage>
#include <QCoreApplication>
#include <QFile>

using namespace chatterino;
using Communi::IrcMessageData;

namespace {

const std::vector<QByteArray> &corpus()
{
    static const auto lines = [] {
        std::vector<QByteArray> out;
        QFile file(qEnvironmentVariable("JILCHAT_BENCH_CORPUS_DIR") +
                   "/synthetic-a50.irc");
        if (file.open(QIODevice::ReadOnly))
        {
            for (const auto &line : file.readAll().split('\n'))
            {
                if (!line.trimmed().isEmpty())
                {
                    out.push_back(line.trimmed());
                }
            }
        }
        return out;
    }();
    return lines;
}

template <typename Scan>
void scanAll(benchmark::State &state, Scan scan)
{
    const auto &lines = corpus();
    if (lines.empty())
    {
        state.SkipWithError("JILCHAT_BENCH_CORPUS_DIR not set");
        return;
    }
    std::array<JiltvIrcTag, 64> tags;
    std::array<JiltvSpan, 64> params;
    for (auto _ : state)
    {
        for (const auto &line : lines)
        {
            JiltvIrcLine out;
            benchmark::DoNotOptimize(
                scan(reinterpret_cast<const uint8_t *>(line.constData()),
                     size_t(line.size()), &out, tags.data(), 64, params.data(),
                     64));
            benchmark::DoNotOptimize(out);
        }
    }
    state.SetItemsProcessed(int64_t(state.iterations() * lines.size()));
}

void BM_IrcScan_Cpp(benchmark::State &state)
{
    scanAll(state, &jiltv::ircScanCpp);
}
BENCHMARK(BM_IrcScan_Cpp);

#ifdef JILTV_CORE_ENABLED
void BM_IrcScan_Rust(benchmark::State &state)
{
    scanAll(state, &jiltv_irc_scan);
}
BENCHMARK(BM_IrcScan_Rust);
#endif

/// line -> IrcMessageData -> QVariantMap tags (what the app reads)
template <typename Parse>
void parseAll(benchmark::State &state, Parse parse)
{
    const auto &lines = corpus();
    if (lines.empty())
    {
        state.SkipWithError("JILCHAT_BENCH_CORPUS_DIR not set");
        return;
    }
    for (auto _ : state)
    {
        for (const auto &line : lines)
        {
            auto data = parse(line);
            benchmark::DoNotOptimize(data.tagMap());
        }
    }
    state.SetItemsProcessed(int64_t(state.iterations() * lines.size()));
}

void BM_IrcData_Libcommuni(benchmark::State &state)
{
    parseAll(state, &IrcMessageData::fromDataLegacy);
}
BENCHMARK(BM_IrcData_Libcommuni)->Unit(benchmark::kMicrosecond);

void BM_IrcData_Spans(benchmark::State &state)
{
    state.SetLabel(IrcMessageData::usesRustScanner() ? "rust" : "cpp");
    parseAll(state, &IrcMessageData::fromData);
}
BENCHMARK(BM_IrcData_Spans)->Unit(benchmark::kMicrosecond);

/// the full libcommuni message object, as the app creates it
void BM_IrcMessage_Full(benchmark::State &state)
{
    const auto &lines = corpus();
    if (lines.empty())
    {
        state.SkipWithError("JILCHAT_BENCH_CORPUS_DIR not set");
        return;
    }
    state.SetLabel(IrcMessageData::usesRustScanner() ? "rust" : "cpp");
    for (auto _ : state)
    {
        for (const auto &line : lines)
        {
            std::unique_ptr<Communi::IrcMessage> msg(
                Communi::IrcMessage::fromData(line, nullptr));
            benchmark::DoNotOptimize(msg->tags().raw().size());
            benchmark::DoNotOptimize(msg->parameters().size());
        }
    }
    state.SetItemsProcessed(int64_t(state.iterations() * lines.size()));
}
BENCHMARK(BM_IrcMessage_Full)->Unit(benchmark::kMicrosecond);

/// emote lookups for every word of the corpus messages against a
/// 1000-emote set (~5 % of words hit)
void emoteLookups(benchmark::State &state, bool rust)
{
    const auto &lines = corpus();
    if (lines.empty())
    {
        state.SkipWithError("JILCHAT_BENCH_CORPUS_DIR not set");
        return;
    }
    auto map = std::make_shared<EmoteMap>();
    for (int i = 0; i < 1000; ++i)
    {
        const auto name = QStringLiteral("jilEmote%1").arg(i);
        map->emplace(EmoteName{name}, std::make_shared<const Emote>(
                                          Emote{.name = EmoteName{name}}));
    }
    std::vector<QString> words;
    int n = 0;
    for (const auto &line : lines)
    {
        const auto at = line.indexOf(" :", line.indexOf(" PRIVMSG "));
        if (at < 0)
        {
            continue;
        }
        for (const auto &word : QString::fromUtf8(line.mid(at + 2)).split(' '))
        {
            words.push_back(++n % 20 == 0 ? QStringLiteral("jilEmote%1").arg(n % 1000)
                                          : word);
        }
    }
    std::shared_ptr<const EmoteMap> shared = map;
    const auto lookup = JiltvEmoteLookup::of(shared);
    if (rust != JiltvEmoteLookup::usesRust())
    {
        state.SkipWithError("run with JILTV_CORE_EMOTES=cpp for the map side");
        return;
    }
    for (auto _ : state)
    {
        for (const auto &word : words)
        {
            benchmark::DoNotOptimize(lookup->find(EmoteNameView{word}));
        }
    }
    state.SetItemsProcessed(int64_t(state.iterations() * words.size()));
}

void BM_EmoteLookup_Rust(benchmark::State &state)
{
    emoteLookups(state, true);
}
BENCHMARK(BM_EmoteLookup_Rust)->Unit(benchmark::kMicrosecond);

void BM_EmoteLookup_StdMap(benchmark::State &state)
{
    emoteLookups(state, false);
}
BENCHMARK(BM_EmoteLookup_StdMap)->Unit(benchmark::kMicrosecond);



}  // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    benchmark::Initialize(&argc, argv);
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return 0;
}
