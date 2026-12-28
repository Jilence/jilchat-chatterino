// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/JiltvSignInDialog.hpp"

#include "providers/jiltv/JiltvAuth.hpp"
#include "util/Helpers.hpp"

#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace chatterino {

bool showJiltvSignIn(QWidget *parent, QString &error)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("Sign in with JilTV"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *intro =
        new QLabel(QStringLiteral("Getting a code from JilTV..."), &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *codeLabel = new QLabel(&dialog);
    codeLabel->setAlignment(Qt::AlignCenter);
    codeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto codeFont = codeLabel->font();
    codeFont.setPointSizeF(codeFont.pointSizeF() * 2.2);
    codeFont.setBold(true);
    codeFont.setLetterSpacing(QFont::AbsoluteSpacing, 3);
    codeLabel->setFont(codeFont);
    codeLabel->hide();
    layout->addWidget(codeLabel);

    auto *openButton =
        new QPushButton(QStringLiteral("Open jiltv.app"), &dialog);
    openButton->hide();
    layout->addWidget(openButton);

    auto *stateLabel = new QLabel(&dialog);
    stateLabel->setWordWrap(true);
    layout->addWidget(stateLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    layout->addWidget(buttons);

    QTimer pollTimer;
    pollTimer.setSingleShot(true);
    QString deviceCode;
    int interval = 5;
    QDateTime deadline;

    const auto fail = [&](const QString &text) {
        error = text;
        dialog.reject();
    };

    QObject::connect(&pollTimer, &QTimer::timeout, &dialog, [&] {
        if (QDateTime::currentDateTimeUtc() > deadline)
        {
            fail(QStringLiteral("The JilTV code expired. Sign in again."));
            return;
        }
        const QPointer<QDialog> alive = &dialog;
        JiltvAuth::instance().poll(
            deviceCode,
            [&, alive](JiltvAuth::PollResult result, const QString &message) {
                if (!alive)
                {
                    return;
                }
                switch (result)
                {
                    case JiltvAuth::PollResult::Done:
                        dialog.accept();
                        return;
                    case JiltvAuth::PollResult::SlowDown:
                        interval += 5;
                        [[fallthrough]];
                    case JiltvAuth::PollResult::Pending:
                        pollTimer.start(interval * 1000);
                        return;
                    case JiltvAuth::PollResult::Denied:
                        fail(QStringLiteral("You declined the sign-in on "
                                            "JilTV."));
                        return;
                    case JiltvAuth::PollResult::Expired:
                        fail(QStringLiteral(
                            "The JilTV code expired. Sign in again."));
                        return;
                    case JiltvAuth::PollResult::Failed:
                        fail(QStringLiteral("JilTV sign-in failed: %1")
                                 .arg(message));
                        return;
                }
            });
    });

    const QPointer<QDialog> alive = &dialog;
    JiltvAuth::requestDeviceCode(
        [&, alive](const JiltvAuth::DeviceCode &code) {
            if (!alive)
            {
                return;
            }
            deviceCode = code.deviceCode;
            interval = std::max(code.interval, 1);
            deadline = QDateTime::currentDateTimeUtc().addSecs(code.expiresIn);
            intro->setText(QStringLiteral(
                "Open jiltv.app, check that it shows this code and click "
                "Allow:"));
            codeLabel->setText(code.userCode);
            codeLabel->show();
            const auto url = code.verificationUriComplete.isEmpty()
                                 ? code.verificationUri
                                 : code.verificationUriComplete;
            QObject::connect(openButton, &QPushButton::clicked, &dialog, [url] {
                openWebUrl(QUrl(url));
            });
            openButton->show();
            stateLabel->setText(QStringLiteral("Waiting for JilTV..."));
            openWebUrl(QUrl(url));
            pollTimer.start(interval * 1000);
        },
        [&, alive](const QString &message) {
            if (alive)
            {
                fail(QStringLiteral("JilTV sign-in failed: %1").arg(message));
            }
        });

    const auto accepted = dialog.exec() == QDialog::Accepted;
    pollTimer.stop();
    return accepted;
}

}  // namespace chatterino
