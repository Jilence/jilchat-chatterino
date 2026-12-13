// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "util/DebugCount.hpp"

#include "messages/Image.hpp"
#include "util/QMagicEnum.hpp"

#include <magic_enum/magic_enum.hpp>
#include <QLocale>
#include <QStringBuilder>

#include <algorithm>
#include <array>
#include <atomic>
#include <numeric>

namespace {

using namespace chatterino;

// Counters are bumped for every message, element and layout element that is
// created or destroyed, on the GUI thread and on worker threads. A global
// mutex there (as before) costs a lock per object; relaxed atomics are enough
// for counters that are only read for display and diagnostics.
std::array<std::atomic<int64_t>, static_cast<size_t>(DebugObject::Count)>
    COUNTS{};

std::atomic<int64_t> &counter(DebugObject target)
{
    return COUNTS.at(static_cast<size_t>(target));
}

constexpr bool isBytes(DebugObject target)
{
    switch (target)
    {
        default:
            return false;

        case DebugObject::BytesImageCurrent:
        case DebugObject::BytesImageLoaded:
        case DebugObject::BytesImageUnloaded:
        case DebugObject::CanvasTextureUploadBytes:
        case DebugObject::CanvasTextureBytes:
        case DebugObject::JiltvAtlasBytes:
        case DebugObject::JiltvAtlasUploadBytes:
        case DebugObject::JiltvAnimationEncodedBytes:
            return true;
    }
}

}  // namespace

namespace chatterino {

int64_t DebugCount::get(DebugObject target)
{
    return counter(target).load(std::memory_order_relaxed);
}

void DebugCount::set(DebugObject target, int64_t amount)
{
    counter(target).store(amount, std::memory_order_relaxed);
}

void DebugCount::increase(DebugObject target, int64_t amount)
{
    counter(target).fetch_add(amount, std::memory_order_relaxed);
}

void DebugCount::decrease(DebugObject target, int64_t amount)
{
    counter(target).fetch_sub(amount, std::memory_order_relaxed);
}

QString DebugCount::getDebugText()
{
    static const QLocale locale(QLocale::English);

    QString text;
    {
        for (size_t key = 0; key < static_cast<size_t>(DebugObject::Count);
             key++)
        {
            const auto value = COUNTS.at(key).load(std::memory_order_relaxed);

            QString formatted;
            if (isBytes(static_cast<DebugObject>(key)))
            {
                formatted = locale.formattedDataSize(value);
            }
            else
            {
                formatted = locale.toString(static_cast<qlonglong>(value));
            }

            text += qmagicenum::enumName(static_cast<DebugObject>(key)) % ": " %
                    formatted % '\n';
        }
    }

#ifndef DISABLE_IMAGE_EXPIRATION_POOL
    const auto providerUsage =
        ImageExpirationPool::instance().getProviderUsageSnapshot();
    const auto providerBytes =
        std::accumulate(providerUsage.begin(), providerUsage.end(), int64_t{0},
                        [](int64_t total, const auto &usage) {
                            return total + usage.bytes;
                        });

    if (providerBytes > 0)
    {
        text += "\ntracked image provider bytes:\n";

        constexpr size_t MAX_PROVIDERS = 8;
        for (size_t i = 0; i < providerUsage.size() && i < MAX_PROVIDERS; ++i)
        {
            const auto &usage = providerUsage[i];
            const auto percent = (static_cast<double>(usage.bytes) * 100.0) /
                                 static_cast<double>(providerBytes);

            text +=
                QStringLiteral("  ") % usage.provider % QStringLiteral(": ") %
                locale.formattedDataSize(usage.bytes) % QStringLiteral(" (") %
                QString::number(percent, 'f', 1) % QStringLiteral("%, ") %
                locale.toString(static_cast<qlonglong>(usage.images)) %
                QStringLiteral(" img");
            if (usage.animatedImages > 0)
            {
                text += QStringLiteral(", ") %
                        locale.toString(
                            static_cast<qlonglong>(usage.animatedImages)) %
                        QStringLiteral(" anim");
            }
            text += QStringLiteral(")\n");
        }
    }
#endif

    return text;
}

}  // namespace chatterino
