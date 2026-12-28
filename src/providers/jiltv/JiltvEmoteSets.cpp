// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/jiltv/JiltvEmoteSets.hpp"

#include "providers/jiltv/JiltvAuth.hpp"

#include <QJsonArray>
#include <QJsonObject>

#include <algorithm>
#include <utility>

namespace {

using namespace chatterino;
using namespace chatterino::jiltvsets;

std::vector<Entry> parseEntries(const QJsonArray &array)
{
    std::vector<Entry> entries;
    entries.reserve(array.size());
    for (const auto &value : array)
    {
        const auto object = value.toObject();
        const auto emote = object.value("emote").toObject();
        const auto owner = emote.value("owner").toObject();
        entries.push_back({
            .id = emote.value("id").toString(),
            .name = object.value("name").toString(),
            .originalName = emote.value("name").toString(),
            .uploader = owner.value("displayName").toString(),
            .host = object.value("host").toString(),
        });
    }
    return entries;
}

void mutate(const QString &query, const QJsonObject &variables,
            const DoneCallback &onDone, const ErrorCallback &onError)
{
    JiltvAuth::instance().graphql(
        query, variables,
        [onDone](const QJsonObject &) {
            onDone();
        },
        onError);
}

}  // namespace

namespace chatterino::jiltvsets {

const Entry *findByName(const Contents &contents, const QString &name)
{
    const auto exact = std::ranges::find(contents.emotes, name, &Entry::name);
    if (exact != contents.emotes.end())
    {
        return &*exact;
    }
    const Entry *match = nullptr;
    for (const auto &entry : contents.emotes)
    {
        if (entry.name.compare(name, Qt::CaseInsensitive) == 0)
        {
            if (match != nullptr)
            {
                return nullptr;
            }
            match = &entry;
        }
    }
    return match;
}

void fetchEditable(const std::function<void(std::vector<EditableSet>)> &onSets,
                   const ErrorCallback &onError)
{
    static const auto query = QStringLiteral(R"(
query EditableSets {
  viewer {
    user { id }
    editableSets {
      id name kind
      owner {
        id displayName
        channels { platform platformId displayName activeSet { id } }
      }
    }
  }
})");
    JiltvAuth::instance().graphql(
        query, {},
        [onSets](const QJsonObject &data) {
            const auto viewer = data.value("viewer").toObject();
            const auto me =
                viewer.value("user").toObject().value("id").toString();
            std::vector<EditableSet> sets;
            const auto valueList = viewer.value("editableSets").toArray();
            for (const auto &value : valueList)
            {
                const auto object = value.toObject();
                if (object.value("kind").toString() == "GLOBAL")
                {
                    continue;
                }
                const auto owner = object.value("owner").toObject();
                EditableSet set{
                    .id = object.value("id").toString(),
                    .name = object.value("name").toString(),
                    .owner = owner.value("id").toString() == me
                                 ? QString()
                                 : owner.value("displayName")
                                       .toString(QStringLiteral("Someone")),
                };
                const auto channelList = owner.value("channels").toArray();
                for (const auto &channelValue : channelList)
                {
                    const auto channel = channelValue.toObject();
                    if (channel.value("platform").toString() == "TWITCH" &&
                        channel.value("activeSet")
                                .toObject()
                                .value("id")
                                .toString() == set.id)
                    {
                        set.liveIn = channel.value("displayName").toString();
                        set.liveInId = channel.value("platformId").toString();
                    }
                }
                sets.push_back(std::move(set));
            }
            std::ranges::stable_sort(sets, [](const auto &a, const auto &b) {
                return a.owner.isEmpty() && !b.owner.isEmpty();
            });
            onSets(std::move(sets));
        },
        onError);
}

void fetchContents(const QString &setId,
                   const std::function<void(Contents)> &onContents,
                   const ErrorCallback &onError)
{
    static const auto query = QStringLiteral(R"(
query SetContents($set: ID!) {
  emoteSet(id: $set) {
    capacity
    emotes { name host emote { id name owner { displayName } } }
  }
})");
    JiltvAuth::instance().graphql(
        query, {{"set", setId}},
        [onContents, onError](const QJsonObject &data) {
            const auto set = data.value("emoteSet").toObject();
            if (set.isEmpty())
            {
                onError(QStringLiteral("This set no longer exists."));
                return;
            }
            onContents({
                .capacity = set.value("capacity").toInt(),
                .emotes = parseEntries(set.value("emotes").toArray()),
            });
        },
        onError);
}

void search(const QString &text, int page,
            const std::function<void(SearchPage)> &onPage,
            const ErrorCallback &onError)
{
    static const auto query = QStringLiteral(R"(
query Search($text: String, $page: Int, $perPage: Int) {
  searchEmotes(query: $text, page: $page, perPage: $perPage) {
    total
    nodes { name host emote { id name owner { displayName } } }
  }
})");
    QJsonObject variables{{"page", page}, {"perPage", SEARCH_PAGE_SIZE}};
    if (!text.isEmpty())
    {
        variables.insert("text", text);
    }
    JiltvAuth::instance().graphql(
        query, variables,
        [onPage](const QJsonObject &data) {
            const auto result = data.value("searchEmotes").toObject();
            onPage({
                .total = result.value("total").toInt(),
                .emotes = parseEntries(result.value("nodes").toArray()),
            });
        },
        onError);
}

void add(const QString &setId, const QString &emoteId, const QString &alias,
         bool overrideConflict, const DoneCallback &onDone,
         const ErrorCallback &onError)
{
    mutate(QStringLiteral(R"(
mutation AddEmote($set: ID!, $emote: ID!, $alias: String, $override: Boolean) {
  addEmoteToSet(setId: $set, emoteId: $emote, alias: $alias, overrideConflict: $override) { id }
})"),
           {{"set", setId},
            {"emote", emoteId},
            {"alias", alias},
            {"override", overrideConflict}},
           onDone, onError);
}

void remove(const QString &setId, const QString &emoteId,
            const DoneCallback &onDone, const ErrorCallback &onError)
{
    mutate(QStringLiteral(R"(
mutation RemoveEmote($set: ID!, $emote: ID!) {
  removeEmoteFromSet(setId: $set, emoteId: $emote) { id }
})"),
           {{"set", setId}, {"emote", emoteId}}, onDone, onError);
}

void rename(const QString &setId, const QString &emoteId, const QString &alias,
            const DoneCallback &onDone, const ErrorCallback &onError)
{
    mutate(QStringLiteral(R"(
mutation RenameEmote($set: ID!, $emote: ID!, $alias: String) {
  renameSetEmote(setId: $set, emoteId: $emote, alias: $alias) { id }
})"),
           {{"set", setId}, {"emote", emoteId}, {"alias", alias}}, onDone,
           onError);
}

void replace(const QString &setId, const QString &emoteId,
             const QString &newEmoteId, const QString &alias,
             const DoneCallback &onDone, const ErrorCallback &onError)
{
    mutate(QStringLiteral(R"(
mutation ReplaceEmote($set: ID!, $emote: ID!, $new: ID!, $alias: String) {
  replaceSetEmote(setId: $set, emoteId: $emote, newEmoteId: $new, alias: $alias) { id }
})"),
           {{"set", setId},
            {"emote", emoteId},
            {"new", newEmoteId},
            {"alias", alias}},
           onDone, onError);
}

}  // namespace chatterino::jiltvsets
