#include "providers/jiltv/JiltvEmoteIndex.hpp"

#include "messages/Emote.hpp"

#ifdef JILTV_CORE_ENABLED
#    include "jiltv_core.h"
#endif

#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace chatterino {

namespace {

bool pickRust()
{
#ifdef JILTV_CORE_ENABLED
    const char *choice = std::getenv("JILTV_CORE_EMOTES");
    return choice == nullptr || std::strcmp(choice, "cpp") != 0;
#else
    return false;
#endif
}

const bool USE_RUST = pickRust();

struct Cache {
    std::mutex mutex;
    std::unordered_map<const EmoteMap *,
                       std::shared_ptr<const JiltvEmoteLookup>>
        entries;
    size_t insertsSincePurge = 0;
};

Cache &cache()
{
    // never destroyed: emotes must not be released after other statics at exit
    static auto *c = new Cache;
    return *c;
}

}  // namespace

long JiltvEmoteLookup::mapUseCount() const
{
    return this->map_.use_count();
}

size_t JiltvEmoteLookup::cachedCount()
{
    auto &c = cache();
    std::lock_guard lock(c.mutex);
    return c.entries.size();
}

bool JiltvEmoteLookup::usesRust()
{
    return USE_RUST;
}

std::shared_ptr<const JiltvEmoteLookup> JiltvEmoteLookup::of(
    const std::shared_ptr<const EmoteMap> &map)
{
    if (!map)
    {
        return nullptr;
    }
    auto &c = cache();
    std::lock_guard lock(c.mutex);
    // an entry keeps its map alive, so the address can't be reused while cached
    if (auto it = c.entries.find(map.get()); it != c.entries.end())
    {
        return it->second;
    }
    if (++c.insertsSincePurge >= 32)
    {
        c.insertsSincePurge = 0;
        // drop maps JilTV replaced: only the cached lookup still holds them
        std::erase_if(c.entries, [](const auto &entry) {
            return entry.second->mapUseCount() == 1;
        });
    }
    auto lookup = std::make_shared<const JiltvEmoteLookup>(map);
    c.entries.emplace(map.get(), lookup);
    return lookup;
}

JiltvEmoteLookup::JiltvEmoteLookup(std::shared_ptr<const EmoteMap> map)
    : map_(std::move(map))
{
#ifdef JILTV_CORE_ENABLED
    if (!USE_RUST || this->map_->empty())
    {
        return;
    }
    std::vector<uint16_t> names;
    std::vector<uint32_t> offsets{0};
    this->byId_.reserve(this->map_->size());
    offsets.reserve(this->map_->size() + 1);
    for (const auto &[name, emote] : *this->map_)
    {
        const auto *utf16 =
            reinterpret_cast<const uint16_t *>(name.string.utf16());
        names.insert(names.end(), utf16, utf16 + name.string.size());
        offsets.push_back(static_cast<uint32_t>(names.size()));
        this->byId_.push_back(emote);
    }
    this->index_ =
        jiltv_emote_index_new(names.data(), offsets.data(), this->byId_.size());
#endif
}

JiltvEmoteLookup::~JiltvEmoteLookup()
{
#ifdef JILTV_CORE_ENABLED
    jiltv_emote_index_free(this->index_);
#endif
}

EmotePtr JiltvEmoteLookup::find(EmoteNameView name) const
{
#ifdef JILTV_CORE_ENABLED
    if (this->index_ != nullptr)
    {
        const auto id = jiltv_emote_index_find(
            this->index_,
            reinterpret_cast<const uint16_t *>(name.string.utf16()),
            static_cast<size_t>(name.string.size()));
        return id < 0 ? nullptr : this->byId_[static_cast<size_t>(id)];
    }
#endif
    const auto it = this->map_->find(name);
    return it == this->map_->end() ? nullptr : it->second;
}

EmotePtr JiltvEmoteScope::personalEmote(EmoteNameView name) const
{
    return this->personal ? this->personal->find(name) : nullptr;
}

EmotePtr JiltvEmoteScope::channelEmote(EmoteNameView name) const
{
    return this->channel ? this->channel->find(name) : nullptr;
}

EmotePtr JiltvEmoteScope::globalEmote(EmoteNameView name) const
{
    return this->global ? this->global->find(name) : nullptr;
}

}  // namespace chatterino
