#pragma once

#include <QRectF>

#include <functional>
#include <memory>

class QPainter;

namespace chatterino {

// a message's static content as the paint device keeps it (gpu instances)
struct MessageRecording {
    virtual ~MessageRecording() = default;
};

// paint devices that keep message content themselves instead of a pixmap
// per message
class MessagePaintRecorder
{
public:
    virtual ~MessagePaintRecorder() = default;
    // draws `recording` with its top-left at `y`; false when it is stale
    virtual bool replay(const MessageRecording *recording, int y) = 0;
    // records what `paint` draws within `bounds` (logical, at y = bounds.y())
    virtual std::unique_ptr<MessageRecording> record(
        const QRectF &bounds, const std::function<void()> &paint) = 0;
};

}  // namespace chatterino
