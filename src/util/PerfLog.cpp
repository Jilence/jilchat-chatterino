#include "util/PerfLog.hpp"

#include "util/DebugCount.hpp"
#include "util/QMagicEnum.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTimer>

#include <memory>

namespace chatterino {

void startPerfLogIfRequested()
{
    const auto path = qEnvironmentVariable("JILCHAT_PERF_LOG");
    if (path.isEmpty())
    {
        return;
    }

    auto file = std::make_shared<QFile>(path);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return;
    }

    QByteArray header = "ms";
    for (size_t key = 0; key < static_cast<size_t>(DebugObject::Count); ++key)
    {
        header += ',';
        header += qmagicenum::enumName(static_cast<DebugObject>(key)).toUtf8();
    }
    header += '\n';
    file->write(header);
    file->flush();

    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto *timer = new QTimer(QCoreApplication::instance());
    timer->setInterval(1000);
    QObject::connect(timer, &QTimer::timeout, timer, [file, clock] {
        QByteArray row = QByteArray::number(clock->elapsed());
        for (size_t key = 0; key < static_cast<size_t>(DebugObject::Count);
             ++key)
        {
            row += ',';
            row += QByteArray::number(
                DebugCount::get(static_cast<DebugObject>(key)));
        }
        row += '\n';
        file->write(row);
        file->flush();
    });
    timer->start();
}

}  // namespace chatterino
