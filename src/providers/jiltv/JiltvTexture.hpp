// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QCache>
#include <QPixmap>

namespace chatterino::jiltv {

/// GUI-thread provenance, never inferred from a CDN hostname. Registry eviction
/// only causes a standalone-texture fallback; it cannot admit another provider.
inline QCache<qint64, char> &textureProvenance()
{
    static QCache<qint64, char> keys(65536);
    return keys;
}

inline void markTexture(const QPixmap &pixmap)
{
    if (!pixmap.isNull() && !textureProvenance().contains(pixmap.cacheKey()))
    {
        textureProvenance().insert(pixmap.cacheKey(), new char(1));
    }
}

inline bool ownsTexture(qint64 key)
{
    return textureProvenance().contains(key);
}

}  // namespace chatterino::jiltv
