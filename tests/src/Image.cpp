// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "messages/Image.hpp"

#include "controllers/emotes/EmoteController.hpp"
#include "mocks/BaseApplication.hpp"
#include "singletons/helper/GifTimer.hpp"
#include "Test.hpp"

#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>

using namespace chatterino;

namespace {

class ImageApplication : public mock::BaseApplication
{
public:
    EmoteController *getEmotes() override
    {
        return &this->emotes;
    }

    EmoteController emotes;
};

QPixmap makePixmap(QSize size, Qt::GlobalColor color)
{
    QPixmap pixmap(size);
    pixmap.fill(color);
    return pixmap;
}

bool hasColor(const detail::Frames &frames, QColor color)
{
    const auto pixmap = frames.current();
    return pixmap && pixmap->toImage().pixelColor(0, 0) == color;
}

}  // namespace

TEST(Image, EmptyCachedFrames)
{
    ImageApplication app;
    detail::Frames frames;
    EXPECT_TRUE(frames.empty());
    EXPECT_FALSE(frames.animated());
    EXPECT_FALSE(frames.current());
    EXPECT_FALSE(frames.frameSize());
}

TEST(Image, StaticCachedFrame)
{
    ImageApplication app;
    detail::Frames frames(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
    });
    EXPECT_FALSE(frames.empty());
    EXPECT_FALSE(frames.animated());

    app.emotes.getGIFTimer()->advance();
    EXPECT_TRUE(hasColor(frames, Qt::red));
}

TEST(Image, CachedFramesUseSharedTimer)
{
    ImageApplication app;
    detail::Frames frames(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
        {.image = makePixmap({2, 2}, Qt::blue), .duration = 60},
    });
    ASSERT_TRUE(frames.animated());
    ASSERT_EQ(frames.frameSize(), QSize(1, 1));
    EXPECT_TRUE(hasColor(frames, Qt::red));
    auto *timer = app.emotes.getGIFTimer();
    timer->advance();  // 20ms: next frame starts exactly at its boundary.
    EXPECT_TRUE(hasColor(frames, Qt::blue));
    timer->advance();  // 40ms
    EXPECT_TRUE(hasColor(frames, Qt::blue));
    timer->advance();  // 60ms
    EXPECT_TRUE(hasColor(frames, Qt::blue));
    timer->advance();  // 80ms: wrap to the first frame.
    EXPECT_TRUE(hasColor(frames, Qt::red));
    EXPECT_EQ(frames.frameSize(), QSize(1, 1));
}

TEST(Image, CachedFramesCatchUpWhenNotRequested)
{
    ImageApplication app;
    detail::Frames frames(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
        {.image = makePixmap({1, 1}, Qt::blue), .duration = 60},
    });
    auto *timer = app.emotes.getGIFTimer();
    EXPECT_TRUE(hasColor(frames, Qt::red));
    // No current() calls while this image is off screen.
    for (int tick = 0; tick < 7; ++tick)
    {
        timer->advance();
    }
    EXPECT_TRUE(hasColor(frames, Qt::blue));
    detail::Frames second(QList<detail::Frame>{
        {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
        {.image = makePixmap({1, 1}, Qt::blue), .duration = 60},
    });
    EXPECT_TRUE(hasColor(second, Qt::blue));
}

TEST(Image, CachedFramesClearDisconnectsTimer)
{
    ImageApplication app;
    auto *timer = app.emotes.getGIFTimer();
    {
        detail::Frames frames(QList<detail::Frame>{
            {.image = makePixmap({1, 1}, Qt::red), .duration = 20},
            {.image = makePixmap({1, 1}, Qt::blue), .duration = 60},
        });
        frames.clear();
        EXPECT_TRUE(frames.empty());
        EXPECT_FALSE(frames.animated());
        EXPECT_FALSE(frames.current());
        EXPECT_FALSE(frames.frameSize());
        timer->advance();
    }
    timer->advance();
}

TEST(Image, BudgetKeepsImagesWithinLimit)
{
    const auto now = std::chrono::steady_clock::now();
    const std::vector<detail::ImageBudgetEntry> entries{
        {.bytes = 50, .lastUsed = now, .evictable = true},
        {.bytes = 50, .lastUsed = now, .evictable = true},
    };

    EXPECT_TRUE(detail::pickImageBudgetEvictions(entries, 100, 50).empty());
}

TEST(Image, BudgetEvictsLeastRecentlyUsedFirst)
{
    using std::chrono::seconds;
    const auto now = std::chrono::steady_clock::now();
    const std::vector<detail::ImageBudgetEntry> entries{
        {.bytes = 40, .lastUsed = now - seconds(10), .evictable = true},
        {.bytes = 40, .lastUsed = now - seconds(30), .evictable = true},
        {.bytes = 40, .lastUsed = now - seconds(60), .evictable = false},
        {.bytes = 40, .lastUsed = now - seconds(20), .evictable = true},
    };

    // 160 bytes are over the limit, the two oldest evictable entries bring
    // it down to the target
    EXPECT_EQ(detail::pickImageBudgetEvictions(entries, 100, 80),
              (std::vector<size_t>{1, 3}));
}

TEST(Image, BudgetOnlyEvictsEvictableImages)
{
    using std::chrono::seconds;
    const auto now = std::chrono::steady_clock::now();
    const std::vector<detail::ImageBudgetEntry> entries{
        {.bytes = 100, .lastUsed = now - seconds(60), .evictable = false},
        {.bytes = 40, .lastUsed = now - seconds(10), .evictable = true},
        {.bytes = 100, .lastUsed = now - seconds(30), .evictable = false},
    };

    // the target can't be reached, everything that may go is evicted
    EXPECT_EQ(detail::pickImageBudgetEvictions(entries, 200, 100),
              (std::vector<size_t>{1}));

    const std::vector<detail::ImageBudgetEntry> pinned{
        {.bytes = 300, .lastUsed = now - seconds(60), .evictable = false},
    };
    EXPECT_TRUE(detail::pickImageBudgetEvictions(pinned, 200, 100).empty());
}

namespace {

// 2x2 GIF, three frames: red 20ms, blue 60ms, green 100ms
const unsigned char THREE_FRAME_GIF[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x02, 0x00, 0x02, 0x00, 0x81, 0x00,
    0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x21, 0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53, 0x43, 0x41, 0x50, 0x45,
    0x32, 0x2e, 0x30, 0x03, 0x01, 0x00, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x04,
    0x02, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02,
    0x00, 0x00, 0x08, 0x06, 0x00, 0x01, 0x08, 0x04, 0x10, 0x10, 0x00, 0x21,
    0xf9, 0x04, 0x04, 0x06, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x02, 0x00, 0x81, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x06, 0x00, 0x01, 0x08, 0x04, 0x10,
    0x10, 0x00, 0x21, 0xf9, 0x04, 0x04, 0x0a, 0x00, 0x00, 0x00, 0x2c, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x81, 0x00, 0xff, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x06, 0x00, 0x01,
    0x08, 0x04, 0x10, 0x10, 0x00, 0x3b,
};

QByteArray threeFrameGif()
{
    return QByteArray::fromRawData(reinterpret_cast<const char *>(
                                       THREE_FRAME_GIF),
                                   sizeof(THREE_FRAME_GIF));
}

/// Runs the event loop until the decode jobs of all streams are done
void waitForStreamsComplete()
{
    QElapsedTimer timer;
    timer.start();
    while (detail::liveAnimationDecoderCount() > 0 && timer.elapsed() < 5000)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    ASSERT_EQ(detail::liveAnimationDecoderCount(), 0);
}

}  // namespace

TEST(Image, DecodePoolIsBounded)
{
    EXPECT_GE(detail::imageDecodeThreadCount(), 2);
    EXPECT_LE(detail::imageDecodeThreadCount(), 4);
}

TEST(Image, StreamedFramesFullyDecodedUpFront)
{
    ImageApplication app;
    auto frames = detail::openStreamedFrames(threeFrameGif(), 8);
    ASSERT_NE(frames, nullptr);
    // every frame fits in the first batch, no decoder stays open
    EXPECT_EQ(detail::liveAnimationDecoderCount(), 0);
    ASSERT_TRUE(frames->animated());
    EXPECT_EQ(frames->frameSize(), QSize(2, 2));

    auto *timer = app.emotes.getGIFTimer();
    EXPECT_TRUE(hasColor(*frames, Qt::red));
    timer->advance();  // 20ms
    EXPECT_TRUE(hasColor(*frames, Qt::blue));
    timer->advance();  // 40ms
    timer->advance();  // 60ms
    EXPECT_TRUE(hasColor(*frames, Qt::blue));
    timer->advance();  // 80ms
    EXPECT_TRUE(hasColor(*frames, Qt::green));
    for (int i = 0; i < 5; ++i)
    {
        timer->advance();  // 180ms
    }
    EXPECT_TRUE(hasColor(*frames, Qt::red));
}

TEST(Image, StreamedFramesDecodeAhead)
{
    ImageApplication app;
    auto frames = detail::openStreamedFrames(threeFrameGif(), 1);
    ASSERT_NE(frames, nullptr);
    // only the first frame is decoded, but it's known to be animated
    EXPECT_TRUE(frames->animated());
    EXPECT_EQ(detail::liveAnimationDecoderCount(), 1);

    // showing it asks for the next frames
    EXPECT_TRUE(hasColor(*frames, Qt::red));
    waitForStreamsComplete();

    auto *timer = app.emotes.getGIFTimer();
    timer->advance();  // 20ms
    EXPECT_TRUE(hasColor(*frames, Qt::blue));
    for (int i = 0; i < 3; ++i)
    {
        timer->advance();  // 80ms
    }
    EXPECT_TRUE(hasColor(*frames, Qt::green));
    for (int i = 0; i < 5; ++i)
    {
        timer->advance();  // 180ms: loops once every frame is known
    }
    EXPECT_TRUE(hasColor(*frames, Qt::red));
}

TEST(Image, StreamedFramesHoldInsteadOfSkipping)
{
    ImageApplication app;
    auto frames = detail::openStreamedFrames(threeFrameGif(), 1);
    ASSERT_NE(frames, nullptr);
    auto *timer = app.emotes.getGIFTimer();

    // The clock runs ahead of the decoder (no events are processed, so the
    // decoded frames can't arrive): the last decoded frame stays.
    EXPECT_TRUE(hasColor(*frames, Qt::red));
    for (int i = 0; i < 10; ++i)
    {
        timer->advance();
        EXPECT_TRUE(hasColor(*frames, Qt::red));
    }

    waitForStreamsComplete();
    // playback continues with the frame after the held one
    timer->advance();
    EXPECT_TRUE(hasColor(*frames, Qt::blue));
}

TEST(Image, StreamedFramesReopenReleasedDecoder)
{
    ImageApplication app;
    auto frames = detail::openStreamedFrames(threeFrameGif(), 1);
    ASSERT_NE(frames, nullptr);
    ASSERT_EQ(detail::liveAnimationDecoderCount(), 1);

    EXPECT_EQ(detail::releaseIdleAnimationDecoders(std::chrono::seconds(0)),
              1);
    EXPECT_EQ(detail::liveAnimationDecoderCount(), 0);

    // the decoder is reopened and skips the frame that's already decoded
    EXPECT_TRUE(hasColor(*frames, Qt::red));
    QElapsedTimer elapsed;
    elapsed.start();
    auto *timer = app.emotes.getGIFTimer();
    // wait until the second frame arrived
    while (elapsed.elapsed() < 5000)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (frames->frameSize() && frames->animated())
        {
            timer->advance();
            if (hasColor(*frames, Qt::blue))
            {
                break;
            }
        }
    }
    EXPECT_TRUE(hasColor(*frames, Qt::blue));
}

TEST(Image, StreamedFramesLimitOpenDecoders)
{
    ImageApplication app;
    std::vector<std::unique_ptr<detail::Frames>> all;
    for (int i = 0; i < 40; ++i)
    {
        all.push_back(detail::openStreamedFrames(threeFrameGif(), 1));
        ASSERT_NE(all.back(), nullptr);
    }
    EXPECT_LE(detail::liveAnimationDecoderCount(), 32);
    all.clear();
    EXPECT_EQ(detail::liveAnimationDecoderCount(), 0);
}
