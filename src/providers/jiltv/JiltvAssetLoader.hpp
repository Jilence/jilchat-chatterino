// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QByteArray>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace chatterino::jiltv {

/// Encoded bytes, independent of resolution, decoder and rendering backend.
/// The exact URL (including revision and query) is the asset identity.
struct AssetResult {
    QByteArray data;
    QString error;
    bool retryable = false;

    bool ok() const
    {
        return this->error.isEmpty();
    }
};

class AssetTransport
{
public:
    using Completion = std::function<void(const QString &, AssetResult)>;
    virtual ~AssetTransport() = default;

    /// Complete each requested URL exactly once, in any order/on any thread.
    /// A future bundle transport can unpack members here, and fall back to
    /// individual HTTP requests for absent members. Never expose archive bytes
    /// to the image decoder. HTTP cache validation belongs to the transport.
    virtual void fetch(std::vector<QString> urls, Completion complete) = 0;
};

class AssetLoader
{
public:
    using Completion = std::function<void(AssetResult)>;
    struct Request {
        QString url;
        Completion complete;
        /// Checked before dispatch and delivery; must be thread safe.
        std::function<bool()> wanted;
    };

    explicit AssetLoader(std::shared_ptr<AssetTransport> transport,
                         size_t maxPending = 4096);
    ~AssetLoader();
    AssetLoader(const AssetLoader &) = delete;
    AssetLoader &operator=(const AssetLoader &) = delete;

    /// Coalesces encoded downloads, including requests at different decode
    /// sizes. Callbacks run outside the lock and may reenter the loader.
    void request(std::vector<Request> requests);

private:
    struct State;
    std::shared_ptr<State> state_;
};

/// Production loader: current individual HTTP transport + existing disk cache.
/// Only explicitly tagged first-party JilTV images use this service.
AssetLoader &assetLoader();
/// Mutable first-party URLs retain their previous no-disk-cache policy.
AssetLoader &uncachedAssetLoader();

}  // namespace chatterino::jiltv
