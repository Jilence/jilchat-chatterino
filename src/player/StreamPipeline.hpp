// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "player/HlsPlaylist.hpp"
#include "player/HlsSource.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>

namespace chatterino {

class FrameSink;
class PlaybackSession;

/// Plays one quality of a stream, starting at the live edge.
///
/// It loads silently in the background until #activate is called, which allows
/// switching between two of these without an interruption.
class StreamPipeline final : public QObject
{
    Q_OBJECT

public:
    /// @param lowLatency Stay as close to live as possible. Hiccups of the
    ///                   connection are more likely to be seen.
    StreamPipeline(HlsVariant variant, std::shared_ptr<FrameSink> frames,
                   bool lowLatency, QObject *parent = nullptr);
    ~StreamPipeline() override;
    StreamPipeline(const StreamPipeline &) = delete;
    StreamPipeline(StreamPipeline &&) = delete;
    StreamPipeline &operator=(const StreamPipeline &) = delete;
    StreamPipeline &operator=(StreamPipeline &&) = delete;

    void start();
    void activate();
    void setVolume(int volume, bool muted);

    const HlsVariant &variant() const;
    bool isStalled() const;
    /// Whether it's stalled because the connection is too slow. Around ads,
    /// it's normal that there's nothing to play for a moment.
    bool isTooSlow() const;
    bool isAd() const;

    /// How many seconds are loaded but weren't played yet
    double buffered() const;
    /// How many seconds ago Twitch received what's being played from the
    /// broadcaster, or nothing if the stream doesn't say
    /// @param now The time of the server in milliseconds since the epoch
    std::optional<double> latency(int64_t now) const;

Q_SIGNALS:
    /// See HlsMediaPlaylist::serverTime
    void serverTimeLoaded(int64_t time);
    /// Activating this starts playing right away
    void ready();
    /// #isStalled or #isAd changed
    void changed();
    /// This is so far behind live that it's better to start again
    void tooFarBehind();
    /// The broadcaster stopped the stream and everything was played
    void ended();
    void failed(const QString &reason);

private:
    struct Part {
        std::unique_ptr<PlaybackSession> session;
        /// The first segment
        int64_t sequence = 0;
        bool ready = false;
        bool isAd = false;
    };

    struct LoadedSegment {
        int64_t sequence = 0;
        double duration = 0;
        /// See #findReceiveTime
        std::optional<int64_t> receiveTime;
    };

    void handleSegment(const HlsSegment &segment, const QByteArray &header,
                       const QByteArray &data, bool complete);
    void continueSegment(const QByteArray &data, double duration);
    void correctDuration(int64_t sequence, double difference);
    bool addPart(const HlsSegment &segment, bool complete);
    void checkReady();
    void dropPlayedSegments();
    void playNextPart();
    void playFirstPart();
    void check();
    void setStalled(bool stalled);
    void fail(const QString &reason);

    HlsVariant variant_;
    std::shared_ptr<FrameSink> frames_;
    bool lowLatency_;
    HlsSource source_;
    /// The first one is being played, the others come after it
    std::deque<Part> parts_;
    /// The segments in #parts_ that weren't completely played yet. The last
    /// one ends where the buffered video ends.
    std::deque<LoadedSegment> segments_;
    QByteArray header_;

    QTimer checkTimer_;
    QElapsedTimer sinceProgress_;
    double lastBuffered_ = 0;
    /// How much has to be there to (re)start with low latency
    double lowLatencyBuffer_;

    int volume_ = 0;
    bool muted_ = true;
    bool active_ = false;
    bool ready_ = false;
    bool stalled_ = false;
    bool sourceEnded_ = false;
    bool failed_ = false;
};

}  // namespace chatterino
