// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Image.hpp"

#include "Application.hpp"
#include "common/Common.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "debug/AssertInGuiThread.hpp"
#include "debug/Benchmark.hpp"
#include "providers/jiltv/JiltvAssetLoader.hpp"
#include "providers/jiltv/JiltvTexture.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "singletons/WindowManager.hpp"
#include "util/AnimatedPaintTick.hpp"
#include "util/DebugCount.hpp"
#include "util/Helpers.hpp"
#include "util/MemoryReclaimer.hpp"
#include "util/PostToThread.hpp"

#include <boost/functional/hash.hpp>
#include <QBuffer>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <numeric>
#include <utility>

const auto IMAGE_POOL_CLEANUP_INTERVAL = std::chrono::seconds(30);

constexpr int MAX_LOAD_RETRIES = 6;
constexpr int MAX_JILTV_WAITS = 40;
constexpr int JILTV_WAIT_MS = 50;
const auto IMAGE_POOL_IMAGE_LIFETIME = std::chrono::minutes(1);

// once decoded frames use more than IMAGE_POOL_MAX_BYTES, the least recently
// used animated images are evicted until IMAGE_POOL_TARGET_BYTES are left,
// instead of waiting for IMAGE_POOL_IMAGE_LIFETIME
constexpr int64_t IMAGE_POOL_MAX_BYTES = 128LL * 1024 * 1024;
constexpr int64_t IMAGE_POOL_TARGET_BYTES = 96LL * 1024 * 1024;
// images painted this recently are still on screen, never evict them
const auto IMAGE_POOL_ACTIVE_IMAGE_GRACE = std::chrono::seconds(5);
// freeing less than this isn't worth asking the allocator to give memory back
constexpr int64_t IMAGE_POOL_RELIEF_BYTES = 8LL * 1024 * 1024;
// decoders of partially decoded animations that weren't painted for this long
// are closed (and reopened if the animation is shown again)
const auto IMAGE_POOL_DECODER_IDLE = std::chrono::seconds(10);

namespace {

using namespace chatterino;

std::pair<QSize, bool> limitedAutoScaleSize(
    QSize original, std::optional<uint16_t> optAutoScale)
{
    if (!optAutoScale)
    {
        return {original, false};
    }
    // 2x ought to be enough for everyone.
    int maxAutoScale = *optAutoScale * 2;
    int maxDim = std::max({original.width(), original.height(), 1});
    if (maxDim <= maxAutoScale)
    {
        return {original, false};
    }
    return {
        original.scaled({maxAutoScale, maxAutoScale}, Qt::KeepAspectRatio)
            .expandedTo({1, 1}),
        true,
    };
}

}  // namespace

namespace chatterino {

/// The clock of images that play with animated paints (Image::usePaintClock)
std::shared_ptr<uint64_t> paintClock()
{
    static const auto clock = std::make_shared<uint64_t>(0);
    return clock;
}

}  // namespace chatterino

namespace chatterino::detail {

namespace {

int64_t frameBytes(const QPixmap &pixmap)
{
    const auto size = pixmap.size();
    return int64_t{size.width()} * size.height() * pixmap.depth() / 8;
}

// Animations are decoded while they play. When the frames buffered ahead of
// the playback position cover less than this, the next batch is decoded.
constexpr uint64_t STREAM_LOOKAHEAD_MS = 400;
// A batch stops after this much animation time or this many frames
constexpr int64_t STREAM_BATCH_MS = 1000;
constexpr qsizetype STREAM_BATCH_MAX_FRAMES = 24;
// The first batch is small, so the emote shows up as soon as possible
constexpr int64_t STREAM_INITIAL_MS = 300;
constexpr qsizetype STREAM_INITIAL_MAX_FRAMES = 8;
// Open decoders of partially decoded animations. An open AV1 decoder keeps
// its reference frames and scratch buffers, so only the most recently shown
// animations keep theirs; the others are reopened when they're shown again.
constexpr size_t MAX_LIVE_DECODERS = 32;

// Requests for images that are shown are decoded first. Playback batches go
// before new images, a stalled animation is more visible than an emote that
// appears a few milliseconds later.
constexpr int DECODE_PRIORITY_LOAD = 0;
constexpr int DECODE_PRIORITY_PLAYBACK = 1;
constexpr int DECODE_PRIORITY_SEVENTV = -1;

constexpr qint64 IMAGE_REFRESH_MS = 33;

std::atomic<QThreadPool *> decodePoolInstance{nullptr};
std::atomic<QThreadPool *> jiltvDecodePoolInstance{nullptr};
std::once_flag decodePoolOnce;

void shutdownDecodePool()
{
    for (auto *instance : {&decodePoolInstance, &jiltvDecodePoolInstance})
    {
        auto *pool = instance->exchange(nullptr);
        if (pool != nullptr)
        {
            pool->clear();
            pool->waitForDone();
            delete pool;
        }
    }
}

/// All image decoding runs on this pool. Before, decoding ran in network
/// callbacks on the global pool (up to idealThreadCount() at once), while
/// other network callbacks and cache reads waited behind it.
QThreadPool *decodePool(bool jiltv = false)
{
    std::call_once(decodePoolOnce, [] {
        const auto makePool = [](const QString &name) {
            auto *pool = new QThreadPool;
            pool->setObjectName(name);
            pool->setMaxThreadCount(imageDecodeThreadCount());
            pool->setExpiryTimeout(30'000);
            return pool;
        };
        decodePoolInstance.store(makePool(QStringLiteral("ImageDecoder")));
        jiltvDecodePoolInstance.store(
            makePool(QStringLiteral("JiltvImageDecoder")));
        qAddPostRoutine(shutdownDecodePool);
    });
    return jiltv ? jiltvDecodePoolInstance.load() : decodePoolInstance.load();
}

/// Queues a refresh of the chat views after images got their frames. Images
/// that load in the same event loop iteration share one refresh.
///
/// @param relayout Whether a loaded image's size differs from the size it
///                 was laid out with. Otherwise a repaint is enough: an
///                 animated image is painted on top of the message buffers
///                 every time.
void requestImageRefresh(bool relayout)
{
    static bool relayoutQueued = false;
    static bool repaintQueued = false;
    static QElapsedTimer sinceRefresh;

    assertInGuiThread();
    if (relayout)
    {
        if (relayoutQueued)
        {
            return;
        }
        relayoutQueued = true;
    }
    else
    {
        if (relayoutQueued || repaintQueued)
        {
            return;
        }
        repaintQueued = true;
    }

    const auto elapsed =
        sinceRefresh.isValid() ? sinceRefresh.elapsed() : IMAGE_REFRESH_MS;
    QTimer::singleShot(
        std::max<qint64>(0, IMAGE_REFRESH_MS - elapsed), qApp, [] {
            sinceRefresh.start();
            const bool relayout = std::exchange(relayoutQueued, false);
            const bool repaint = std::exchange(repaintQueued, false);
            auto *app = tryGetApp();
            if (app == nullptr)
            {
                return;
            }
            if (relayout)
            {
                app->getWindows()->forceLayoutChannelViews();
            }
            else if (repaint)
            {
                app->getWindows()->repaintVisibleChatWidgets();
            }
        });
}

}  // namespace

int normalizeFrameDuration(int delayMs)
{
    if (delayMs <= 10)
    {
        delayMs = 100;
    }
    return std::max(20, delayMs);
}

int imageDecodeThreadCount()
{
    // Decoding is CPU bound and emotes are small: a few threads keep up with
    // busy chats and leave the other cores to the GUI thread.
    return std::clamp(QThread::idealThreadCount() / 4, 2, 4);
}

/// How frames are read from an image's data. Kept to reopen a decoder.
struct DecodeParams {
    Url url;
    /// Passed to QImageReader::setScaledSize if valid
    QSize readerScaledSize;
    /// Every frame is scaled to this size (smoothly) after it's read
    std::optional<QSize> rescale;
    bool jiltv = false;
};

/// Reads the frames of an image one by one. Only used by one thread at a
/// time; it's handed between the decode pool and the GUI thread.
class FrameDecoder
{
public:
    explicit FrameDecoder(QByteArray data)
        : data_(std::move(data))
    {
        this->buffer_.setBuffer(&this->data_);
        this->buffer_.open(QIODevice::ReadOnly);
        // The decoder moves between threads and may be destroyed on any of
        // them. The buffer never uses events, take it out of every thread.
        this->buffer_.moveToThread(nullptr);
        this->reader_.setDevice(&this->buffer_);
    }

    ~FrameDecoder() = default;
    FrameDecoder(const FrameDecoder &) = delete;
    FrameDecoder &operator=(const FrameDecoder &) = delete;
    FrameDecoder(FrameDecoder &&) = delete;
    FrameDecoder &operator=(FrameDecoder &&) = delete;

    /// Opens a decoder again and skips the frames that were already read
    static std::shared_ptr<FrameDecoder> reopen(const QByteArray &data,
                                                const DecodeParams &params,
                                                int consumed)
    {
        auto decoder = std::make_shared<FrameDecoder>(data);
        if (!decoder->reader_.canRead())
        {
            return nullptr;
        }
        decoder->count_ = decoder->reader_.imageCount();
        if (decoder->count_ <= 0)
        {
            return nullptr;
        }
        if (params.readerScaledSize.isValid())
        {
            decoder->reader_.setScaledSize(params.readerScaledSize);
        }
        while (decoder->next_ < consumed && !decoder->atEnd())
        {
            QImage skipped;
            int delay = 0;
            std::ignore = decoder->read(&skipped, &delay);
            ++decoder->next_;
        }
        return decoder;
    }

    QImageReader &reader()
    {
        return this->reader_;
    }

    void setImageCount(int count)
    {
        this->count_ = count;
    }

    int imageCount() const
    {
        return this->count_;
    }

    /// Number of frames read (or attempted) so far
    int consumed() const
    {
        return this->next_;
    }

    bool atEnd() const
    {
        return this->next_ >= this->count_;
    }

    /// Reads the next frame. Frames that fail to read are skipped, like
    /// readFrames() does.
    std::optional<Frame> next(const DecodeParams &params)
    {
        while (this->next_ < this->count_)
        {
            ++this->next_;
            QImage image;
            int delay = 0;
            if (!this->read(&image, &delay) || image.isNull())
            {
                continue;
            }
            const int duration = normalizeFrameDuration(delay);
            if (params.rescale)
            {
                assert(!isGuiThread());
                // We're not on the main thread - put some effort into scaling.
                image = image.scaled(*params.rescale, Qt::IgnoreAspectRatio,
                                     Qt::SmoothTransformation);
            }
            return Frame{
                .image = QPixmap::fromImage(std::move(image)),
                .duration = duration,
            };
        }
        return std::nullopt;
    }

    /// Reads frames until they cover `maxDurationMs` or `maxFrames` frames
    QList<Frame> nextBatch(const DecodeParams &params, int64_t maxDurationMs,
                           qsizetype maxFrames)
    {
        QList<Frame> frames;
        int64_t duration = 0;
        while (frames.size() < maxFrames && duration < maxDurationMs)
        {
            auto frame = this->next(params);
            if (!frame)
            {
                break;
            }
            duration += frame->duration;
            frames.append(std::move(*frame));
        }
        return frames;
    }

private:
    bool read(QImage *image, int *delay)
    {
        if (!this->reader_.read(image))
        {
            return false;
        }
        *delay = this->reader_.nextImageDelay();
        return true;
    }

    // declaration order matters: the reader reads from the buffer, which
    // reads from data_
    QByteArray data_;
    QBuffer buffer_;
    QImageReader reader_;
    int count_ = 0;
    int next_ = 0;
};

/// An animation that's decoded while it plays.
///
/// Before, every animated image was decoded completely as soon as it was
/// first shown. In a busy chat an emote is often on screen for less than a
/// second, while it has 85 frames on average (7TV), so most of that work (and
/// memory) was for frames nobody saw. Here only the first few frames are
/// decoded up front; more are decoded on the image decode pool when the
/// playback gets close to the end of what's decoded. Once every frame is
/// decoded, the animation loops from memory like a fully decoded one.
///
/// Every occurrence of an emote shares the Image and thus this stream: frames
/// are decoded once and stored once.
///
/// Everything here is only used on the GUI thread. Decode jobs get the
/// decoder (and a weak reference to the stream) and post their frames back.
struct AnimationStream : std::enable_shared_from_this<AnimationStream> {
    AnimationStream(QList<Frame> initialFrames,
                    std::shared_ptr<FrameDecoder> decoder_, QByteArray encoded_,
                    DecodeParams params_)
        : expectedFrames(decoder_ ? decoder_->imageCount()
                                  : static_cast<int>(initialFrames.size()))
        , consumed(decoder_ ? decoder_->consumed() : 0)
        , complete(decoder_ == nullptr || decoder_->atEnd())
        , decoder(complete ? nullptr : std::move(decoder_))
        , encoded(complete ? QByteArray{} : std::move(encoded_))
        , params(std::move(params_))
    {
        this->appendFrames(std::move(initialFrames), false);
        if (this->params.jiltv)
            DebugCount::increase(DebugObject::JiltvAnimationEncodedBytes,
                                 this->encoded.size());
    }

    ~AnimationStream()
    {
        if (this->params.jiltv)
            DebugCount::decrease(DebugObject::JiltvAnimationEncodedBytes,
                                 this->encoded.size());
    }
    AnimationStream(const AnimationStream &) = delete;
    AnimationStream &operator=(const AnimationStream &) = delete;
    AnimationStream(AnimationStream &&) = delete;
    AnimationStream &operator=(AnimationStream &&) = delete;

    bool animated() const
    {
        if (this->complete)
        {
            return this->frames.size() > 1;
        }
        return this->expectedFrames > 1;
    }

    void startPlayback(GIFTimer *timer)
    {
        this->clock = timer->clock();
        this->start = *this->clock;
        this->cachedPosition = ~uint64_t{0};
    }

    /// Plays on `absoluteClock` (ms) instead of the GIF timer: once fully
    /// decoded, the loop position is the clock modulo the loop length, so
    /// every image on this clock is in phase with it.
    void useAbsoluteClock(std::shared_ptr<const uint64_t> absoluteClock)
    {
        this->clock = std::move(absoluteClock);
        this->start = *this->clock;
        this->absolute = true;
        this->cachedPosition = ~uint64_t{0};
    }

    std::optional<QPixmap> current()
    {
        if (this->frames.empty())
        {
            return std::nullopt;
        }
        if (!this->clock)
        {
            return this->frames.front().image;
        }

        const auto now = *this->clock;
        if (now != this->cachedPosition)
        {
            this->cachedPosition = now;
            this->lastShown = std::chrono::steady_clock::now();

            // unsigned arithmetic: `start` may wrap below zero after a stall,
            // `now - start` is still the elapsed time
            uint64_t elapsed = now - this->start;
            const uint64_t decodedEnd = this->frameEnds.back();
            uint64_t position = 0;
            if (this->complete)
            {
                position =
                    this->absolute ? now % decodedEnd : elapsed % decodedEnd;
            }
            else
            {
                if (elapsed >= decodedEnd)
                {
                    // Playback reached the end of what's decoded (the image
                    // wasn't shown for a while, or decoding is behind). Hold
                    // the last decoded frame instead of skipping frames.
                    elapsed = decodedEnd - 1;
                    this->start = now - elapsed;
                    DebugCount::increase(DebugObject::AnimationFramesHeld);
                }
                position = elapsed;
                if (!this->decoding &&
                    decodedEnd - elapsed <= STREAM_LOOKAHEAD_MS)
                {
                    this->requestMore();
                }
            }
            this->currentIndex = std::distance(
                this->frameEnds.begin(),
                std::ranges::upper_bound(this->frameEnds, position));
        }
        return this->frames[this->currentIndex].image;
    }

    void requestMore();
    void onDecoded(QList<Frame> more, std::shared_ptr<FrameDecoder> decoder_,
                   int consumed_, bool done);

    void releaseDecoder()
    {
        // `encoded` stays, the decoder can be reopened from it
        this->decoder.reset();
    }

    /// @returns the number of bytes the new frames use
    int64_t appendFrames(QList<Frame> more, bool account)
    {
        int64_t added = 0;
        uint64_t end = this->frameEnds.empty() ? 0 : this->frameEnds.back();
        this->frameEnds.reserve(this->frameEnds.size() + more.size());
        for (auto &frame : more)
        {
            end += frame.duration;
            this->frameEnds.push_back(end);
            added += frameBytes(frame.image);
            this->frames.append(std::move(frame));
        }
        this->bytes += added;
        if (account && added > 0)
        {
            DebugCount::increase(DebugObject::BytesImageCurrent, added);
            DebugCount::increase(DebugObject::BytesImageLoaded, added);
        }
        return added;
    }

    QList<Frame> frames;
    /// End of each frame on the animation's timeline (ms)
    std::vector<uint64_t> frameEnds;
    int64_t bytes = 0;

    /// Number of frames the image says it has
    int expectedFrames = 0;
    /// Frames the decoder has read (or tried to); where a reopened decoder
    /// continues
    int consumed = 0;
    /// Whether every frame is decoded
    bool complete = false;
    /// Whether a decode job for this stream is queued or running. While it
    /// is, the job owns the decoder.
    bool decoding = false;
    std::shared_ptr<FrameDecoder> decoder;
    /// The encoded image, kept until every frame is decoded
    QByteArray encoded;
    DecodeParams params;

    std::shared_ptr<const uint64_t> clock;
    /// Clock value at which the animation's timeline starts
    uint64_t start = 0;
    /// The clock is absolute (useAbsoluteClock)
    bool absolute = false;
    uint64_t cachedPosition = ~uint64_t{0};
    qsizetype currentIndex = 0;
    std::chrono::steady_clock::time_point lastShown =
        std::chrono::steady_clock::now();
};

namespace {

/// Streams with an open decoder: idle ones and those a decode job is
/// running for. Only used on the GUI thread.
std::vector<std::weak_ptr<AnimationStream>> &liveDecoders()
{
    static std::vector<std::weak_ptr<AnimationStream>> streams;
    return streams;
}

void pruneLiveDecoders()
{
    std::erase_if(liveDecoders(), [](const auto &weak) {
        auto stream = weak.lock();
        return !stream || (!stream->decoder && !stream->decoding);
    });
    DebugCount::set(DebugObject::AnimationLiveDecoders,
                    static_cast<int64_t>(liveDecoders().size()));
}

void trackLiveDecoder(const std::shared_ptr<AnimationStream> &stream)
{
    assertInGuiThread();
    pruneLiveDecoders();
    auto &streams = liveDecoders();
    const bool tracked = std::ranges::any_of(streams, [&](const auto &weak) {
        return !weak.owner_before(stream) && !stream.owner_before(weak);
    });
    if (!tracked)
    {
        streams.emplace_back(stream);
    }

    while (streams.size() > MAX_LIVE_DECODERS)
    {
        // Close the idle decoder of the animation shown least recently.
        // Decoders a job is running for can't be closed now.
        auto oldest = streams.end();
        std::chrono::steady_clock::time_point oldestShown;
        for (auto it = streams.begin(); it != streams.end(); ++it)
        {
            // pruned above, every entry is alive
            auto candidate = it->lock();
            if (candidate->decoder &&
                (oldest == streams.end() || candidate->lastShown < oldestShown))
            {
                oldest = it;
                oldestShown = candidate->lastShown;
            }
        }
        if (oldest == streams.end())
        {
            break;
        }
        oldest->lock()->releaseDecoder();
        streams.erase(oldest);
    }
}

void runDecodeBatch(const std::weak_ptr<AnimationStream> &weak,
                    std::shared_ptr<FrameDecoder> decoder,
                    const QByteArray &encoded, const DecodeParams &params,
                    int consumed, std::chrono::steady_clock::time_point queued)
{
    if (isAppAboutToQuit() || weak.expired())
    {
        // the image was unloaded, nobody needs these frames
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    DebugCount::increase(DebugObject::ImageDecodeJobs);
    DebugCount::increase(
        DebugObject::ImageDecodeQueueUs,
        std::chrono::duration_cast<std::chrono::microseconds>(started - queued)
            .count());

    if (!decoder)
    {
        decoder = FrameDecoder::reopen(encoded, params, consumed);
    }

    QList<Frame> frames;
    bool done = true;
    if (decoder)
    {
        frames = decoder->nextBatch(params, STREAM_BATCH_MS,
                                    STREAM_BATCH_MAX_FRAMES);
        consumed = decoder->consumed();
        done = decoder->atEnd();
    }
    if (done)
    {
        // free the codec here, not on the GUI thread
        decoder.reset();
    }
    DebugCount::increase(DebugObject::ImageFramesDecoded, frames.size());
    DebugCount::increase(DebugObject::ImageDecodeUs,
                         std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - started)
                             .count());

    if (isAppAboutToQuit())
    {
        return;
    }
    postToGuiThread([weak, decoder = std::move(decoder),
                     frames = std::move(frames), consumed, done]() mutable {
        if (auto stream = weak.lock())
        {
            stream->onDecoded(std::move(frames), std::move(decoder), consumed,
                              done);
        }
    });
}

}  // namespace

void AnimationStream::requestMore()
{
    assertInGuiThread();
    auto *pool = decodePool(this->params.jiltv);
    if (pool == nullptr || isAppAboutToQuit())
    {
        return;
    }

    this->decoding = true;
    // a released decoder is reopened by this job
    trackLiveDecoder(this->shared_from_this());
    pool->start(
        [weak = this->weak_from_this(), decoder = std::move(this->decoder),
         encoded = this->encoded, params = this->params,
         consumed = this->consumed,
         queued = std::chrono::steady_clock::now()]() mutable {
            runDecodeBatch(weak, std::move(decoder), encoded, params, consumed,
                           queued);
        },
        DECODE_PRIORITY_PLAYBACK);
}

void AnimationStream::onDecoded(QList<Frame> more,
                                std::shared_ptr<FrameDecoder> decoder_,
                                int consumed_, bool done)
{
    assertInGuiThread();
    this->decoding = false;
    this->consumed = consumed_;
    this->appendFrames(std::move(more), true);

    if (done)
    {
        this->complete = true;
        this->decoder.reset();
        if (this->params.jiltv)
            DebugCount::decrease(DebugObject::JiltvAnimationEncodedBytes,
                                 this->encoded.size());
        this->encoded = {};
        // the loop length is known now
        this->cachedPosition = ~uint64_t{0};
    }
    else
    {
        this->decoder = std::move(decoder_);
        trackLiveDecoder(this->shared_from_this());
    }

#ifndef DISABLE_IMAGE_EXPIRATION_POOL
    ImageExpirationPool::instance().requestBudgetCheck();
#endif
}

size_t releaseIdleAnimationDecoders(std::chrono::milliseconds idle)
{
    assertInGuiThread();
    pruneLiveDecoders();
    const auto now = std::chrono::steady_clock::now();
    size_t released = 0;
    std::erase_if(liveDecoders(), [&](const auto &weak) {
        auto stream = weak.lock();
        if (stream && stream->decoder && now - stream->lastShown >= idle)
        {
            stream->releaseDecoder();
            ++released;
            return true;
        }
        return false;
    });
    return released;
}

size_t liveAnimationDecoderCount()
{
    assertInGuiThread();
    pruneLiveDecoders();
    return liveDecoders().size();
}

struct Frames::Storage {
    Storage() = default;
    virtual ~Storage() = default;
    Storage(const Storage &) = delete;
    Storage &operator=(const Storage &) = delete;
    Storage(Storage &&) = delete;
    Storage &operator=(Storage &&) = delete;

    virtual int64_t memoryUsage() const = 0;
    virtual bool empty() const = 0;
    virtual bool animated() const = 0;
    virtual void start(GIFTimer *timer) = 0;
    virtual void useClock(std::shared_ptr<const uint64_t> clock) = 0;
    virtual std::optional<QPixmap> current() const = 0;
    virtual std::optional<QSize> frameSize() const = 0;
};

/// Stores all decoded frames in memory.
struct Frames::CachedFrames : Storage {
    CachedFrames() = default;
    explicit CachedFrames(QList<Frame> frames)
        : items(std::move(frames))
    {
    }
    ~CachedFrames() override = default;
    CachedFrames(const CachedFrames &) = delete;
    CachedFrames &operator=(const CachedFrames &) = delete;
    CachedFrames(CachedFrames &&) = delete;
    CachedFrames &operator=(CachedFrames &&) = delete;

    int64_t memoryUsage() const override
    {
        int64_t usage = 0;
        for (const auto &frame : this->items)
        {
            usage += frameBytes(frame.image);
        }
        return usage;
    }

    bool empty() const override
    {
        return this->items.empty();
    }

    bool animated() const override
    {
        return this->items.size() > 1;
    }

    void start(GIFTimer *timer) override
    {
        if (!this->animated())
        {
            return;
        }

        this->animationClock = timer->clock();
        this->cachedPosition = ~uint64_t{0};
        uint64_t end = 0;
        this->frameEnds.reserve(this->items.size());
        for (const auto &frame : this->items)
        {
            end += frame.duration;
            this->frameEnds.push_back(end);
        }
    }

    void useClock(std::shared_ptr<const uint64_t> clock) override
    {
        if (this->animated() && !this->frameEnds.empty())
        {
            this->animationClock = std::move(clock);
            this->cachedPosition = ~uint64_t{0};
        }
    }

    std::optional<QPixmap> current() const override
    {
        if (this->empty())
        {
            return std::nullopt;
        }
        // Resolve requested images against the shared clock without ticking
        // every loaded image, including images in invisible tabs.
        if (this->animationClock && !this->frameEnds.empty() &&
            this->frameEnds.back() > 0)
        {
            const auto clock = *this->animationClock;
            if (this->cachedPosition != clock)
            {
                const auto position = clock % this->frameEnds.back();
                const auto frame = std::upper_bound(
                    this->frameEnds.begin(), this->frameEnds.end(), position);
                this->currentIndex =
                    std::distance(this->frameEnds.begin(), frame);
                this->cachedPosition = clock;
            }
            return this->items[this->currentIndex].image;
        }
        return this->items.front().image;
    }

    std::optional<QSize> frameSize() const override
    {
        if (this->empty())
        {
            return std::nullopt;
        }
        return this->items.front().image.size();
    }

    QList<Frame> items;
    std::shared_ptr<const uint64_t> animationClock;
    std::vector<uint64_t> frameEnds;
    mutable uint64_t cachedPosition = ~uint64_t{0};
    mutable qsizetype currentIndex = 0;
};

/// Frames of an animation that's decoded while it plays
struct Frames::StreamedFrames : Storage {
    explicit StreamedFrames(std::shared_ptr<AnimationStream> stream_)
        : stream(std::move(stream_))
    {
    }
    ~StreamedFrames() override = default;
    StreamedFrames(const StreamedFrames &) = delete;
    StreamedFrames &operator=(const StreamedFrames &) = delete;
    StreamedFrames(StreamedFrames &&) = delete;
    StreamedFrames &operator=(StreamedFrames &&) = delete;

    int64_t memoryUsage() const override
    {
        return this->stream->bytes;
    }

    bool empty() const override
    {
        return this->stream->frames.empty();
    }

    bool animated() const override
    {
        return this->stream->animated();
    }

    void start(GIFTimer *timer) override
    {
        this->stream->startPlayback(timer);
    }

    void useClock(std::shared_ptr<const uint64_t> clock) override
    {
        if (this->animated())
        {
            this->stream->useAbsoluteClock(std::move(clock));
        }
    }

    std::optional<QPixmap> current() const override
    {
        return this->stream->current();
    }

    std::optional<QSize> frameSize() const override
    {
        if (this->stream->frames.empty())
        {
            return std::nullopt;
        }
        return this->stream->frames.front().image.size();
    }

    std::shared_ptr<AnimationStream> stream;
};

Frames::Frames()
    : storage_(std::make_unique<CachedFrames>())
{
    DebugCount::increase(DebugObject::Image);
}

Frames::Frames(std::shared_ptr<AnimationStream> stream)
    : storage_(std::make_unique<StreamedFrames>(std::move(stream)))
{
    this->initialize();
}

Frames::Frames(QList<Frame> &&frames)
    : storage_(std::make_unique<CachedFrames>(std::move(frames)))
{
    this->initialize();
}

void Frames::initialize()
{
    assertInGuiThread();
    auto *app = tryGetApp();
    if (app == nullptr)
    {
        qCDebug(chatterinoImage)
            << "Frames constructor called while app is shutting down";
        return;
    }

    DebugCount::increase(DebugObject::Image);
    if (!this->empty())
    {
        DebugCount::increase(DebugObject::LoadedImage);
    }

    if (this->animated())
    {
        DebugCount::increase(DebugObject::AnimatedImage);

        this->storage_->start(app->getEmotes()->getGIFTimer());
    }

    DebugCount::increase(DebugObject::BytesImageCurrent, this->memoryUsage());
    DebugCount::increase(DebugObject::BytesImageLoaded, this->memoryUsage());
}

Frames::~Frames()
{
    assertInGuiThread();
    DebugCount::decrease(DebugObject::Image);
    if (!this->empty())
    {
        DebugCount::decrease(DebugObject::LoadedImage);
    }

    if (this->animated())
    {
        DebugCount::decrease(DebugObject::AnimatedImage);
    }
    DebugCount::decrease(DebugObject::BytesImageCurrent, this->memoryUsage());
    DebugCount::increase(DebugObject::BytesImageUnloaded, this->memoryUsage());
}

int64_t Frames::memoryUsage() const
{
    return this->storage_->memoryUsage();
}

void Frames::clear()
{
    assertInGuiThread();
    if (!this->empty())
    {
        DebugCount::decrease(DebugObject::LoadedImage);
    }
    DebugCount::decrease(DebugObject::BytesImageCurrent, this->memoryUsage());
    DebugCount::increase(DebugObject::BytesImageUnloaded, this->memoryUsage());

    this->storage_ = std::make_unique<CachedFrames>();
}

bool Frames::empty() const
{
    return this->storage_->empty();
}

bool Frames::animated() const
{
    return this->storage_->animated();
}

void Frames::useClock(std::shared_ptr<const uint64_t> clock)
{
    this->storage_->useClock(std::move(clock));
}

std::optional<QPixmap> Frames::current() const
{
    return this->storage_->current();
}

std::optional<QSize> Frames::frameSize() const
{
    return this->storage_->frameSize();
}

QList<Frame> readFrames(QImageReader &reader, const Url &url,
                        std::optional<QSize> rescale)
{
    QList<Frame> frames;
    frames.reserve(reader.imageCount());

    for (int index = 0; index < reader.imageCount(); ++index)
    {
        auto pixmap = QPixmap::fromImageReader(&reader);
        if (!pixmap.isNull())
        {
            const int duration =
                normalizeFrameDuration(reader.nextImageDelay());

            if (rescale)
            {
                assert(!isGuiThread());
                // We're not on the main thread - put some effort into scaling.
                pixmap = pixmap.scaled(*rescale, Qt::IgnoreAspectRatio,
                                       Qt::SmoothTransformation);
            }

            frames.append(Frame{
                .image = std::move(pixmap),
                .duration = duration,
            });
        }
    }

    if (frames.empty())
    {
        qCDebug(chatterinoImage) << "Error while reading image" << url.string
                                 << ": '" << reader.errorString() << "'";
    }

    return frames;
}

namespace {

std::unique_ptr<Frames> makeStreamedFrames(
    QList<Frame> frames, std::shared_ptr<FrameDecoder> decoder, QByteArray data,
    DecodeParams params)
{
    assertInGuiThread();
    if (decoder && decoder->atEnd())
    {
        decoder.reset();
    }
    auto stream =
        std::make_shared<AnimationStream>(std::move(frames), std::move(decoder),
                                          std::move(data), std::move(params));
    if (stream->decoder)
    {
        trackLiveDecoder(stream);
    }
    return std::make_unique<Frames>(std::move(stream));
}

}  // namespace

std::unique_ptr<Frames> openStreamedFrames(const QByteArray &data,
                                           qsizetype initialMaxFrames)
{
    assertInGuiThread();
    auto decoder = std::make_shared<FrameDecoder>(data);
    if (!decoder->reader().canRead())
    {
        return nullptr;
    }
    decoder->setImageCount(decoder->reader().imageCount());
    if (decoder->imageCount() <= 0)
    {
        return nullptr;
    }
    DecodeParams params{.url = Url{QStringLiteral("streamed")}};
    auto frames =
        decoder->nextBatch(params, STREAM_INITIAL_MS, initialMaxFrames);
    if (frames.empty())
    {
        return nullptr;
    }
    return makeStreamedFrames(std::move(frames), std::move(decoder), data,
                              std::move(params));
}

/// Loads images: decodes their data on the decode pool and gives them their
/// frames on the GUI thread
struct ImageLoader {
    static const std::shared_ptr<void> &jiltvLoadToken()
    {
        static const std::shared_ptr<void> token = std::make_shared<int>(0);
        return token;
    }

    static bool jiltvLoading()
    {
        return jiltvLoadToken().use_count() > 1;
    }

    static bool isSeventvUrl(const Url &url)
    {
        return url.string.startsWith(u"https://cdn.7tv.app/");
    }

    /// What decoding needs to know about an image, read on the GUI thread
    struct Request {
        std::weak_ptr<Image> image;
        Url url;
        QSize expectedSize;
        bool useExpectedSizeForRead = false;
        std::optional<uint16_t> autoScale;
        bool jiltv = false;
        bool seventv = false;
        std::shared_ptr<void> jiltvPending;
        /// When the image was asked to load (diagnostics)
        std::chrono::steady_clock::time_point requested;
        /// When the data was handed to the decode pool (diagnostics)
        std::chrono::steady_clock::time_point queued;
    };

    static Request makeRequest(const Image &image)
    {
        return {
            .image = std::const_pointer_cast<Image>(image.shared_from_this()),
            .url = image.url_,
            .expectedSize = image.expectedSize_,
            .useExpectedSizeForRead = image.useExpectedSizeForRead_,
            .autoScale = image.autoScale_,
            .jiltv = image.source_ == Image::Source::Jiltv,
            .seventv = isSeventvUrl(image.url_),
            .jiltvPending = image.source_ == Image::Source::Jiltv
                                ? jiltvLoadToken()
                                : nullptr,
            .requested = std::chrono::steady_clock::now(),
        };
    }

    /// Decodes `data` on the decode pool
    static void decodeAsync(Request request, QByteArray data)
    {
        auto *pool = decodePool(request.jiltv);
        if (pool == nullptr || isAppAboutToQuit())
        {
            return;
        }
        request.queued = std::chrono::steady_clock::now();
        const int priority =
            request.seventv ? DECODE_PRIORITY_SEVENTV : DECODE_PRIORITY_LOAD;
        pool->start(
            [request = std::move(request), data = std::move(data)]() mutable {
                decode(request, std::move(data));
            },
            priority);
    }

    static void decode(const Request &request, QByteArray data)
    {
        if (isAppAboutToQuit() || request.image.expired())
        {
            // unloaded before it got its turn
            return;
        }
        const auto started = std::chrono::steady_clock::now();
        DebugCount::increase(DebugObject::ImageDecodeJobs);
        if (request.queued.time_since_epoch().count() != 0)
        {
            DebugCount::increase(
                DebugObject::ImageDecodeQueueUs,
                std::chrono::duration_cast<std::chrono::microseconds>(
                    started - request.queued)
                    .count());
        }
        struct Done {
            const Request &request;
            std::chrono::steady_clock::time_point started;
            ~Done()
            {
                const auto now = std::chrono::steady_clock::now();
                DebugCount::increase(
                    DebugObject::ImageDecodeUs,
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        now - this->started)
                        .count());
                DebugCount::increase(DebugObject::ImageFirstFrames);
                DebugCount::increase(
                    DebugObject::ImageFirstFrameUs,
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        now - this->request.requested)
                        .count());
            }
        } done{request, started};

        auto decoder = std::make_shared<FrameDecoder>(data);
        auto &reader = decoder->reader();

        if (!reader.canRead())
        {
            qCDebug(chatterinoImage)
                << "Error: image cant be read " << request.url.string;
            setEmpty(request.image, false);
            return;
        }

        const auto size = reader.size();
        if (size.isEmpty())
        {
            setEmpty(request.image, false);
            return;
        }

        decoder->setImageCount(reader.imageCount());
        if (decoder->imageCount() <= 0)
        {
            qCDebug(chatterinoImage)
                << "Error: image has less than 1 frame " << request.url.string
                << ": " << reader.errorString();
            setEmpty(request.image, false);
            return;
        }

        // Autoscaled images only use expectedSize_ as a layout placeholder.
        // Decoding at that size throws away the source pixels (JilChat badges
        // are 128px and would become an 18px bitmap).
        if (request.useExpectedSizeForRead && !request.autoScale)
        {
            reader.setScaledSize(request.expectedSize);
        }

        auto [limitedSize, needsLimit] = limitedAutoScaleSize(
            reader.scaledSize().isValid() ? reader.scaledSize() : size,
            request.autoScale);

        // use "double" to prevent int overflows
        if (double(limitedSize.width()) * double(limitedSize.height()) *
                double(decoder->imageCount()) * 4.0 >
            double(Image::maxBytesRam))
        {
            qCDebug(chatterinoImage) << "image too large in RAM";
            setEmpty(request.image, true);
            return;
        }

        if (needsLimit)
        {
            reader.setScaledSize(limitedSize);
        }

        DecodeParams params{
            .url = request.url,
            .readerScaledSize = reader.scaledSize(),
            .rescale = makeConditionedOptional(needsLimit, limitedSize),
            .jiltv = request.jiltv,
        };

        if (decoder->imageCount() == 1)
        {
            auto frames = decoder->nextBatch(params, STREAM_INITIAL_MS, 1);
            if (frames.empty())
            {
                qCDebug(chatterinoImage)
                    << "Error while reading image" << request.url.string
                    << ": '" << reader.errorString() << "'";
            }
            assignFrames(request.image, std::move(frames));
            return;
        }

        auto frames = decoder->nextBatch(params, STREAM_INITIAL_MS,
                                         STREAM_INITIAL_MAX_FRAMES);
        if (frames.empty())
        {
            qCDebug(chatterinoImage)
                << "Error while reading image" << request.url.string << ": '"
                << reader.errorString() << "'";
            assignFrames(request.image, {});
            return;
        }
        if (decoder->atEnd())
        {
            // fully decoded: free the codec here, not on the GUI thread
            decoder.reset();
        }

        install(request.image,
                [frames = std::move(frames), decoder = std::move(decoder),
                 data = std::move(data), params = std::move(params)]() mutable {
                    return makeStreamedFrames(
                        std::move(frames), std::move(decoder), std::move(data),
                        std::move(params));
                });
    }

    static void setEmpty(const std::weak_ptr<Image> &weak, bool relayout)
    {
        if (auto shared = weak.lock())
        {
            shared->empty_ = true;
        }
        if (relayout)
        {
            postToGuiThread([] {
                requestImageRefresh(true);
            });
        }
    }

    /// Gives an image the frames `makeFrames` creates (on the GUI thread)
    static void install(std::weak_ptr<Image> weak, auto makeFrames)
    {
        postToGuiThread([weak = std::move(weak),
                         makeFrames = std::move(makeFrames)]() mutable {
            auto shared = weak.lock();
            if (!shared)
            {
                return;
            }

            const auto sizeBefore = shared->size();
            shared->frames_ = makeFrames();
            if (shared->autoScale_)
            {
                // FIXME: We should actually scale the pixmaps. However, we'd
                //        also need to cache that.
                auto frameSize = shared->frames_->frameSize();
                if (frameSize)
                {
                    shared->scale_ = static_cast<qreal>(*shared->autoScale_) /
                                     std::max(std::min(frameSize->width(),
                                                       frameSize->height()),
                                              1);
                }
            }

            // Static images are drawn into the message buffers, so they need
            // a layout pass that renders the buffers again. Animated images
            // are painted on top of the buffers on every paint: if the image
            // keeps the size it was laid out with, repainting is enough.
            const bool relayout =
                !shared->frames_->animated() || shared->size() != sizeBefore;
            requestImageRefresh(relayout);

#ifndef DISABLE_IMAGE_EXPIRATION_POOL
            ImageExpirationPool::instance().requestBudgetCheck();
#endif
        });
    }
};

void assignFrames(std::weak_ptr<Image> weak, QList<Frame> parsed)
{
    ImageLoader::install(std::move(weak),
                         [parsed = std::move(parsed)]() mutable {
                             return std::make_unique<Frames>(std::move(parsed));
                         });
}

std::vector<size_t> pickImageBudgetEvictions(
    const std::vector<ImageBudgetEntry> &entries, int64_t maxBytes,
    int64_t targetBytes)
{
    assert(targetBytes <= maxBytes);

    int64_t totalBytes = 0;
    std::vector<size_t> candidates;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        totalBytes += entries[i].bytes;
        if (entries[i].evictable && entries[i].bytes > 0)
        {
            candidates.push_back(i);
        }
    }

    if (totalBytes <= maxBytes)
    {
        return {};
    }

    std::ranges::stable_sort(candidates, [&](size_t left, size_t right) {
        return entries[left].lastUsed < entries[right].lastUsed;
    });

    std::vector<size_t> evictions;
    for (auto index : candidates)
    {
        if (totalBytes <= targetBytes)
        {
            break;
        }
        evictions.push_back(index);
        totalBytes -= entries[index].bytes;
    }

    return evictions;
}

}  // namespace chatterino::detail

namespace chatterino {

Image::~Image()
{
    if (!this->frames_ && this->url_.string.isEmpty())
    {
        // the static empty image is destroyed after the QApplication is gone,
        // so this must not create the pool or reach the isGuiThread call below
        return;
    }

#ifndef DISABLE_IMAGE_EXPIRATION_POOL
    ImageExpirationPool::instance().removeImagePtr(this);
#endif

    if (!this->frames_)
    {
        return;
    }

    if (isAppAboutToQuit())
    {
        if (this->frames_)
        {
            std::ignore = this->frames_.release();
        }
        return;
    }

    if (!isGuiThread())
    {
        postToThread([frames = this->frames_.release()]() {
            delete frames;
        });
    }
}

ImagePtr Image::fromUrl(const Url &url, qreal scale, QSize expectedSize,
                        Source source)
{
    struct CacheKey {
        Url url;
        qreal scale;
        QSize expectedSize;
        bool useExpectedSizeForRead;
        Source source;

        bool operator==(const CacheKey &other) const
        {
            return this->url == other.url && this->scale == other.scale &&
                   this->expectedSize == other.expectedSize &&
                   this->useExpectedSizeForRead ==
                       other.useExpectedSizeForRead &&
                   this->source == other.source;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey &key) const
        {
            size_t seed = qHash(key.url.string);
            boost::hash_combine(seed, key.scale);
            boost::hash_combine(seed, key.expectedSize.width());
            boost::hash_combine(seed, key.expectedSize.height());
            boost::hash_combine(seed, key.useExpectedSizeForRead);
            boost::hash_combine(seed, static_cast<int>(key.source));
            return seed;
        }
    };

    static std::unordered_map<CacheKey, std::weak_ptr<Image>, CacheKeyHash>
        cache;
    static std::mutex mutex;

    const CacheKey key{
        .url = url,
        .scale = scale,
        .expectedSize =
            expectedSize.isValid() ? expectedSize : (QSize(16, 16) * scale),
        .useExpectedSizeForRead = expectedSize.isValid(),
        .source = source,
    };

    std::lock_guard<std::mutex> lock(mutex);

    auto shared = cache[key].lock();

    if (!shared)
    {
        cache[key] = shared =
            ImagePtr(new Image(url, scale, expectedSize, source));
    }

    return shared;
}

ImagePtr Image::fromAutoscaledUrl(const Url &url, uint16_t autoScale,
                                  Source source)
{
    auto shared = Image::fromUrl(url, 1.0, {autoScale, autoScale}, source);
    shared->autoScale_ = autoScale;

    return shared;
}

ImagePtr Image::fromResourcePixmap(const QPixmap &pixmap, qreal scale)
{
    using key_t = std::pair<const QPixmap *, qreal>;
    static std::unordered_map<key_t, std::weak_ptr<Image>, boost::hash<key_t>>
        cache;
    static std::mutex mutex;

    std::lock_guard<std::mutex> lock(mutex);

    auto it = cache.find({&pixmap, scale});
    if (it != cache.end())
    {
        auto shared = it->second.lock();
        if (shared)
        {
            return shared;
        }

        cache.erase(it);
    }

    auto newImage = ImagePtr(new Image(scale));

    newImage->setPixmap(pixmap);

    cache.insert({{&pixmap, scale}, std::weak_ptr<Image>(newImage)});

    return newImage;
}

ImagePtr Image::getEmpty()
{
    static auto empty = ImagePtr(new Image);
    return empty;
}

ImagePtr getEmptyImagePtr()
{
    return Image::getEmpty();
}

Image::Image()
    : empty_(true)
{
}

Image::Image(const Url &url, qreal scale, QSize expectedSize, Source source)
    : url_(url)
    , source_(source)
    , scale_(scale)
    , expectedSize_(expectedSize.isValid() ? expectedSize
                                           : (QSize(16, 16) * scale))
    , useExpectedSizeForRead_(expectedSize.isValid())
    , shouldLoad_(true)
// frame stores are created when the image is installed: most catalog
// emotes are never shown
{
}

Image::Image(qreal scale)
    : scale_(scale)
    , frames_(std::make_unique<detail::Frames>())
{
}

void Image::setPixmap(const QPixmap &pixmap)
{
    auto setFrames = [shared = this->shared_from_this(), pixmap]() {
        shared->frames_ = std::make_unique<detail::Frames>(
            QList<detail::Frame>{detail::Frame{pixmap, 1}});
    };

    if (isGuiThread())
    {
        setFrames();
    }
    else
    {
        postToThread(setFrames);
    }
}

const Url &Image::url() const
{
    return this->url_;
}

bool Image::loaded() const
{
    assertInGuiThread();

    return this->frames_ && this->frames_->current().has_value();
}

void Image::usePaintClock()
{
    this->paintClock_ = true;
}

std::optional<QPixmap> Image::pixmapOrLoad() const
{
    assertInGuiThread();

    // No frames yet (or expired ones) is no reason to stop here: load() is
    // what gets them.
    this->lastUsed_ = std::chrono::steady_clock::now();

    this->load();

    if (this->paintClock_ && this->frames_)
    {
        if (this->frames_.get() != this->paintClockFrames_)
        {
            this->frames_->useClock(paintClock());
            this->paintClockFrames_ = this->frames_.get();
        }
        // Animated paints step with animatedPaintTick(); the texture shows
        // the frame of that same moment, in phase with the glow.
        *paintClock() = static_cast<uint64_t>(animatedPaintTick()) * 1000 /
                        ANIMATED_PAINT_FPS;
    }

    auto pixmap = this->frames_ ? this->frames_->current() : std::nullopt;
    if (this->source_ == Source::Jiltv && pixmap)
    {
        jiltv::markTexture(*pixmap);
    }
    return pixmap;
}

void Image::load() const
{
    assertInGuiThread();

    if (this->shouldLoad_)
    {
        Image *this2 = const_cast<Image *>(this);
        this2->shouldLoad_ = false;
        this2->lastUsed_ = std::chrono::steady_clock::now();
        this2->actuallyLoad();
#ifndef DISABLE_IMAGE_EXPIRATION_POOL
        ImageExpirationPool::instance().addImagePtr(this2->shared_from_this());
#endif
    }
}

qreal Image::scale() const
{
    return this->scale_;
}

bool Image::isEmpty() const
{
    return this->empty_;
}

bool Image::animated() const
{
    assertInGuiThread();

    return this->frames_ && this->frames_->animated();
}

void Image::setFrameCacheLifetime(std::chrono::milliseconds lifetime)
{
    this->frameCacheLifetimeMs_.store(std::max<int64_t>(0, lifetime.count()),
                                      std::memory_order_relaxed);
}

int Image::width() const
{
    assertInGuiThread();

    if (!this->frames_)
    {
        if (this->url_.string.isEmpty())
        {
            return 0;
        }
        return static_cast<int>(this->expectedSize_.width() * this->scale_);
    }

    if (auto size = this->frames_->frameSize())
    {
        return static_cast<int>(size->width() * this->scale_);
    }

    return static_cast<int>(this->expectedSize_.width() * this->scale_);
}

int Image::height() const
{
    assertInGuiThread();

    if (!this->frames_)
    {
        if (this->url_.string.isEmpty())
        {
            return 0;
        }
        return static_cast<int>(this->expectedSize_.height() * this->scale_);
    }

    if (auto size = this->frames_->frameSize())
    {
        return static_cast<int>(size->height() * this->scale_);
    }

    return static_cast<int>(this->expectedSize_.height() * this->scale_);
}

QSizeF Image::size() const
{
    assertInGuiThread();

    if (!this->frames_)
    {
        if (this->url_.string.isEmpty())
        {
            return {0, 0};
        }
        return this->expectedSize_.toSizeF() * this->scale_;
    }

    if (auto size = this->frames_->frameSize())
    {
        return size->toSizeF() * this->scale_;
    }

    return this->expectedSize_.toSizeF() * this->scale_;
}

void Image::retryLoad(const std::weak_ptr<Image> &weak)
{
    runInGuiThread([weak] {
        auto image = weak.lock();
        if (!image)
        {
            return;
        }
        if (image->loadRetries_ >= MAX_LOAD_RETRIES)
        {
            image->loadRetries_ = 0;
            image->empty_ = true;
            return;
        }
        const int delay = 250 << image->loadRetries_++;
        QTimer::singleShot(delay, qApp, [weak] {
            if (auto image = weak.lock())
            {
                image->actuallyLoad();
            }
        });
    });
}

void Image::actuallyLoad()
{
    if (detail::ImageLoader::isSeventvUrl(this->url_) &&
        detail::ImageLoader::jiltvLoading() &&
        this->jiltvWaits_ < MAX_JILTV_WAITS)
    {
        ++this->jiltvWaits_;
        QTimer::singleShot(JILTV_WAIT_MS, qApp,
                           [weak = this->weak_from_this()] {
                               if (auto image = weak.lock())
                               {
                                   image->actuallyLoad();
                               }
                           });
        return;
    }
    this->jiltvWaits_ = 0;

    auto request = detail::ImageLoader::makeRequest(*this);
    auto weak = request.image;

    auto onSuccess = [request](const NetworkResult &result) {
        if (request.image.expired())
        {
            return;
        }
        assert(!isAppAboutToQuit());
        // Network callbacks run on the global thread pool. Decoding is moved
        // to the bounded decode pool, so it doesn't hold up other callbacks.
        detail::ImageLoader::decodeAsync(request, result.getData());
    };
    auto onError = [weak](const NetworkResult &result) {
        if (!result.status())
        {
            Image::retryLoad(weak);
            return;
        }
        if (auto shared = weak.lock())
        {
            shared->empty_ = true;
        }
    };

    if (this->url_.string.startsWith(u":/"))
    {
        auto *pool = detail::decodePool();
        if (pool == nullptr)
        {
            return;
        }
        pool->start([request = std::move(request), weak] {
            QByteArray data;
            {
                QFile file(request.url.string);
                if (!file.open(QFile::ReadOnly))
                {
                    if (auto shared = weak.lock())
                    {
                        shared->empty_ = true;
                    }
                    return;
                }
                data = file.readAll();
            }
            detail::ImageLoader::decode(request, std::move(data));
        });
    }
    else if (this->source_ == Source::Jiltv)
    {
        jiltv::assetLoader().request({{
            .url = request.url.string,
            .complete =
                [request](jiltv::AssetResult result) {
                    if (result.ok())
                    {
                        detail::ImageLoader::decodeAsync(
                            request, std::move(result.data));
                    }
                    else if (result.retryable)
                    {
                        Image::retryLoad(request.image);
                    }
                    else
                    {
                        detail::ImageLoader::setEmpty(request.image, false);
                    }
                },
            .wanted =
                [weak] {
                    return !weak.expired() && !isAppAboutToQuit();
                },
        }});
    }
    else
    {
        auto networkRequest =
            NetworkRequest(this->url().string).concurrent().cache();
        if (detail::ImageLoader::isSeventvUrl(this->url_))
        {
            networkRequest = std::move(networkRequest).lowPriority();
        }
        std::move(networkRequest)
            .onSuccess(std::move(onSuccess))
            .onError(std::move(onError))
            .execute();
    }
}

void Image::expireFrames()
{
    assertInGuiThread();
    this->frames_.reset();
    this->shouldLoad_ = true;
}

#ifndef DISABLE_IMAGE_EXPIRATION_POOL

ImageExpirationPool::ImageExpirationPool()
    : freeTimer_(new QTimer)
{
    QObject::connect(this->freeTimer_, &QTimer::timeout, [this] {
        if (isGuiThread())
        {
            this->freeOld();
        }
        else
        {
            postToThread([this] {
                this->freeOld();
            });
        }
    });

    // The pool is created wherever an image first needs it, which can be a
    // worker thread without an event loop, where the timer would never fire
    this->freeTimer_->moveToThread(QCoreApplication::instance()->thread());
    QMetaObject::invokeMethod(this->freeTimer_, [timer = this->freeTimer_] {
        timer->start(std::chrono::duration_cast<std::chrono::milliseconds>(
            IMAGE_POOL_CLEANUP_INTERVAL));
    });
}

ImageExpirationPool &ImageExpirationPool::instance()
{
    static auto *instance = new ImageExpirationPool;
    return *instance;
}

void ImageExpirationPool::addImagePtr(ImagePtr imgPtr)
{
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->allImages_.emplace(imgPtr.get(), std::weak_ptr<Image>(imgPtr));
}

void ImageExpirationPool::removeImagePtr(Image *rawPtr)
{
    std::lock_guard<std::mutex> lock(this->mutex_);
    this->allImages_.erase(rawPtr);
}

std::vector<ImagePtr> ImageExpirationPool::snapshotImages()
{
    std::vector<ImagePtr> images;

    std::lock_guard<std::mutex> lock(this->mutex_);
    images.reserve(this->allImages_.size());
    for (auto it = this->allImages_.begin(); it != this->allImages_.end();)
    {
        if (auto img = it->second.lock())
        {
            images.push_back(std::move(img));
            ++it;
        }
        else
        {
            it = this->allImages_.erase(it);
        }
    }

    return images;
}

void ImageExpirationPool::freeAll()
{
    assertInGuiThread();

    for (const auto &img : this->snapshotImages())
    {
        img->expireFrames();
        this->removeImagePtr(img.get());
    }
    this->freeOld();
}

void ImageExpirationPool::freeOld()
{
    assertInGuiThread();

    size_t numExpired = 0;
    size_t eligible = 0;
    int64_t freedBytes = 0;

    auto now = std::chrono::steady_clock::now();
    for (const auto &img : this->snapshotImages())
    {
        if (!img->frames_ || img->frames_->empty())
        {
            continue;
        }

        ++eligible;

        const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - img->lastUsed_);
        const auto customLifetimeMs =
            img->frameCacheLifetimeMs_.load(std::memory_order_relaxed);
        const auto lifetime =
            customLifetimeMs > 0
                ? std::chrono::milliseconds{customLifetimeMs}
                : std::chrono::duration_cast<std::chrono::milliseconds>(
                      IMAGE_POOL_IMAGE_LIFETIME);
        if (diff > lifetime)
        {
            ++numExpired;
            freedBytes += img->frames_->memoryUsage();
            img->expireFrames();
            this->removeImagePtr(img.get());
        }
    }

#    ifndef NDEBUG
    qCDebug(chatterinoImage) << "freed frame data for" << numExpired << "/"
                             << eligible << "eligible images";
#    endif
    detail::releaseIdleAnimationDecoders(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            IMAGE_POOL_DECODER_IDLE));

    DebugCount::set(DebugObject::LastImageGcExpired, numExpired);
    DebugCount::set(DebugObject::LastImageGcEligible, eligible);
    {
        std::lock_guard<std::mutex> lock(this->mutex_);
        DebugCount::set(DebugObject::LastImageGcLeft, this->allImages_.size());
    }

    if (freedBytes >= IMAGE_POOL_RELIEF_BYTES)
    {
        requestMemoryPressureRelief();
    }
}

void ImageExpirationPool::requestBudgetCheck()
{
    assertInGuiThread();

    if (this->budgetCheckQueued_ ||
        DebugCount::get(DebugObject::BytesImageCurrent) <= IMAGE_POOL_MAX_BYTES)
    {
        return;
    }

    // images often load in bursts, check once they're all in
    this->budgetCheckQueued_ = true;
    QTimer::singleShot(0, qApp, [this] {
        this->runBudgetCheck();
    });
}

void ImageExpirationPool::runBudgetCheck()
{
    assertInGuiThread();

    if (this->enforceBudget())
    {
        // whatever is left was in use, check again once it might not be
        QTimer::singleShot(IMAGE_POOL_ACTIVE_IMAGE_GRACE, qApp, [this] {
            this->runBudgetCheck();
        });
        return;
    }

    this->budgetCheckQueued_ = false;
}

bool ImageExpirationPool::enforceBudget()
{
    assertInGuiThread();

    const auto images = this->snapshotImages();
    const auto now = std::chrono::steady_clock::now();

    std::vector<detail::ImageBudgetEntry> entries;
    entries.reserve(images.size());
    int64_t totalBytes = 0;
    for (const auto &img : images)
    {
        const auto bytes = img->frames_ ? img->frames_->memoryUsage() : 0;
        totalBytes += bytes;
        entries.push_back({
            .bytes = bytes,
            .lastUsed = img->lastUsed_,
            // static images are small and may still be drawn in a message
            // buffer without being painted again, so leave them to freeOld()
            .evictable = img->frames_ && img->frames_->animated() &&
                         now - img->lastUsed_ >= IMAGE_POOL_ACTIVE_IMAGE_GRACE,
        });
    }

    const auto evictions = detail::pickImageBudgetEvictions(
        entries, IMAGE_POOL_MAX_BYTES, IMAGE_POOL_TARGET_BYTES);

    int64_t freedBytes = 0;
    for (auto index : evictions)
    {
        const auto &img = images[index];
        freedBytes += entries[index].bytes;
        img->expireFrames();
        this->removeImagePtr(img.get());
    }

    if (!evictions.empty())
    {
        qCDebug(chatterinoImage)
            << "image budget evicted" << evictions.size() << "images,"
            << freedBytes << "of" << totalBytes << "bytes";
    }

    if (freedBytes >= IMAGE_POOL_RELIEF_BYTES)
    {
        requestMemoryPressureRelief();
    }

    return totalBytes - freedBytes > IMAGE_POOL_MAX_BYTES;
}

std::vector<ImageExpirationPool::ProviderUsage>
    ImageExpirationPool::getProviderUsageSnapshot()
{
    const auto providerForUrl = [](const QString &url) {
        if (url.isEmpty())
        {
            return QStringLiteral("internal");
        }
        if (url.startsWith(u":/"))
        {
            return QStringLiteral("resources");
        }

        const QUrl parsed(url);
        const auto host = parsed.host().toLower();
        const auto path = parsed.path().toLower();
        if (host.isEmpty())
        {
            return QStringLiteral("unknown");
        }

        if (host.contains(u"chatterinohomies.com") ||
            host == u"itzalex.github.io")
        {
            return QStringLiteral("Homies");
        }
        if (host.contains(u"7tv"))
        {
            if (path.contains(u"/emote/"))
            {
                return QStringLiteral("7TV emotes");
            }
            if (path.contains(u"/paint/"))
            {
                return QStringLiteral("7TV paints");
            }
            if (path.contains(u"/badge/"))
            {
                return QStringLiteral("7TV badges");
            }
            if (path.contains(u"/cosmetic/"))
            {
                return QStringLiteral("7TV cosmetics");
            }
            return QStringLiteral("7TV");
        }
        if (host.contains(u"jtvnw.net") || host.contains(u"ttvnw.net") ||
            host.contains(u"twitch.tv"))
        {
            return QStringLiteral("Twitch");
        }
        if (host.contains(u"betterttv") || host.contains(u"bttv"))
        {
            return QStringLiteral("BTTV");
        }
        if (host.contains(u"frankerfacez") || host.contains(u"ffzap"))
        {
            return QStringLiteral("FFZ");
        }
        if (host.contains(u"chatterino"))
        {
            return QStringLiteral("Chatterino");
        }

        return host;
    };

    std::map<QString, ProviderUsage> providers;

    for (const auto &img : this->snapshotImages())
    {
        if (!img->frames_ || img->frames_->empty())
        {
            continue;
        }

        const auto bytes = img->frames_->memoryUsage();
        if (bytes <= 0)
        {
            continue;
        }

        const auto provider = providerForUrl(img->url_.string);
        auto &usage = providers[provider];
        usage.provider = provider;
        usage.bytes += bytes;
        usage.images += 1;
        if (img->frames_->animated())
        {
            usage.animatedImages += 1;
        }
    }

    std::vector<ProviderUsage> result;
    result.reserve(providers.size());
    for (auto &[_, usage] : providers)
    {
        result.push_back(std::move(usage));
    }

    std::ranges::sort(result, [](const auto &a, const auto &b) {
        return a.bytes > b.bytes;
    });

    return result;
}

#endif

}  // namespace chatterino
