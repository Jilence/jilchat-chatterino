// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "player/HlsPlaylist.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>

class QNetworkReply;

namespace chatterino {

/// Downloads one quality of a live stream.
///
/// This starts close to the live edge and emits the segments in order.
///
/// With low latency, it starts at the newest segment and emits segments while
/// they're still being created.
class HlsSource final : public QObject
{
    Q_OBJECT

public:
    HlsSource(QUrl playlistUrl, bool lowLatency, QObject *parent = nullptr);
    ~HlsSource() override;
    HlsSource(const HlsSource &) = delete;
    HlsSource(HlsSource &&) = delete;
    HlsSource &operator=(const HlsSource &) = delete;
    HlsSource &operator=(HlsSource &&) = delete;

    void start();

Q_SIGNALS:
    /// See HlsMediaPlaylist::serverTime
    void serverTimeLoaded(int64_t time);
    /// @param header Must be decoded before the segment (can be empty)
    /// @param complete If not, this is only the start of the segment (and its
    ///                 duration is that of the start). The rest follows with
    ///                 #segmentContinued.
    void segmentLoaded(const chatterino::HlsSegment &segment,
                       const QByteArray &header, const QByteArray &data,
                       bool complete);
    /// More of the last segment was loaded
    /// @param duration How much longer it's now in seconds
    void segmentContinued(const QByteArray &data, double duration);
    /// The guessed duration of a segment that was already loaded was wrong
    void durationCorrected(int64_t sequence, double difference);
    /// The broadcaster stopped the stream. All segments were loaded.
    void ended();
    /// The stream can't be loaded anymore
    void failed(const QString &reason);

private:
    struct Download {
        HlsSegment segment;
        /// What wasn't emitted yet
        QByteArray data;
        int attempts = 0;
        bool started = false;
        bool done = false;
        bool skipped = false;

        // only with low latency
        QNetworkReply *reply = nullptr;
        /// Started with the first data
        QElapsedTimer receiving;
        /// How many seconds of video were received
        double received = 0;
        /// How many seconds were emitted, if it was started to be emitted
        std::optional<double> emitted;
        /// The connection was lost in the middle
        bool incomplete = false;
    };

    void loadPlaylist();
    void handlePlaylist(const HlsMediaPlaylist &playlist);
    void correctDurations(const HlsMediaPlaylist &playlist);
    void loadSegments();
    void loadSegment(int64_t sequence);
    void streamSegment(Download &download);
    static void receive(Download &download);
    void skipToNext();
    void loadHeader(const QUrl &url);
    void segmentFailed(int64_t sequence);
    void emitLoaded();
    void fail(const QString &reason);

    Download *findDownload(int64_t sequence);

    QUrl playlistUrl_;
    bool lowLatency_;
    /// NetworkRequest only returns complete responses
    QNetworkAccessManager network_;
    QTimer pollTimer_;
    int playlistFailures_ = 0;

    /// Sequence number of the next segment we haven't seen yet
    std::optional<int64_t> nextSequence_;
    std::deque<Download> downloads_;
    /// Sequence numbers and durations of segments that were still being created
    std::map<int64_t, double> guessedDurations_;
    /// Segments are missing before the next one
    bool gap_ = false;

    QUrl headerUrl_;
    QByteArray header_;
    int headerAttempts_ = 0;
    bool loadingHeader_ = false;

    bool streamEnded_ = false;
    bool stopped_ = false;
};

}  // namespace chatterino
