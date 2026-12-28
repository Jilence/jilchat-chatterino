// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>
#include <QStringList>

#include <memory>

namespace chatterino {

class Image;
using ImagePtr = std::shared_ptr<Image>;

class ChannelAvatars
{
public:
    static ChannelAvatars &instance();

    ImagePtr get(const QString &login);

private:
    void requestPending();

    QHash<QString, ImagePtr> images_;
    QHash<QString, QDateTime> requested_;
    QStringList pending_;
    int failures_ = 0;
};

}  // namespace chatterino
