#pragma once

// C++ twin of jiltv-core's jiltv_irc_scan (same structs, same results): the
// fallback when jiltv-core is off and the C++ side of the Rust/C++ A/B test.

#include "jiltv_core.h"

#include <cstring>

namespace jiltv {

inline int32_t ircScanCpp(const uint8_t *data, size_t len, JiltvIrcLine *out,
                          JiltvIrcTag *tags, uint32_t tagCap,
                          JiltvSpan *params, uint32_t paramCap)
{
    if ((data == nullptr && len != 0) || out == nullptr || len > UINT32_MAX)
    {
        return JILTV_ERR_INVALID;
    }
    const auto *line = reinterpret_cast<const char *>(data);
    auto find = [&](char c, size_t from, size_t to) -> size_t {
        const auto *hit =
            static_cast<const char *>(std::memchr(line + from, c, to - from));
        return hit != nullptr ? static_cast<size_t>(hit - line) : to;
    };
    auto span = [](size_t start, size_t end) {
        return JiltvSpan{static_cast<uint32_t>(start),
                         static_cast<uint32_t>(end - start)};
    };
    *out = {};
    bool overflow = false;
    size_t pos = 0;

    // Qt 6's left(-1) is empty: without a space, no tags and one byte dropped
    if (len > 0 && line[0] == '@')
    {
        const size_t space = find(' ', 1, len);
        const size_t end = space < len ? space : 1;
        size_t start = 1;
        while (true)
        {
            const size_t pieceEnd = find(';', start, end);
            const size_t eq = find('=', start, pieceEnd);
            JiltvIrcTag tag{};
            tag.key = span(start, eq);
            tag.value = eq < pieceEnd ? span(eq + 1, pieceEnd)
                                      : span(pieceEnd, pieceEnd);
            tag.has_value = eq < pieceEnd ? 1 : 0;
            if (out->tag_count < tagCap)
            {
                tags[out->tag_count] = tag;
            }
            else
            {
                overflow = true;
            }
            out->tag_count++;
            if (pieceEnd == end)
            {
                break;
            }
            start = pieceEnd + 1;
        }
        pos = end + 1 < len ? end + 1 : len;
    }

    if (pos < len && line[pos] == ':')
    {
        const size_t space = find(' ', pos, len);
        const size_t end = space < len ? space : pos;
        out->prefix = span(pos, end);
        pos = end + 1 < len ? end + 1 : len;
    }
    else
    {
        out->prefix = span(pos, pos);
    }

    const size_t commandEnd = find(' ', pos, len);
    out->command = span(pos, commandEnd);
    pos = commandEnd + 1 < len ? commandEnd + 1 : len;

    while (pos < len)
    {
        JiltvSpan param;
        if (line[pos] == ':')
        {
            param = span(pos + 1, len);
            pos = len;
        }
        else
        {
            const size_t end = find(' ', pos, len);
            param = span(pos, end);
            pos = end + 1 < len ? end + 1 : len;
        }
        if (out->param_count < paramCap)
        {
            params[out->param_count] = param;
        }
        else
        {
            overflow = true;
        }
        out->param_count++;
    }
    return overflow ? JILTV_ERR_CAPACITY : JILTV_OK;
}

}  // namespace jiltv
