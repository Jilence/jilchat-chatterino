// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QString>

#include <functional>
#include <vector>

namespace chatterino::jiltvsets {

struct EditableSet {
    QString id;
    QString name;
    QString owner;
    QString liveIn;
    QString liveInId;
};

struct Entry {
    QString id;
    QString name;
    QString originalName;
    QString uploader;
    QString host;
};

struct Contents {
    int capacity = 0;
    std::vector<Entry> emotes;
};

struct SearchPage {
    int total = 0;
    std::vector<Entry> emotes;
};

using ErrorCallback = std::function<void(const QString &)>;
using DoneCallback = std::function<void()>;

constexpr int SEARCH_PAGE_SIZE = 60;

const Entry *findByName(const Contents &contents, const QString &name);

void fetchEditable(const std::function<void(std::vector<EditableSet>)> &onSets,
                   const ErrorCallback &onError);
void fetchContents(const QString &setId,
                   const std::function<void(Contents)> &onContents,
                   const ErrorCallback &onError);
void search(const QString &text, int page,
            const std::function<void(SearchPage)> &onPage,
            const ErrorCallback &onError);

void add(const QString &setId, const QString &emoteId, const QString &alias,
         bool overrideConflict, const DoneCallback &onDone,
         const ErrorCallback &onError);
void remove(const QString &setId, const QString &emoteId,
            const DoneCallback &onDone, const ErrorCallback &onError);
void rename(const QString &setId, const QString &emoteId, const QString &alias,
            const DoneCallback &onDone, const ErrorCallback &onError);
void replace(const QString &setId, const QString &emoteId,
             const QString &newEmoteId, const QString &alias,
             const DoneCallback &onDone, const ErrorCallback &onError);

}  // namespace chatterino::jiltvsets
