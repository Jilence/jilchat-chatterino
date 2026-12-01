// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/PreferredEmoteProvider.hpp"

#include "singletons/Settings.hpp"

#include <QHash>
#include <QStringBuilder>

#include <mutex>
#include <shared_mutex>
#include <vector>

namespace {

using namespace chatterino;

// Each entry of the setting is "<channel>=<provider>"
QString providerKey(PreferredEmoteProvider provider)
{
    switch (provider)
    {
        case PreferredEmoteProvider::JilTV:
            return QStringLiteral("jiltv");
        case PreferredEmoteProvider::SevenTV:
            return QStringLiteral("7tv");
        case PreferredEmoteProvider::BetterTTV:
            return QStringLiteral("bttv");
        case PreferredEmoteProvider::FrankerFaceZ:
            return QStringLiteral("ffz");
        case PreferredEmoteProvider::Default:
            break;
    }
    return {};
}

PreferredEmoteProvider providerFromKey(const QString &key)
{
    for (auto provider :
         {PreferredEmoteProvider::JilTV, PreferredEmoteProvider::SevenTV,
          PreferredEmoteProvider::BetterTTV,
          PreferredEmoteProvider::FrankerFaceZ})
    {
        if (key == providerKey(provider))
        {
            return provider;
        }
    }
    return PreferredEmoteProvider::Default;
}

struct Cache {
    std::shared_mutex mutex;
    QHash<QString, PreferredEmoteProvider> channels;
    bool loaded = false;
};

Cache &cache()
{
    static Cache instance;
    return instance;
}

void loadLocked(Cache &c)
{
    c.channels.clear();
    for (const auto &entry :
         getSettings()->preferredEmoteProviderChannels.getValue())
    {
        const auto split = entry.indexOf(QLatin1Char('='));
        if (split <= 0)
        {
            continue;
        }
        const auto provider = providerFromKey(entry.mid(split + 1));
        if (provider != PreferredEmoteProvider::Default)
        {
            c.channels.insert(entry.left(split).toLower(), provider);
        }
    }
    c.loaded = true;
}

}  // namespace

namespace chatterino {

PreferredEmoteProvider preferredEmoteProvider(const QString &channelName)
{
    auto &c = cache();
    {
        std::shared_lock lock(c.mutex);
        if (c.loaded)
        {
            return c.channels.value(channelName.toLower(),
                                    PreferredEmoteProvider::Default);
        }
    }
    std::unique_lock lock(c.mutex);
    if (!c.loaded)
    {
        loadLocked(c);
    }
    return c.channels.value(channelName.toLower(),
                            PreferredEmoteProvider::Default);
}

void setPreferredEmoteProvider(const QString &channelName,
                               PreferredEmoteProvider provider)
{
    const auto channel = channelName.toLower();
    auto &c = cache();
    std::unique_lock lock(c.mutex);
    if (!c.loaded)
    {
        loadLocked(c);
    }
    if (provider == PreferredEmoteProvider::Default)
    {
        c.channels.remove(channel);
    }
    else
    {
        c.channels.insert(channel, provider);
    }

    std::vector<QString> entries;
    entries.reserve(c.channels.size());
    for (auto it = c.channels.cbegin(); it != c.channels.cend(); ++it)
    {
        entries.push_back(it.key() % u'=' % providerKey(it.value()));
    }
    getSettings()->preferredEmoteProviderChannels.setValue(entries);
}

}  // namespace chatterino
