#pragma once

#include "common/Aliases.hpp"

#include <memory>
#include <vector>

struct JiltvEmoteIndex;

namespace chatterino {

struct Emote;
using EmotePtr = std::shared_ptr<const Emote>;
class EmoteMap;

/// Immutable name lookup over one JilTV emote map. With jiltv-core it's a
/// Rust index, otherwise the map itself (also when JILTV_CORE_EMOTES=cpp).
class JiltvEmoteLookup
{
public:
    /// Shared per map; built on first use.
    static std::shared_ptr<const JiltvEmoteLookup> of(
        const std::shared_ptr<const EmoteMap> &map);

    explicit JiltvEmoteLookup(std::shared_ptr<const EmoteMap> map);
    ~JiltvEmoteLookup();
    JiltvEmoteLookup(const JiltvEmoteLookup &) = delete;
    JiltvEmoteLookup &operator=(const JiltvEmoteLookup &) = delete;

    EmotePtr find(EmoteNameView name) const;

    static bool usesRust();
    static size_t cachedCount();
    long mapUseCount() const;

private:
    std::shared_ptr<const EmoteMap> map_;
    ::JiltvEmoteIndex *index_ = nullptr;
    std::vector<EmotePtr> byId_;
};

/// A chatter's JilTV emotes in one channel, resolved once per message.
struct JiltvEmoteScope {
    std::shared_ptr<const JiltvEmoteLookup> personal;
    std::shared_ptr<const JiltvEmoteLookup> channel;
    std::shared_ptr<const JiltvEmoteLookup> global;

    EmotePtr personalEmote(EmoteNameView name) const;
    EmotePtr channelEmote(EmoteNameView name) const;
    EmotePtr globalEmote(EmoteNameView name) const;
};

}  // namespace chatterino
