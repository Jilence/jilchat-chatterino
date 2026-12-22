#pragma once

#include "common/Channel.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "widgets/BaseWidget.hpp"
#include "widgets/buttons/SvgButton.hpp"

#include <pajlada/signals/scoped-connection.hpp>
#include <QHBoxLayout>
#include <QLabel>

#include <vector>

namespace chatterino {

class Split;
class ChannelView;

class PinnedMessageBanner : public BaseWidget
{
    Q_OBJECT

public:
    explicit PinnedMessageBanner(Split *split, QWidget *parent = nullptr);

    void setPinnedMessage(
        const std::optional<TwitchChannel::PinnedMessage> &pin,
        TwitchChannel *channel);

    bool hasPinnedMessage() const;

    /// Clears the "dismissed" state so a previously dismissed pin can be shown
    /// again on the next setPinnedMessage() call.
    void clearDismissState();

    void setToggleButtonVisible(bool visible);

    pajlada::Signals::NoArgSignal toggleBannerRequested;

    pajlada::Signals::NoArgSignal dismissed;

    void refreshLayout();

    /// Rebuilds the pinned message's third-party badges from the providers'
    /// current state.
    void refreshPinnedBadges();

protected:
    void scaleChangedEvent(float scale) override;
    void themeChangedEvent() override;
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    void toggleExpansion();
    void updateScaling();
    void updateTimer();
    void updateLabelStyles();
    /// "Pinned by X" when open; collapsed, the sender and as much of the
    /// text as fits, as the banner's only line
    void updateHeaderText();
    void scheduleInitialLayoutStabilization();

    QHBoxLayout *topLayout_{};
    QHBoxLayout *messageLayout_{};
    SvgButton *icon_{};
    ChannelView *messageView_{};
    ChannelPtr channel_{};
    QLabel *pinnerLabel_{};
    QLabel *timerLabel_{};
    QLabel *moreLabel_{};
    SvgButton *unpinButton_{};
    SvgButton *toggleButton_{};
    Split *split_{};

    int headerFontSize_ = 11;

    bool isExpanded_ = false;
    bool userManuallyCollapsed_ = false;
    bool hasPin_ = false;
    bool initialLayoutStabilizationQueued_ = false;
    QString dismissedPinId_;
    QString currentPinMessageId_;
    QString pinnerName_;
    QString authorName_;
    QString pinText_;
    QString timeText_;

    std::optional<QDateTime> endsAt_;
    std::optional<QDateTime> pinnedAt_;
    /// The channel of the pin, for the badges of its author
    TwitchChannel *twitchChannel_{};
    QTimer *countdownTimer_{};

    std::vector<pajlada::Signals::ScopedConnection> managedConnections_;
};

}  // namespace chatterino
