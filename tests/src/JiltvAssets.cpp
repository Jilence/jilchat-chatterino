// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Image.hpp"
#include "providers/jiltv/JiltvAssetLoader.hpp"
#include "providers/jiltv/JiltvTexture.hpp"
#include "Test.hpp"
#include "util/DebugCount.hpp"
#include "widgets/helper/JiltvAtlasPacking.hpp"

#include <atomic>
#include <thread>

using namespace chatterino;

namespace {
class Transport : public jiltv::AssetTransport
{
public:
    std::vector<std::vector<QString>> batches;
    std::vector<Completion> completions;
    void fetch(std::vector<QString> urls, Completion complete) override
    {
        this->batches.push_back(std::move(urls));
        this->completions.push_back(std::move(complete));
    }
};
}  // namespace

TEST(JiltvAssets, CoalescesAcrossBatchesAndSharesEncodedAllocation)
{
    auto transport = std::make_shared<Transport>();
    jiltv::AssetLoader loader(transport);
    std::vector<QByteArray> received;
    auto done = [&](jiltv::AssetResult result) {
        ASSERT_TRUE(result.ok());
        received.push_back(std::move(result.data));
    };
    loader.request({{QStringLiteral("asset/1/1x.webp"), done, {}}});
    loader.request({{QStringLiteral("asset/1/1x.webp"), done, {}}});
    ASSERT_EQ(transport->batches.size(), 1);
    QByteArray bytes(4096, 'a');
    transport->completions[0](transport->batches[0][0], {bytes, {}, false});
    ASSERT_EQ(received.size(), 2);
    EXPECT_EQ(received[0].constData(), bytes.constData());
    EXPECT_EQ(received[1].constData(), bytes.constData());
}

TEST(JiltvAssets, BatchMembersCompleteIndependentlyAndPreserveRevisions)
{
    auto transport = std::make_shared<Transport>();
    jiltv::AssetLoader loader(transport);
    std::vector<QByteArray> received;
    auto done = [&](jiltv::AssetResult result) {
        received.push_back(result.data);
    };
    loader.request({{QStringLiteral("asset/1/1x.webp?q=a"), done, {}},
                    {QStringLiteral("asset/2/1x.webp?q=a"), done, {}},
                    {QStringLiteral("asset/1/1x.webp?q=b"), done, {}}});
    ASSERT_EQ(transport->batches.size(), 1);
    ASSERT_EQ(transport->batches[0].size(), 3);
    transport->completions[0](transport->batches[0][2], {"third", {}, false});
    transport->completions[0](transport->batches[0][0], {"first", {}, false});
    transport->completions[0](transport->batches[0][1], {"second", {}, false});
    EXPECT_EQ(received, (std::vector<QByteArray>{"third", "first", "second"}));
}

TEST(JiltvAssets, CancellationAndLoaderDestruction)
{
    auto transport = std::make_shared<Transport>();
    int calls = 0;
    auto lifetime = std::make_shared<int>(0);
    const std::weak_ptr<int> weak = lifetime;
    {
        jiltv::AssetLoader loader(transport);
        loader.request({{QStringLiteral("asset"),
                         [&](auto) {
                             ++calls;
                         },
                         [weak] {
                             return !weak.expired();
                         }}});
        lifetime.reset();
        transport->completions[0](QStringLiteral("asset"), {"data", {}, false});
        loader.request({{QStringLiteral("other"),
                         [&](auto) {
                             ++calls;
                         },
                         {}}});
    }
    transport->completions[1](QStringLiteral("other"), {"data", {}, false});
    EXPECT_EQ(calls, 0);
}

TEST(JiltvAssets, ReentrantCallbacksAndStaleCompletions)
{
    auto transport = std::make_shared<Transport>();
    jiltv::AssetLoader loader(transport);
    int calls = 0;
    loader.request({{QStringLiteral("asset"),
                     [&](auto) {
                         ++calls;
                         loader.request({{QStringLiteral("asset"),
                                          [&](auto) {
                                              ++calls;
                                          },
                                          {}}});
                     },
                     {}}});
    auto first = transport->completions[0];
    first(QStringLiteral("asset"), {"first", {}, false});
    ASSERT_EQ(transport->batches.size(), 2);
    first(QStringLiteral("asset"), {"stale", {}, false});
    EXPECT_EQ(calls, 1);
    transport->completions[1](QStringLiteral("asset"), {"second", {}, false});
    EXPECT_EQ(calls, 2);
}

TEST(JiltvAssets, FailureReleasesSlotAndAdmissionIsBounded)
{
    auto transport = std::make_shared<Transport>();
    jiltv::AssetLoader loader(transport, 1);
    int calls = 0;
    loader.request({{QStringLiteral("a"),
                     [&](auto result) {
                         EXPECT_FALSE(result.ok());
                         ++calls;
                     },
                     {}}});
    loader.request({{QStringLiteral("b"),
                     [&](auto result) {
                         EXPECT_FALSE(result.ok());
                         EXPECT_TRUE(result.retryable);
                         ++calls;
                     },
                     {}}});
    transport->completions[0](QStringLiteral("a"),
                              {{}, QStringLiteral("HTTP error"), false});
    loader.request({{QStringLiteral("b"),
                     [&](auto result) {
                         EXPECT_TRUE(result.ok());
                         ++calls;
                     },
                     {}}});
    ASSERT_EQ(transport->batches.size(), 2);
    transport->completions[1](QStringLiteral("b"), {"ok", {}, false});
    EXPECT_EQ(calls, 3);
}

TEST(JiltvAssets, ProviderIdentityIsExplicitAndSeparatesSharedUrls)
{
    const Url url{QStringLiteral("https://cdn.example/asset.webp")};
    const auto other = Image::fromUrl(url);
    const auto jiltv = Image::fromUrl(url, 1, {}, Image::Source::Jiltv);
    EXPECT_EQ(other->source(), Image::Source::Other);
    EXPECT_EQ(jiltv->source(), Image::Source::Jiltv);
    EXPECT_NE(other, jiltv);
    EXPECT_EQ(jiltv, Image::fromUrl(url, 1, {}, Image::Source::Jiltv));
}

TEST(JiltvAssets, ConcurrentSubscribersShareOneTransfer)
{
    auto transport = std::make_shared<Transport>();
    jiltv::AssetLoader loader(transport);
    loader.request({{QStringLiteral("asset"), [](auto) {}, {}}});
    std::atomic<int> calls = 0;
    std::vector<std::thread> threads;
    for (int i = 0; i < 16; ++i)
    {
        threads.emplace_back([&] {
            loader.request({{QStringLiteral("asset"),
                             [&](auto) {
                                 ++calls;
                             },
                             {}}});
        });
    }
    for (auto &thread : threads)
    {
        thread.join();
    }
    ASSERT_EQ(transport->batches.size(), 1);
    transport->completions[0](QStringLiteral("asset"), {"bytes", {}, false});
    EXPECT_EQ(calls.load(), 16);
}

TEST(JiltvAssets, AtlasAdmissionRequiresFirstPartyProvenance)
{
    QPixmap thirdParty(28, 28);
    thirdParty.fill(Qt::red);
    QPixmap firstParty(28, 28);
    firstParty.fill(Qt::red);
    EXPECT_FALSE(jiltv::ownsTexture(thirdParty.cacheKey()));
    jiltv::markTexture(firstParty);
    EXPECT_TRUE(jiltv::ownsTexture(firstParty.cacheKey()));
    EXPECT_FALSE(jiltv::ownsTexture(thirdParty.cacheKey()));
}

TEST(JiltvAssets, PackingDoesNotOverlapOrExceedPage)
{
    jiltv::AtlasPacking page(128);
    std::vector<QRect> rects;
    for (int i = 0; i < 1000; ++i)
    {
        const QSize size(4 + i % 23, 4 + i % 19);
        if (const auto rect = page.insert(size))
        {
            EXPECT_EQ(rect->size(), size);
            EXPECT_TRUE(QRect(0, 0, 128, 128).contains(*rect));
            for (const auto &other : rects)
                EXPECT_FALSE(rect->intersects(other));
            rects.push_back(*rect);
        }
    }
    EXPECT_GT(rects.size(), 10);
    EXPECT_LE(page.usedArea(), page.reservedArea());
    EXPECT_LE(page.reservedArea(), 128 * 128);
    EXPECT_FALSE(page.insert(QSize(129, 1)));
    EXPECT_FALSE(page.insert(QSize(-1, 1)));
}

TEST(JiltvAssets, UnloadedImagesPreservePlaceholderGeometry)
{
    const auto image =
        Image::fromUrl(Url{QStringLiteral("https://cdn.example/unloaded")}, 0.5,
                       {56, 32}, Image::Source::Jiltv);
    EXPECT_FALSE(image->loaded());
    EXPECT_FALSE(image->animated());
    EXPECT_EQ(image->size(), QSizeF(28, 16));
    EXPECT_EQ(image->width(), 28);
    EXPECT_EQ(image->height(), 16);
}

TEST(JiltvAssets, UnloadedSyntheticJiltvAssetsDoNotAllocateFrameStores)
{
    const auto stores = DebugCount::get(DebugObject::Image);
    std::vector<ImagePtr> catalog;
    for (int i = 0; i < 1000; ++i)
        catalog.push_back(Image::fromUrl(
            Url{QStringLiteral("https://cdn.example/lazy/%1").arg(i)}, 1,
            {28, 28}, Image::Source::Jiltv));
    EXPECT_EQ(DebugCount::get(DebugObject::Image), stores);
    EXPECT_FALSE(catalog[0]->loaded());
}

TEST(JiltvAssets, UnloadedThirdPartyImagesAlsoDeferFrameStores)
{
    const auto stores = DebugCount::get(DebugObject::Image);
    const auto image = Image::fromUrl(
        Url{QStringLiteral("https://cdn.7tv.app/emote/unchanged/1x.webp")}, 1,
        {28, 28});
    EXPECT_EQ(image->source(), Image::Source::Other);
    EXPECT_EQ(DebugCount::get(DebugObject::Image), stores);
    EXPECT_FALSE(image->loaded());
    EXPECT_FALSE(image->animated());
    EXPECT_EQ(image->size(), QSizeF(28, 28));
}
