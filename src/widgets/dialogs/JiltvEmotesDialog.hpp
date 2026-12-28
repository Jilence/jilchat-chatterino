// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "providers/jiltv/JiltvEmoteSets.hpp"
#include "widgets/BasePopup.hpp"

#include <boost/signals2/connection.hpp>
#include <pajlada/signals/signalholder.hpp>
#include <QTimer>

#include <optional>
#include <vector>

class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QTabBar;

namespace chatterino {

class EmotePreview;

class JiltvEmotesDialog : public BasePopup
{
public:
    enum class Action : std::uint8_t { Add, Remove, Replace };

    struct Request {
        Action action = Action::Add;
        QString name;
        QString replacement;
        QString channelName;
        QString roomId;
    };

    static void open(const Request &request);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    explicit JiltvEmotesDialog(QWidget *parent);

    void apply(const Request &request);
    void loadAccount();
    void signIn();
    void loadSets();
    void loadContents(bool keepShown = false);
    void applyPendingRequest();

    void showSearch();
    void showSet();
    bool searching() const;
    void textChanged();
    void startSearch();
    void loadSearchPage();
    void refreshList();

    const jiltvsets::Entry *selected() const;
    const jiltvsets::Entry *findInSet(const QString &emoteId) const;
    QString setId() const;

    void updateActions();
    void runPrimary();
    void addSelected();
    void replaceWithSelected();
    void renameSelected();
    void removeSelected();
    void startReplacing();
    void stopReplacing();
    void finishEdit(const QString &setId, const QString &message);
    void failEdit(const QString &message);
    void updateGrid();
    void setStatus(const QString &text, bool error = false);

    const bool modern_;

    QComboBox *sets_;
    QLabel *setInfo_;
    QProgressBar *setUsage_;
    QTabBar *tabs_;
    QLineEdit *search_;
    QListWidget *list_;
    QLabel *replaceLabel_;
    QPushButton *cancelReplace_;
    EmotePreview *preview_;
    QLineEdit *name_;
    QPushButton *primary_;
    QPushButton *replace_;
    QPushButton *remove_;
    QPushButton *signIn_;
    QLabel *status_;

    Request request_;
    bool requestPending_ = false;
    bool ready_ = false;
    bool busy_ = false;

    std::vector<jiltvsets::EditableSet> editable_;
    jiltvsets::Contents contents_;
    bool contentsLoaded_ = false;
    std::vector<jiltvsets::Entry> results_;
    std::vector<jiltvsets::Entry> shown_;
    std::optional<jiltvsets::Entry> replacing_;
    QString setFilter_;
    QString searchText_;

    int searchTotal_ = 0;
    int searchPage_ = 0;
    bool searchLoading_ = false;
    quint64 searchGeneration_ = 0;
    quint64 contentsGeneration_ = 0;
    quint64 accountGeneration_ = 0;
    QTimer searchTimer_;
    pajlada::Signals::SignalHolder signalHolder_;
    boost::signals2::scoped_connection userChanged_;
};

}  // namespace chatterino
