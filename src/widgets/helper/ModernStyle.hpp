// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include <QColor>
#include <QIcon>
#include <QMargins>
#include <QPainterPath>
#include <QPixmap>
#include <QString>

class QStyle;
class QWidget;

namespace chatterino {
class Theme;
}

namespace chatterino::modernstyle {

struct Colors {
    QColor base{"#111111"};
    QColor inset{"#151515"};
    QColor surface{"#1c1c1c"};
    QColor surfaceHover{"#2a2a2a"};
    QColor border{"#333333"};
    QColor thumb{"#444444"};
    QColor thumbHover{"#666666"};
    QColor text{"#f2f2f2"};
    QColor mutedText{"#9c9c9c"};
    QColor disabledText{"#666666"};
    QColor danger{"#ff6b6b"};
    QColor accent;
    QColor accentHover;
    QColor accentText;
};

bool enabled();
bool animationsEnabled();
QMargins messageMargins();
void readSettings();
void applyToTheme(Theme &theme, bool recolor);
void applyToApplication(const Theme &theme);
QStyle *createStyle();
void roundWindow(QWidget *window);
void unifyPage(QWidget *page);
int controlRadius(float scale);
QPainterPath hoverShape(const QRectF &rect, float scale);

QColor mix(const QColor &from, const QColor &to, qreal amount);
Colors colors(const QColor &accent);
Colors colors(const Theme &theme);
QString styleSheet(const Colors &colors);
QString settingsStyleSheet(const Colors &colors);
QString applicationStyleSheet(const Colors &colors);

QString iconPath(const QString &path);
QColor iconColor(const QString &path, const Theme &theme);
QPixmap iconPixmap(const QString &path, const QColor &color, QSize size);
QIcon icon(const QString &path, const QColor &color);
void paintIconRow(QPainter &painter, const QRect &rect, const QString &path,
                  const QString &text);
const QPixmap &resource(const QPixmap &classic, const QString &name);

}  // namespace chatterino::modernstyle
