// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "player/StreamPipeline.hpp"

#include "common/QLogging.hpp"
#include "player/FrameSink.hpp"
#include "player/PlaybackSession.hpp"

#include <algorithm>
#include <iterator>

namespace {

using namespace std::chrono_literals;

constexpr auto CHECK_INTERVAL = 200ms;

/// Pause when there's less than this. Running out completely would make the
/// decoder skip.
constexpr double MIN_BUFFERED_SECONDS = 0.25;
/// Continue once there's this much again
constexpr double RESUME_BUFFERED_SECONDS = 2.0;
/// Normally, there are about 4 seconds. This gets more with every hiccup.
constexpr double MAX_BUFFERED_SECONDS = 14.0;

// The same with low latency. It starts with a small buffer, which grows with
// every hiccup.
constexpr double LOW_LATENCY_MIN_BUFFERED_SECONDS = 0.1;
constexpr double LOW_LATENCY_START_SECONDS = 1.0;
constexpr double LOW_LATENCY_BUFFER_STEP = 0.5;
constexpr double LOW_LATENCY_MAX_START_SECONDS = 3.0;
/// The connection is only too slow if even this much wasn't enough
constexpr double LOW_LATENCY_TOO_SLOW_SECONDS = 2.0;

/// How much is read of an incomplete segment to find out what's in it. It has
/// to contain some audio, which comes after the first (big) picture.
constexpr double PROBE_SECONDS = 1.5;
constexpr int64_t MIN_PROBE_SIZE = 64LL * 1024;

/// If nothing was played for this long (even though it could), it's stuck
constexpr auto STUCK_TIMEOUT = 8s;

}  // namespace

namespace chatterino {

StreamPipeline::StreamPipeline(HlsVariant variant,
                               std::shared_ptr<FrameSink> frames,
                               bool lowLatency, QObject *parent)
    : QObject(parent)
    , variant_(std::move(variant))
    , frames_(std::move(frames))
    , lowLatency_(lowLatency)
    , source_(this->variant_.url, lowLatency)
    , lowLatencyBuffer_(LOW_LATENCY_START_SECONDS)
{
    QObject::connect(&this->source_, &HlsSource::segmentLoaded, this,
                     &StreamPipeline::handleSegment);
    QObject::connect(&this->source_, &HlsSource::segmentContinued, this,
                     &StreamPipeline::continueSegment);
    QObject::connect(&this->source_, &HlsSource::durationCorrected, this,
                     &StreamPipeline::correctDuration);
    QObject::connect(&this->source_, &HlsSource::serverTimeLoaded, this,
                     &StreamPipeline::serverTimeLoaded);
    QObject::connect(&this->source_, &HlsSource::ended, this, [this] {
        this->sourceEnded_ = true;
        if (this->parts_.empty())
        {
            Q_EMIT this->ended();
            return;
        }
        this->parts_.back().session->finish();
    });
    // what's loaded is still played, see playNextPart()
    QObject::connect(&this->source_, &HlsSource::failed, this,
                     &StreamPipeline::fail);

    this->checkTimer_.setInterval(CHECK_INTERVAL);
    QObject::connect(&this->checkTimer_, &QTimer::timeout, this,
                     &StreamPipeline::check);
}

StreamPipeline::~StreamPipeline() = default;

void StreamPipeline::start()
{
    this->source_.start();
}

void StreamPipeline::activate()
{
    this->active_ = true;
    this->sinceProgress_.start();
    this->checkTimer_.start();
    if (!this->parts_.empty() && this->parts_.front().ready)
    {
        this->parts_.front().session->play();
    }
}

void StreamPipeline::setVolume(int volume, bool muted)
{
    this->volume_ = volume;
    this->muted_ = muted;
    for (const auto &part : this->parts_)
    {
        part.session->setVolume(volume, muted);
    }
}

const HlsVariant &StreamPipeline::variant() const
{
    return this->variant_;
}

bool StreamPipeline::isStalled() const
{
    return this->stalled_;
}

bool StreamPipeline::isTooSlow() const
{
    if (this->lowLatency_ &&
        this->lowLatencyBuffer_ < LOW_LATENCY_TOO_SLOW_SECONDS)
    {
        return false;
    }
    return this->stalled_ && !this->parts_.empty() &&
           this->parts_.front().ready && !this->parts_.front().isAd;
}

bool StreamPipeline::isAd() const
{
    return !this->parts_.empty() && this->parts_.front().isAd;
}

double StreamPipeline::buffered() const
{
    double total = 0;
    for (const auto &part : this->parts_)
    {
        total += part.session->buffered();
    }
    return total;
}

std::optional<double> StreamPipeline::latency(int64_t now) const
{
    if (this->parts_.empty() || !this->parts_.front().ready)
    {
        return std::nullopt;
    }

    // go back from the end of what's loaded to what's being played
    auto remaining = this->buffered();
    for (auto it = this->segments_.rbegin(); it != this->segments_.rend(); ++it)
    {
        remaining -= it->duration;
        // the position isn't exact, so this can be a bit more than all
        if (remaining > 0 && std::next(it) != this->segments_.rend())
        {
            continue;
        }
        if (!it->receiveTime)
        {
            return std::nullopt;
        }
        // `-remaining` seconds of this segment were played already
        const auto latency =
            (static_cast<double>(now - *it->receiveTime) / 1000.0) + remaining;
        if (latency < 0)
        {
            return std::nullopt;
        }
        return latency;
    }
    return std::nullopt;
}

void StreamPipeline::handleSegment(const HlsSegment &segment,
                                   const QByteArray &header,
                                   const QByteArray &data, bool complete)
{
    if (this->failed_)
    {
        return;
    }

    if (this->parts_.empty() || segment.discontinuity ||
        header != this->header_)
    {
        if (!this->parts_.empty())
        {
            this->parts_.back().session->finish();
        }
        if (!this->addPart(segment, complete))
        {
            return;
        }
        this->header_ = header;
        this->parts_.back().session->append(header, 0);
    }
    this->parts_.back().session->append(data, segment.duration);
    this->segments_.emplace_back(LoadedSegment{
        .sequence = segment.sequence,
        .duration = segment.duration,
        .receiveTime = findReceiveTime(data),
    });
    this->dropPlayedSegments();
    this->checkReady();
}

void StreamPipeline::continueSegment(const QByteArray &data, double duration)
{
    if (this->failed_ || this->parts_.empty() || this->segments_.empty())
    {
        return;
    }

    this->parts_.back().session->append(data, duration);
    auto &segment = this->segments_.back();
    segment.duration += duration;
    if (!segment.receiveTime)
    {
        segment.receiveTime = findReceiveTime(data);
    }
    this->checkReady();
}

void StreamPipeline::checkReady()
{
    if (this->ready_ || this->parts_.empty() || !this->parts_.front().ready)
    {
        return;
    }
    if (this->lowLatency_ && !this->parts_.front().session->isFinished() &&
        this->buffered() < this->lowLatencyBuffer_)
    {
        return;
    }
    this->ready_ = true;
    Q_EMIT this->ready();
}

void StreamPipeline::dropPlayedSegments()
{
    double total = 0;
    for (const auto &segment : this->segments_)
    {
        total += segment.duration;
    }
    // keep one more, the position isn't that exact
    const auto buffered = this->buffered();
    while (this->segments_.size() > 2 &&
           total - this->segments_[0].duration - this->segments_[1].duration >
               buffered)
    {
        total -= this->segments_.front().duration;
        this->segments_.pop_front();
    }
}

void StreamPipeline::correctDuration(int64_t sequence, double difference)
{
    for (auto &segment : this->segments_)
    {
        if (segment.sequence == sequence)
        {
            segment.duration += difference;
        }
    }
    for (auto it = this->parts_.rbegin(); it != this->parts_.rend(); ++it)
    {
        if (it->sequence <= sequence)
        {
            it->session->correctDuration(difference);
            return;
        }
    }
}

bool StreamPipeline::addPart(const HlsSegment &segment, bool complete)
{
    std::optional<qsizetype> probeSize;
    if (!complete)
    {
        const auto bytesPerSecond =
            static_cast<double>(this->variant_.bandwidth) / 8.0;
        probeSize =
            std::max(static_cast<int64_t>(bytesPerSecond * PROBE_SECONDS),
                     MIN_PROBE_SIZE);
    }
    auto session = PlaybackSession::create(this->frames_, probeSize);
    if (session == nullptr)
    {
        this->fail("Can't create a player");
        return false;
    }

    auto *added = session.get();
    added->setVolume(this->volume_, this->muted_);

    // Everything is queued, because the session can't be destroyed while it's
    // emitting a signal.
    QObject::connect(
        added, &PlaybackSession::ready, this,
        [this, added] {
            for (auto &part : this->parts_)
            {
                if (part.session.get() == added)
                {
                    part.ready = true;
                }
            }
            if (this->parts_.front().session.get() != added)
            {
                // decodes the first frame, so there's no delay later
                added->pause();
                return;
            }
            if (this->active_)
            {
                this->playFirstPart();
            }
            this->checkReady();
        },
        Qt::QueuedConnection);
    QObject::connect(
        added, &PlaybackSession::ended, this,
        [this, added] {
            if (!this->parts_.empty() &&
                this->parts_.front().session.get() == added)
            {
                this->playNextPart();
            }
        },
        Qt::QueuedConnection);
    QObject::connect(added, &PlaybackSession::failed, this,
                     &StreamPipeline::fail, Qt::QueuedConnection);

    this->parts_.emplace_back(Part{
        .session = std::move(session),
        .sequence = segment.sequence,
        .isAd = segment.isAd,
    });
    if (this->parts_.size() == 1)
    {
        Q_EMIT this->changed();
    }
    return true;
}

void StreamPipeline::playNextPart()
{
    const bool wasAd = this->isAd();
    this->parts_.pop_front();
    this->sinceProgress_.restart();

    if (this->parts_.empty())
    {
        if (this->sourceEnded_)
        {
            Q_EMIT this->ended();
        }
        else
        {
            this->setStalled(true);
        }
        return;
    }

    if (this->parts_.front().ready)
    {
        this->playFirstPart();
    }
    Q_EMIT this->changed();

    if (this->lowLatency_ && wasAd && !this->isAd())
    {
        // ads are loaded in advance, so the stream after them is, too
        Q_EMIT this->tooFarBehind();
    }
}

void StreamPipeline::playFirstPart()
{
    this->parts_.front().session->play();
    this->setStalled(false);
}

void StreamPipeline::check()
{
    if (this->parts_.empty() || !this->parts_.front().ready)
    {
        this->setStalled(true);
        if (std::chrono::milliseconds(this->sinceProgress_.elapsed()) >
            2 * STUCK_TIMEOUT)
        {
            this->fail("The stream stopped loading");
        }
        return;
    }

    auto &session = *this->parts_.front().session;
    const auto buffered = session.buffered();
    const auto resumeAt =
        this->lowLatency_ ? this->lowLatencyBuffer_ : RESUME_BUFFERED_SECONDS;
    const auto pauseAt = this->lowLatency_ ? LOW_LATENCY_MIN_BUFFERED_SECONDS
                                           : MIN_BUFFERED_SECONDS;
    const bool canPlay = session.isFinished() ||
                         buffered >= (this->stalled_ ? resumeAt : pauseAt);

    if (canPlay && this->stalled_)
    {
        session.play();
        this->setStalled(false);
    }
    else if (!canPlay && !this->stalled_)
    {
        qCDebug(chatterinoPlayer) << "Stalled";
        session.pause();
        if (this->lowLatency_)
        {
            this->lowLatencyBuffer_ =
                std::min(this->lowLatencyBuffer_ + LOW_LATENCY_BUFFER_STEP,
                         LOW_LATENCY_MAX_START_SECONDS);
        }
        this->setStalled(true);
    }

    if (buffered != this->lastBuffered_)
    {
        this->lastBuffered_ = buffered;
        this->sinceProgress_.restart();
    }
    else if (std::chrono::milliseconds(this->sinceProgress_.elapsed()) >
             STUCK_TIMEOUT)
    {
        this->fail("The stream got stuck");
        return;
    }

    if (this->buffered() > MAX_BUFFERED_SECONDS)
    {
        Q_EMIT this->tooFarBehind();
    }
}

void StreamPipeline::setStalled(bool stalled)
{
    if (this->stalled_ == stalled)
    {
        return;
    }
    this->stalled_ = stalled;
    Q_EMIT this->changed();
}

void StreamPipeline::fail(const QString &reason)
{
    if (this->failed_)
    {
        return;
    }
    this->failed_ = true;
    this->checkTimer_.stop();
    Q_EMIT this->failed(reason);
}

}  // namespace chatterino
