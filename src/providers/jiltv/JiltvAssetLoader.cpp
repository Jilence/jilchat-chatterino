// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/jiltv/JiltvAssetLoader.hpp"

#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "util/DebugCount.hpp"

#include <QHash>

#include <algorithm>
#include <mutex>
#include <utility>

namespace chatterino::jiltv {

struct AssetLoader::State {
    struct Pending {
        uint64_t generation;
        std::vector<Request> subscribers;
    };
    std::mutex mutex;
    QHash<QString, Pending> pending;
    std::shared_ptr<AssetTransport> transport;
    size_t maxPending;
    uint64_t generation = 0;
};

AssetLoader::AssetLoader(std::shared_ptr<AssetTransport> transport,
                         size_t maxPending)
    : state_(std::make_shared<State>())
{
    this->state_->transport = std::move(transport);
    this->state_->maxPending = maxPending;
}

AssetLoader::~AssetLoader() = default;

void AssetLoader::request(std::vector<Request> requests)
{
    const auto state = this->state_;
    std::vector<QString> urls;
    QHash<QString, uint64_t> generations;
    std::vector<Request> rejected;
    // User callbacks, including wanted(), must never run under the mutex.
    std::erase_if(requests, [](const auto &request) {
        return request.wanted && !request.wanted();
    });
    {
        std::lock_guard lock(state->mutex);
        for (auto &request : requests)
        {
            auto it = state->pending.find(request.url);
            if (it != state->pending.end())
            {
                // Bound both distinct transfers and subscribers per transfer.
                if (it->subscribers.size() < 64)
                {
                    DebugCount::increase(DebugObject::JiltvAssetCoalesced);
                    it->subscribers.push_back(std::move(request));
                }
                else
                {
                    rejected.push_back(std::move(request));
                }
                continue;
            }
            if (static_cast<size_t>(state->pending.size()) >= state->maxPending)
            {
                rejected.push_back(std::move(request));
                continue;
            }
            const auto generation = ++state->generation;
            DebugCount::increase(DebugObject::JiltvAssetTransfers);
            urls.push_back(request.url);
            generations.insert(request.url, generation);
            State::Pending pending{generation, {}};
            pending.subscribers.push_back(std::move(request));
            state->pending.insert(urls.back(), std::move(pending));
        }
    }
    for (auto &request : rejected)
    {
        if (!request.wanted || request.wanted())
        {
            request.complete(
                {{}, QStringLiteral("JilTV asset queue is full"), true});
        }
    }
    if (urls.empty())
    {
        return;
    }
    state->transport->fetch(
        std::move(urls), [weak = std::weak_ptr<State>(state),
                          generations = std::move(generations)](
                             const QString &url, AssetResult result) {
            const auto shared = weak.lock();
            if (!shared)
            {
                return;
            }
            std::vector<Request> subscribers;
            {
                std::lock_guard lock(shared->mutex);
                auto it = shared->pending.find(url);
                const auto generation = generations.constFind(url);
                if (it == shared->pending.end() ||
                    generation == generations.cend() ||
                    it->generation != *generation)
                {
                    return;  // duplicate, unsolicited, or stale completion
                }
                subscribers = std::move(it->subscribers);
                shared->pending.erase(it);
            }
            // QByteArray copies share the encoded allocation. No second RAM
            // cache: NetworkRequest retains its existing disk-cache semantics.
            for (auto &request : subscribers)
            {
                if (!request.wanted || request.wanted())
                {
                    request.complete(result);
                }
            }
        });
}

namespace {

class HttpAssetTransport final : public AssetTransport
{
public:
    explicit HttpAssetTransport(bool cache = true)
        : cache_(cache)
    {
    }

    void fetch(std::vector<QString> urls, Completion complete) override
    {
        for (const auto &url : urls)
        {
            auto request =
                NetworkRequest(url)
                    .concurrent()
                    .highPriority()
                    .onSuccess([url, complete](const NetworkResult &result) {
                        complete(url, {result.getData(), {}, false});
                    })
                    .onError([url, complete](const NetworkResult &result) {
                        complete(url, {{},
                                       result.formatError(),
                                       !result.status().has_value()});
                    });
            if (this->cache_)
                std::move(request).cache().execute();
            else
                std::move(request).timeout(20000).execute();
        }
    }

private:
    bool cache_;
};

}  // namespace

AssetLoader &assetLoader()
{
    static AssetLoader loader(std::make_shared<HttpAssetTransport>());
    return loader;
}

AssetLoader &uncachedAssetLoader()
{
    static AssetLoader loader(std::make_shared<HttpAssetTransport>(false));
    return loader;
}

}  // namespace chatterino::jiltv
