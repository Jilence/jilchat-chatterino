// JilChat additions to libcommuni's IrcMessageData (see cmake/LibCommuni.cmake):
// tags are kept as spans into the raw line instead of a QMap of copies.

#include "ircmessage_p.h"

#include "irc_scan_cpp.hpp"

#include <QByteArrayView>

#include <array>
#include <cstdlib>
#include <cstring>

IRC_BEGIN_NAMESPACE

namespace {

using ScanFn = int32_t (*)(const uint8_t *, size_t, JiltvIrcLine *,
                           JiltvIrcTag *, uint32_t, JiltvSpan *, uint32_t);

ScanFn pickScanner()
{
#ifdef JILTV_CORE_ENABLED
    // JILTV_CORE_IRC=cpp selects the C++ scanner for A/B comparisons
    const char *choice = std::getenv("JILTV_CORE_IRC");
    if (choice == nullptr || std::strcmp(choice, "cpp") != 0)
    {
        return &jiltv_irc_scan;
    }
#endif
    return &jiltv::ircScanCpp;
}

const ScanFn SCAN = pickScanner();

// Tag keys repeat in every message; share one QString per key per thread
// instead of converting it each time.
QString internKey(QByteArrayView key)
{
    struct Entry {
        QByteArray bytes;
        QString string;
    };
    constexpr size_t SIZE = 128;
    thread_local std::array<Entry, SIZE> cache;
    if (key.size() > 40)
    {
        return QString::fromUtf8(key);
    }
    const size_t slot = qHash(key) & (SIZE - 1);
    auto &entry = cache[slot];
    if (entry.bytes != key)
    {
        entry.bytes = key.toByteArray();
        entry.string = QString::fromUtf8(key);
    }
    return entry.string;
}

}  // namespace

bool IrcMessageData::usesRustScanner()
{
#ifdef JILTV_CORE_ENABLED
    return SCAN == &jiltv_irc_scan;
#else
    return false;
#endif
}

IrcMessageData IrcMessageData::fromData(const QByteArray& data)
{
    constexpr uint32_t TAGS = 64;
    constexpr uint32_t PARAMS = 64;
    std::array<JiltvIrcTag, TAGS> tags;
    std::array<JiltvSpan, PARAMS> params;
    JiltvIrcLine line{};
    const auto *bytes = reinterpret_cast<const uint8_t *>(data.constData());
    if (SCAN(bytes, size_t(data.size()), &line, tags.data(), TAGS,
             params.data(), PARAMS) != JILTV_OK)
    {
        return fromDataLegacy(data);
    }

    IrcMessageData message;
    message.content = data;
    auto slice = [&](JiltvSpan s) {
        return QByteArray(data.constData() + s.start, qsizetype(s.len));
    };
    // absent prefix is empty, not null
    message.prefix = line.prefix.len > 0 ? slice(line.prefix) : QByteArray("");
    message.command = slice(line.command);
    message.params.reserve(line.param_count);
    for (uint32_t i = 0; i < line.param_count; ++i)
    {
        message.params.append(slice(params[i]));
    }
    message.tagSpans.assign(tags.begin(), tags.begin() + line.tag_count);
    message.spanTags = true;
    return message;
}

bool IrcMessageData::hasTags() const
{
    return this->spanTags ? !this->tagSpans.empty() : !this->tags.isEmpty();
}

QByteArray IrcMessageData::tagValue(const QByteArray& key) const
{
    if (!this->spanTags)
    {
        return this->tags.value(key);
    }
    // last one wins, like inserting into a map
    for (auto it = this->tagSpans.rbegin(); it != this->tagSpans.rend(); ++it)
    {
        if (QByteArrayView(this->content.constData() + it->key.start,
                           it->key.len) == key)
        {
            return it->has_value != 0
                       ? QByteArray(this->content.constData() + it->value.start,
                                    it->value.len)
                       : QByteArray();
        }
    }
    return {};
}

QVariantMap IrcMessageData::tagMap() const
{
    QVariantMap map;
    if (!this->spanTags)
    {
        for (auto it = this->tags.constBegin(); it != this->tags.constEnd();
             ++it)
        {
            map.insert(QString::fromUtf8(it.key()),
                       QString::fromUtf8(it.value()));
        }
        return map;
    }
    const char *base = this->content.constData();
    for (const auto &tag : this->tagSpans)
    {
        auto key = internKey(QByteArrayView(base + tag.key.start, tag.key.len));
        map.insert(key, tag.has_value != 0
                            ? QString::fromUtf8(QByteArrayView(
                                  base + tag.value.start, tag.value.len))
                            : QString());
    }
    return map;
}

IRC_END_NAMESPACE
