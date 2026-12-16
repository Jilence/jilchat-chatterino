#include "irc_scan_cpp.hpp"
#include "ircmessage_p.h"
#include "messages/Emote.hpp"
#include "providers/jiltv/JiltvEmoteIndex.hpp"
#include "Test.hpp"

#include <QStringList>

#include <random>

using namespace chatterino;
using Communi::IrcMessageData;

namespace {

const QStringList LINES = {
    "",
    "PING",
    "PING :tmi.twitch.tv",
    ":tmi.twitch.tv 001 justinfan :Welcome, GLHF!",
    "@badge-info=subscriber/48;badges=subscriber/48,sub-gifter/"
    "50;color=#FF7F50;"
    "display-name=BenchUser3956;emotes=28087:80-86/41:88-95;first-msg=0;flags=;"
    "id=a1214c41;mod=0;room-id=62300805;subscriber=1;tmi-sent-ts=1767225600000;"
    "turbo=0;user-id=100003956;user-type= :benchuser3956!benchuser3956@"
    "benchuser3956.tmi.twitch.tv PRIVMSG #nymn :make down https://example.com "
    "WutFace Kreygasm",
    "@a=b\\sc\\:d;e;f= :x PRIVMSG #c :msg",
    "@;; CMD",
    "@ CMD",
    "@",
    ": CMD",
    "CMD  a  b :",
    "CMD a b :c d :e",
    "@a=1;a=2;time=2026-01-01T00:00:00.000Z CMD",
    "@display-name=日本語 :n!n@n PRIVMSG #c :こんにちは 🎉",
};

std::vector<QByteArray> testLines()
{
    std::vector<QByteArray> lines;
    for (const auto &line : LINES)
    {
        lines.push_back(line.toUtf8());
    }
    std::mt19937 rng(1234);
    const QByteArray alphabet = "@:; =ab\\";
    for (int i = 0; i < 20000; ++i)
    {
        QByteArray line;
        const auto len = rng() % 24;
        for (unsigned j = 0; j < len; ++j)
        {
            line += alphabet[rng() % alphabet.size()];
        }
        lines.push_back(line);
    }
    // more tags and params than the fast path's buffers: legacy fallback
    QByteArray many = "@";
    for (int i = 0; i < 100; ++i)
    {
        many += "k" + QByteArray::number(i) + "=v;";
    }
    many += " CMD";
    for (int i = 0; i < 100; ++i)
    {
        many += " p" + QByteArray::number(i);
    }
    lines.push_back(many);
    return lines;
}

}  // namespace

TEST(JiltvCore, FastParseMatchesLibcommuni)
{
    for (const auto &line : testLines())
    {
        const auto fast = IrcMessageData::fromData(line);
        const auto legacy = IrcMessageData::fromDataLegacy(line);
        ASSERT_EQ(fast.content, legacy.content);
        ASSERT_EQ(fast.prefix, legacy.prefix) << line.toStdString();
        ASSERT_EQ(fast.prefix.isNull(), legacy.prefix.isNull());
        ASSERT_EQ(fast.command, legacy.command) << line.toStdString();
        ASSERT_EQ(fast.params, legacy.params) << line.toStdString();
        ASSERT_EQ(fast.hasTags(), legacy.hasTags());
        ASSERT_EQ(fast.tagMap(), legacy.tagMap()) << line.toStdString();
        ASSERT_EQ(fast.tagValue("time"), legacy.tagValue("time"));
        ASSERT_EQ(fast.tagValue("a"), legacy.tagValue("a"));
    }
}

#ifdef JILTV_CORE_ENABLED
TEST(JiltvCore, RustScannerMatchesCpp)
{
    ASSERT_EQ(jiltv_core_abi_version(), JILTV_CORE_ABI_VERSION);
    for (const auto &line : testLines())
    {
        std::array<JiltvIrcTag, 16> rustTags{}, cppTags{};
        std::array<JiltvSpan, 16> rustParams{}, cppParams{};
        JiltvIrcLine rust{}, cpp{};
        const auto *data = reinterpret_cast<const uint8_t *>(line.constData());
        const auto len = static_cast<size_t>(line.size());
        ASSERT_EQ(jiltv_irc_scan(data, len, &rust, rustTags.data(), 16,
                                 rustParams.data(), 16),
                  jiltv::ircScanCpp(data, len, &cpp, cppTags.data(), 16,
                                    cppParams.data(), 16));
        ASSERT_EQ(std::memcmp(&rust, &cpp, sizeof(rust)), 0);
        for (uint32_t i = 0; i < std::min<uint32_t>(rust.tag_count, 16); ++i)
        {
            ASSERT_EQ(rustTags[i].key.start, cppTags[i].key.start);
            ASSERT_EQ(rustTags[i].key.len, cppTags[i].key.len);
            ASSERT_EQ(rustTags[i].value.start, cppTags[i].value.start);
            ASSERT_EQ(rustTags[i].value.len, cppTags[i].value.len);
            ASSERT_EQ(rustTags[i].has_value, cppTags[i].has_value);
        }
        for (uint32_t i = 0; i < std::min<uint32_t>(rust.param_count, 16); ++i)
        {
            ASSERT_EQ(rustParams[i].start, cppParams[i].start);
            ASSERT_EQ(rustParams[i].len, cppParams[i].len);
        }
    }
}

TEST(JiltvCore, ScanRejectsInvalidArguments)
{
    JiltvIrcLine line{};
    ASSERT_EQ(jiltv_irc_scan(nullptr, 4, &line, nullptr, 0, nullptr, 0),
              JILTV_ERR_INVALID);
    ASSERT_EQ(jiltv_irc_scan(reinterpret_cast<const uint8_t *>("PING"), 4,
                             nullptr, nullptr, 0, nullptr, 0),
              JILTV_ERR_INVALID);
}
#endif

TEST(JiltvCore, EmoteLookupMatchesMap)
{
    auto map = std::make_shared<EmoteMap>();
    QStringList names;
    for (int i = 0; i < 3000; ++i)
    {
        names.append("jil" + QString::number(i));
    }
    names.append({"🎉party", "日本", "KEKW", "x"});
    for (const auto &name : names)
    {
        map->emplace(EmoteName{name}, std::make_shared<const Emote>(
                                          Emote{.name = EmoteName{name}}));
    }
    std::shared_ptr<const EmoteMap> shared = map;
    const auto lookup = JiltvEmoteLookup::of(shared);
    ASSERT_EQ(JiltvEmoteLookup::of(shared), lookup) << "cached per map";

    for (const auto &name : names)
    {
        const auto emote = lookup->find(EmoteNameView{name});
        ASSERT_NE(emote, nullptr) << name.toStdString();
        ASSERT_EQ(emote, shared->at(EmoteName{name}));
    }
    for (const QString miss : {"", "kekw", "jil3000", "🎉", "x "})
    {
        ASSERT_EQ(lookup->find(EmoteNameView{miss}), nullptr);
    }
    // a substring view of a longer string
    const QString text = "say KEKW now";
    ASSERT_NE(lookup->find(EmoteNameView{QStringView(text).sliced(4, 4)}),
              nullptr);
}

namespace {

std::shared_ptr<const EmoteMap> mapOf(const QString &name)
{
    auto map = std::make_shared<EmoteMap>();
    map->emplace(EmoteName{name}, std::make_shared<const Emote>(Emote{}));
    return map;
}

}  // namespace

TEST(JiltvCore, EmoteLookupFollowsNewMaps)
{
    auto first = mapOf("a");
    const auto lookup = JiltvEmoteLookup::of(first);
    ASSERT_NE(lookup->find(EmoteNameView{QStringLiteral("a")}), nullptr);
    first.reset();
    // the lookup keeps its map alive by itself
    ASSERT_NE(lookup->find(EmoteNameView{QStringLiteral("a")}), nullptr);

    auto second = mapOf("b");
    const auto other = JiltvEmoteLookup::of(second);
    ASSERT_EQ(other->find(EmoteNameView{QStringLiteral("a")}), nullptr);
    ASSERT_NE(other->find(EmoteNameView{QStringLiteral("b")}), nullptr);
    ASSERT_EQ(JiltvEmoteLookup::of(nullptr), nullptr);

    // replaced maps leave the cache instead of piling up
    const auto before = JiltvEmoteLookup::cachedCount();
    for (int i = 0; i < 100; ++i)
    {
        auto temporary = mapOf("t" + QString::number(i));
        JiltvEmoteLookup::of(temporary);
    }
    ASSERT_LE(JiltvEmoteLookup::cachedCount(), before + 40);

    JiltvEmoteScope scope{.channel = other};
    ASSERT_EQ(scope.personalEmote(EmoteNameView{QStringLiteral("b")}), nullptr);
    ASSERT_NE(scope.channelEmote(EmoteNameView{QStringLiteral("b")}), nullptr);
}
