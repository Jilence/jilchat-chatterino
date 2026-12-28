// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/helper/ModernStyle.hpp"

#include "Application.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QFileInfo>
#include <QHash>
#include <QHeaderView>
#include <QLayout>
#include <QMenu>
#include <QPainter>
#include <QProxyStyle>
#include <QScreen>
#include <QScrollArea>
#include <QStyledItemDelegate>
#include <QStyleFactory>
#include <QSvgRenderer>
#include <QTabBar>
#include <QTableView>
#include <QTabWidget>
#include <QThread>
#include <QTreeView>

#include <algorithm>
#include <map>

#ifdef Q_OS_WIN
#    include <dwmapi.h>
#    include <Windows.h>
#    pragma comment(lib, "Dwmapi.lib")
#endif

namespace {

using namespace chatterino;

bool designEnabled = false;
bool designAnimations = false;
int messageMarginY = 4;
constexpr const char *NEUTRAL_ACCENT = "#e6e6e6";

void fitComboPopup(QWidget *popup)
{
    auto *combo = qobject_cast<QComboBox *>(popup->parentWidget());
    if (!designEnabled || combo == nullptr ||
        !popup->inherits("QComboBoxPrivateContainer") ||
        combo->view() == nullptr)
    {
        return;
    }
    constexpr int PADDING = 14;
    const auto heightFor = [combo](int rows) {
        int height = PADDING;
        for (int row = 0; row < rows; ++row)
        {
            height += combo->view()->sizeHintForRow(row);
        }
        return height;
    };
    auto rows = std::min(combo->count(), combo->maxVisibleItems());
    if (heightFor(combo->count()) <= popup->height() + (3 * PADDING))
    {
        rows = combo->count();
    }
    const auto height = heightFor(rows);
    const auto available = combo->screen()->availableGeometry();
    if (rows == combo->count() && height <= available.height())
    {
        for (auto *child :
             popup->findChildren<QWidget *>(Qt::FindDirectChildrenOnly))
        {
            if (child->inherits("QComboBoxPrivateScroller"))
            {
                child->hide();
            }
        }
    }
    if (popup->height() >= height)
    {
        return;
    }
    auto geometry = popup->geometry();
    const bool above = geometry.top() < combo->mapToGlobal(QPoint(0, 0)).y();
    const auto bottom = geometry.bottom();
    geometry.setHeight(std::min(height, available.height()));
    if (above)
    {
        geometry.moveBottom(bottom);
    }
    if (geometry.bottom() > available.bottom())
    {
        geometry.moveBottom(available.bottom());
    }
    if (geometry.top() < available.top())
    {
        geometry.moveTop(available.top());
    }
    popup->setGeometry(geometry);
}

class ApplicationStyle : public QProxyStyle
{
public:
    ApplicationStyle()
        : QProxyStyle(QStyleFactory::create("Fusion"))
    {
    }

    using QProxyStyle::polish;

    void polish(QWidget *widget) override
    {
        if (qobject_cast<QMenu *>(widget) != nullptr ||
            widget->inherits("QComboBoxPrivateContainer"))
        {
            widget->installEventFilter(this);
        }
        if (auto *combo = qobject_cast<QComboBox *>(widget);
            designEnabled && combo != nullptr &&
            combo->itemDelegate() != nullptr &&
            (combo->itemDelegate()->inherits("QComboBoxDelegate") ||
             combo->itemDelegate()->inherits("QComboMenuDelegate")))
        {
            combo->setItemDelegate(new QStyledItemDelegate(combo));
        }
        QProxyStyle::polish(widget);
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Show)
        {
            if (auto *widget = qobject_cast<QWidget *>(object);
                widget != nullptr && widget->isWindow())
            {
                fitComboPopup(widget);
                modernstyle::roundWindow(widget);
            }
        }
        return QProxyStyle::eventFilter(object, event);
    }
};

QString iconName(const QString &path)
{
    auto name = QFileInfo(path).completeBaseName();
    for (const auto *suffix : {"-darkMode", "-lightMode", "Dark", "Light"})
    {
        if (name.endsWith(QLatin1String(suffix)))
        {
            name.chop(static_cast<int>(qstrlen(suffix)));
            break;
        }
    }
    return name;
}

QString replaceTokens(QString style, const modernstyle::Colors &colors)
{
    const std::pair<const char *, QColor> tokens[]{
        {"@accentHover", colors.accentHover},
        {"@accentText", colors.accentText},
        {"@accent", colors.accent},
        {"@base", colors.base},
        {"@inset", colors.inset},
        {"@surface", colors.surface},
        {"@hover", colors.surfaceHover},
        {"@border", colors.border},
        {"@thumbHover", colors.thumbHover},
        {"@thumb", colors.thumb},
        {"@muted", colors.mutedText},
        {"@disabled", colors.disabledText},
        {"@danger", colors.danger},
        {"@text", colors.text},
    };
    style.replace(QStringLiteral("@toggleOn"),
                  qGray(colors.accent.rgb()) > 110
                      ? QStringLiteral(":/lucide/toggle-on-dark.svg")
                      : QStringLiteral(":/lucide/toggle-on.svg"));
    for (const auto &[token, color] : tokens)
    {
        style.replace(QLatin1String(token), color.name());
    }
    return style;
}

}  // namespace

namespace chatterino::modernstyle {

bool enabled()
{
    return designEnabled;
}

bool animationsEnabled()
{
    return designEnabled && designAnimations;
}

QMargins messageMargins()
{
    return {8, messageMarginY, 8, messageMarginY};
}

void readSettings()
{
    designEnabled = getSettings()->useNewDesign;
    designAnimations = getSettings()->newDesignAnimations;
    messageMarginY =
        designEnabled && !getSettings()->newDesignCompactChat ? 7 : 4;
}

QStyle *createStyle()
{
    return new ApplicationStyle;
}

QColor mix(const QColor &from, const QColor &to, qreal amount)
{
    const auto part = [amount](int a, int b) {
        return static_cast<int>(a + ((b - a) * amount));
    };
    return {part(from.red(), to.red()), part(from.green(), to.green()),
            part(from.blue(), to.blue())};
}

void roundWindow(QWidget *window)
{
#ifdef Q_OS_WIN
    constexpr DWORD cornerPreference = 33;
    const DWORD value = designEnabled ? 2 : 0;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()),
                          cornerPreference, &value, sizeof(value));
#else
    (void)window;
#endif
}

int controlRadius(float scale)
{
    return std::max(1, static_cast<int>((designEnabled ? 10 : 2) * scale));
}

QPainterPath hoverShape(const QRectF &rect, float scale)
{
    const auto inset = 2.0 * scale;
    const auto shape = rect.adjusted(inset, inset, -inset, -inset);
    const auto radius =
        std::min({7.0 * scale, shape.width() / 2, shape.height() / 2});
    QPainterPath path;
    path.addRoundedRect(shape, radius, radius);
    return path;
}

void unifyPage(QWidget *page)
{
    if (!designEnabled)
    {
        return;
    }
    if (auto *layout = page->layout())
    {
        layout->setContentsMargins(0, 0, 0, 0);
    }
    for (auto *view : page->findChildren<QWidget *>())
    {
        if (view->inherits("chatterino::GeneralPageView") && view->layout())
        {
            view->layout()->setContentsMargins(0, 0, 0, 0);
        }
    }
    for (auto *frame : page->findChildren<QFrame *>(Qt::FindDirectChildrenOnly))
    {
        if (frame->layout() != nullptr)
        {
            frame->layout()->setContentsMargins(0, 0, 0, 0);
        }
    }
    for (auto *area : page->findChildren<QScrollArea *>())
    {
        if (area->widget() != nullptr && area->widget()->layout() != nullptr)
        {
            area->widget()->layout()->setContentsMargins(0, 0, 12, 0);
        }
    }
    for (auto *tabs : page->findChildren<QTabWidget *>())
    {
        tabs->setDocumentMode(true);
        tabs->tabBar()->setDrawBase(false);
        tabs->tabBar()->setExpanding(false);
        for (int i = 0; i < tabs->count(); ++i)
        {
            if (auto *layout = tabs->widget(i)->layout())
            {
                layout->setContentsMargins(0, 12, 0, 0);
            }
        }
    }
    for (auto *view : page->findChildren<QAbstractItemView *>())
    {
        if (qobject_cast<QTableView *>(view) == nullptr &&
            qobject_cast<QTreeView *>(view) == nullptr)
        {
            continue;
        }
        view->setFrameShape(QFrame::NoFrame);
        view->setStyleSheet({});
        if (auto *table = qobject_cast<QTableView *>(view))
        {
            table->setShowGrid(false);
            table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft |
                                                           Qt::AlignVCenter);
            table->horizontalHeader()->setHighlightSections(false);
        }
    }
}

void setAccent(Colors &colors, const QColor &accent)
{
    colors.accent = accent;
    colors.accentHover = accent.lighter(115);
    colors.accentText =
        qGray(accent.rgb()) > 110 ? QColor("#141414") : QColor("#ffffff");
}

Colors colors(const QColor &accent)
{
    Colors result;
    setAccent(result,
              accent.hslSaturation() == 0 ? QColor(NEUTRAL_ACCENT) : accent);
    return result;
}

Colors colors(const Theme &theme)
{
    Colors result;
    setAccent(result, theme.accent);
    const auto &base = theme.window.background;
    const auto &text = theme.window.text;
    result.base = base;
    result.text = text;
    result.surface = mix(base, text, 0.06);
    result.inset = mix(base, text, 0.03);
    result.surfaceHover = mix(base, text, 0.11);
    result.border = mix(base, text, 0.16);
    result.thumb = mix(base, text, 0.24);
    result.thumbHover = mix(base, text, 0.36);
    result.mutedText = mix(text, base, 0.36);
    result.disabledText = mix(text, base, 0.58);
    result.danger =
        theme.isLightTheme() ? QColor("#c62f3b") : QColor("#ff6b6b");
    return result;
}

void applyToTheme(Theme &theme, bool recolor)
{
    if (!designEnabled)
    {
        return;
    }
    auto &custom = theme.customization;
    custom.foundation = ThemeFoundation::MoltorinoPolished;
    custom.tabShape = ThemeTabShape::Individual;
    if (!recolor)
    {
        return;
    }

    theme.accent = QColor(theme.isLightTheme() ? "#3c3c3c" : NEUTRAL_ACCENT);
    custom.accent = theme.accent;
    const auto c = colors(theme);
    const auto &chat = theme.splits.background;
    const auto setTab = [&](Theme::TabColors &tab, const QColor &background,
                            const QColor &text) {
        tab.text = text;
        tab.backgrounds = {background, c.surfaceHover, background};
    };
    setTab(theme.tabs.regular, c.base, c.mutedText);
    setTab(theme.tabs.newMessage, c.base, c.text);
    setTab(theme.tabs.highlighted, c.base, c.text);
    setTab(theme.tabs.selected, c.surfaceHover, c.text);
    theme.tabs.selected.line = {c.accent, c.accent, c.accent};
    theme.tabs.dividerLine = c.base;

    auto &header = theme.splits.header;
    header.background = chat;
    header.focusedBackground = chat;
    header.border = chat;
    header.focusedBorder = chat;
    header.text = theme.window.text;
    header.focusedText = theme.window.text;
    theme.splits.input.background = mix(chat, theme.window.text, 0.07);
    theme.scrollbars.thumb = c.thumb;
    theme.scrollbars.thumbSelected = c.thumbHover;

    custom.surface = c.surface;
    custom.raisedSurface = c.surfaceHover;
    custom.mutedText = c.mutedText;
}

void applyToApplication(const Theme &theme)
{
    if (qApp == nullptr)
    {
        return;
    }
    const auto style =
        designEnabled ? applicationStyleSheet(colors(theme)) : QString();
    if (qApp->styleSheet() != style)
    {
        qApp->setStyleSheet(style);
    }
}

QString styleSheet(const Colors &colors)
{
    return replaceTokens(QStringLiteral(R"(
QLabel { color: @text; background: transparent; }
QLabel[muted="true"] { color: @muted; font-size: 12px; }
QLineEdit {
    background: @surface; color: @text;
    border: 1px solid @border; border-radius: 17px;
    padding: 0 14px; min-height: 34px;
    selection-background-color: @accent; selection-color: @accentText;
}
QLineEdit:hover { background: @hover; }
QLineEdit:focus { border-color: @border; }
QLineEdit:disabled { color: @muted; }
QComboBox {
    background: @surface; color: @text;
    border: 1px solid @border; border-radius: 17px;
    padding: 0 12px; min-height: 34px; font-weight: 600;
}
QComboBox:hover, QComboBox:on { background: @hover; }
QComboBox:disabled { color: @muted; }
QComboBox::drop-down { border: none; width: 30px; }
QComboBox::down-arrow {
    image: url(:/lucide/chevron-down.svg); width: 16px; height: 16px;
}
QComboBox QAbstractItemView {
    background: @surface; color: @text; border: none;
    padding: 5px; outline: none;
}
QComboBox QAbstractItemView::item {
    border-radius: 13px; min-height: 28px; padding: 0 10px;
}
QComboBox QAbstractItemView::item:hover,
QComboBox QAbstractItemView::item:selected {
    background: @hover; color: @text;
}
QComboBoxPrivateContainer { background: @surface; border: none; }
QPushButton {
    background: @hover; color: @text;
    border: 1px solid @border; border-radius: 17px;
    padding: 0 16px; min-height: 34px; font-weight: 600;
}
QPushButton:hover { background: @border; }
QPushButton:pressed { background: @surface; }
QPushButton:focus { border-color: @accent; }
QPushButton:disabled { background: @surface; color: @disabled; }
QPushButton[primary="true"]:enabled {
    background: @accent; color: @accentText; border-color: @accent;
}
QPushButton[primary="true"]:enabled:hover { background: @accentHover; }
QPushButton[danger="true"]:enabled { color: @danger; }
QCheckBox { spacing: 10px; }
QCheckBox::indicator {
    width: 32px; height: 18px; border-radius: 9px;
    background: @thumb; image: url(:/lucide/toggle-off.svg);
}
QCheckBox::indicator:hover { background: @thumbHover; }
QCheckBox::indicator:checked {
    background: @accent; image: url(@toggleOn);
}
QCheckBox::indicator:disabled { background: @border; }
QTabBar { background: transparent; border: none; }
QTabBar::tab {
    background: transparent; color: @muted;
    border: none; border-radius: 15px;
    padding: 7px 16px; margin-right: 4px; font-weight: 600;
}
QTabBar::tab:hover { color: @text; background: @surface; }
QTabBar::tab:selected { background: @hover; color: @text; }
QListWidget { background: transparent; border: none; outline: none; }
QFrame[card="true"] {
    background: @surface; border: 1px solid @border; border-radius: 20px;
}
QFrame[card="true"] QLineEdit { background: @inset; }
QProgressBar {
    background: @hover; border: none; border-radius: 2px;
    min-height: 4px; max-height: 4px;
}
QProgressBar::chunk { background: @accent; border-radius: 2px; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical {
    background: @thumb; border-radius: 3px; min-height: 36px;
    margin: 0 2px;
}
QScrollBar::handle:vertical:hover { background: @thumbHover; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {
    background: transparent;
}
)"),
                         colors);
}

QString settingsStyleSheet(const Colors &colors)
{
    return replaceTokens(QStringLiteral(R"(
QLineEdit, QComboBox, QPushButton {
    min-height: 28px; border-radius: 14px; font-weight: normal;
}
QSpinBox, QDoubleSpinBox {
    background: @surface; color: @text; min-height: 28px;
    border: 1px solid @border; border-radius: 14px; padding: 0 12px;
    selection-background-color: @accent; selection-color: @accentText;
}
QSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::up-button,
QDoubleSpinBox::down-button {
    background: transparent; border: none; width: 16px; margin-right: 8px;
}
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {
    image: url(:/lucide/chevron-up.svg); width: 11px; height: 11px;
}
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {
    image: url(:/lucide/chevron-down.svg); width: 11px; height: 11px;
}
QTextEdit, QPlainTextEdit {
    background: @surface; color: @text;
    border: 1px solid @border; border-radius: 14px; padding: 8px;
    selection-background-color: @accent; selection-color: @accentText;
}
QScrollArea, QScrollArea#generalSettingsScrollContent,
QScrollArea#generalSettingsScrollContent > QWidget > QWidget,
QScrollArea > QWidget > QWidget {
    background: transparent; border: none;
}
QTabWidget::pane { background: transparent; border: none; }
QTabBar::tab { padding: 6px 10px; margin-right: 2px; font-weight: normal; }
QTabBar QToolButton {
    background: @hover; border: none; border-radius: 8px;
}
QSplitter::handle { background: transparent; }
QLineEdit#colorValue { padding: 0 7px; font-size: 12px; }
QGroupBox {
    background: transparent; border: none; margin-top: 26px; padding: 0;
}
QGroupBox::title {
    subcontrol-origin: margin; subcontrol-position: top left;
    padding: 6px 0 0 0; color: @muted;
}
QSlider { background: transparent; min-height: 20px; }
QSlider::groove:horizontal {
    background: @thumb; height: 4px; border-radius: 2px;
}
QSlider::sub-page:horizontal {
    background: @accent; height: 4px; border-radius: 2px;
}
QSlider::handle:horizontal {
    background: @accent; width: 14px; height: 14px; margin: -5px 0;
    border-radius: 7px;
}
QSlider::sub-page:horizontal:disabled,
QSlider::handle:horizontal:disabled { background: @thumbHover; }
QListView, QTreeView, QTableView {
    background: transparent; color: @text; border: none; outline: none;
    selection-background-color: @hover; selection-color: @text;
}
QTableView::item, QTreeView::item {
    border: none; border-bottom: 1px solid @surface; padding: 4px 8px;
}
QListView::item { border-radius: 13px; min-height: 28px; padding: 0 10px; }
QListView::item:hover { background: @surface; }
QTableView::item:selected, QTreeView::item:selected,
QListView::item:selected { background: @hover; color: @text; }
QTableView::indicator, QTreeView::indicator {
    width: 32px; height: 18px; border-radius: 9px;
    background: @thumb; image: url(:/lucide/toggle-off.svg);
}
QTableView::indicator:checked, QTreeView::indicator:checked {
    background: @accent; image: url(@toggleOn);
}
QToolButton#iconButton {
    background: transparent; border: none; border-radius: 14px;
    min-width: 28px; min-height: 28px; padding: 0;
}
QToolButton#iconButton:hover { background: @hover; }
QToolButton#iconButton:pressed { background: @border; }
QFrame#settingsDivider { background: @border; border: none; }
QLabel#pageTitle {
    font-family: "Segoe UI Semibold"; font-size: 24px; color: @text;
}
chatterino--TitleLabel {
    font-family: "Segoe UI Semibold"; font-size: 17px; color: @text;
}
chatterino--SubtitleLabel {
    font-family: "Segoe UI Semibold"; font-size: 14px; color: @muted;
}
chatterino--DescriptionLabel, QLabel#description { color: @muted; }
chatterino--NavigationLabel {
    font-family: "Segoe UI"; font-size: 13px; color: @muted;
}
QHeaderView { background: transparent; border: none; }
QHeaderView::section {
    background: transparent; color: @muted; border: none;
    border-bottom: 1px solid @border; padding: 6px 8px;
}
)"),
                         colors);
}

QString applicationStyleSheet(const Colors &colors)
{
    return replaceTokens(QStringLiteral(R"(
QMenu {
    background: @surface; color: @text;
    border: none; padding: 6px;
}
QMenu::item {
    background: transparent; border-radius: 13px;
    padding: 6px 26px 6px 14px; margin: 1px 0;
}
QMenu::item:selected { background: @hover; }
QMenu::item:disabled { color: @disabled; }
QMenu::separator { height: 1px; background: @border; margin: 5px 8px; }
QMenu::icon { padding-left: 8px; }
QToolTip {
    background: @surface; color: @text; border: 1px solid @border;
    padding: 4px;
}
QPushButton {
    background: @hover; color: @text; border: 1px solid @border;
    border-radius: 13px; padding: 5px 12px;
}
QPushButton:hover { background: @border; }
QPushButton:pressed { background: @surface; }
QPushButton:focus { border-color: @accent; }
QPushButton:disabled { background: @surface; color: @disabled; }
QLineEdit {
    background: @surface; color: @text; border: 1px solid @border;
    border-radius: 13px; padding: 5px 12px;
    selection-background-color: @accent; selection-color: @accentText;
}
QLineEdit:focus { border-color: @border; }
QComboBox {
    background: @surface; color: @text; border: 1px solid @border;
    border-radius: 13px; padding: 5px 12px;
}
QComboBox:hover, QComboBox:on { background: @hover; }
QComboBox::drop-down { border: none; width: 26px; }
QComboBox::down-arrow {
    image: url(:/lucide/chevron-down.svg); width: 14px; height: 14px;
}
QComboBox QAbstractItemView {
    background: @surface; color: @text; border: none;
    padding: 5px; outline: none;
}
QComboBox QAbstractItemView::item {
    border-radius: 13px; min-height: 28px; padding: 0 10px;
}
QComboBox QAbstractItemView::item:hover,
QComboBox QAbstractItemView::item:selected {
    background: @hover; color: @text;
}
QComboBoxPrivateContainer { background: @surface; border: none; }
QCheckBox::indicator {
    width: 32px; height: 18px; border-radius: 9px;
    background: @thumb; image: url(:/lucide/toggle-off.svg);
}
QCheckBox::indicator:checked {
    background: @accent; image: url(@toggleOn);
}
QCheckBox::indicator:disabled { background: @border; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical {
    background: @thumb; border-radius: 3px; min-height: 30px; margin: 0 2px;
}
QScrollBar::handle:vertical:hover { background: @thumbHover; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0; }
QScrollBar::handle:horizontal {
    background: @thumb; border-radius: 3px; min-width: 30px; margin: 2px 0;
}
QScrollBar::handle:horizontal:hover { background: @thumbHover; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)"),
                         colors);
}

QString iconPath(const QString &path)
{
    static const QHash<QString, QString> names{
        {"about", "info"},
        {"account", "user-round"},
        {"account-expired", "user-round-x"},
        {"accounts", "users-round"},
        {"backups", "archive"},
        {"badge", "award"},
        {"ban", "ban"},
        {"bold", "bold"},
        {"bullet-list", "list"},
        {"cancel", "x"},
        {"chatters", "users"},
        {"clearSearch", "x"},
        {"commands", "terminal"},
        {"copy", "copy"},
        {"customization", "palette"},
        {"edit", "pencil"},
        {"editStreamInfo", "square-pen"},
        {"emote", "smile"},
        {"externaltools", "wrench"},
        {"filters", "filter"},
        {"followDisabled", "heart"},
        {"followEnabled", "heart"},
        {"game", "gamepad-2"},
        {"heading", "heading"},
        {"hint", "info"},
        {"ignore", "bell-off"},
        {"italic", "italic"},
        {"keybinds", "keyboard"},
        {"link", "link"},
        {"mod", "sword"},
        {"moderation", "gavel"},
        {"moderationDisabled", "shield"},
        {"moderationEnabled", "shield-check"},
        {"notification2", "bell"},
        {"notifications", "bell-ring"},
        {"pinDisabled", "pin"},
        {"pinEnabled", "pin"},
        {"pinModAction", "pin"},
        {"player-exitFullscreen", "minimize"},
        {"player-fullscreen", "maximize"},
        {"player-muted", "volume-x"},
        {"player-pause", "pause"},
        {"player-play", "play"},
        {"player-quality", "settings"},
        {"player-volume", "volume-2"},
        {"plugins", "puzzle"},
        {"poll", "chart-column"},
        {"pollTrophy", "trophy"},
        {"prediction", "sparkles"},
        {"quote", "quote"},
        {"reload", "refresh-cw"},
        {"reply", "reply"},
        {"replyThread", "messages-square"},
        {"settings", "settings"},
        {"shield", "shield"},
        {"speaker-mute", "volume-x"},
        {"streamerModeEnabled", "eye-off"},
        {"switch", "arrow-left-right"},
        {"text", "type"},
        {"translate", "languages"},
        {"trashCan", "trash-2"},
        {"unban", "undo-2"},
        {"unmod", "shield-off"},
        {"unvip", "gem"},
        {"update", "download"},
        {"updateError", "triangle-alert"},
        {"usercardFollow", "heart"},
        {"usercardGift", "gift"},
        {"usercardSub", "star"},
        {"vip", "gem"},
    };
    if (!designEnabled)
    {
        return path;
    }
    const auto name = names.value(iconName(path));
    return name.isEmpty() ? path : QStringLiteral(":/lucide/%1.svg").arg(name);
}

QColor iconColor(const QString &path, const Theme &theme)
{
    const auto c = colors(theme);
    const auto name = iconName(path);
    if (name == u"account-expired" || name == u"updateError" ||
        name == u"ban" || name == u"unvip" || name == u"unmod" ||
        name == u"trashCan")
    {
        return c.danger;
    }
    if (name == u"followEnabled" || name == u"moderationEnabled" ||
        name == u"pinEnabled" || name == u"streamerModeEnabled" ||
        name == u"update")
    {
        return c.accent;
    }
    return c.mutedText;
}

QPixmap iconPixmap(const QString &path, const QColor &color, QSize size)
{
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QSvgRenderer renderer(path);
    renderer.setAspectRatioMode(Qt::KeepAspectRatio);
    QPainter painter(&pixmap);
    renderer.render(&painter);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}

void paintIconRow(QPainter &painter, const QRect &rect, const QString &path,
                  const QString &text)
{
    const auto c = colors(*getApp()->getThemes());
    const QRectF circle(rect.left() + 8,
                        rect.top() + ((rect.height() - 24) / 2.0), 24, 24);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setPen(Qt::NoPen);
    painter.setBrush(c.border);
    painter.drawEllipse(circle);
    const auto pixmap = iconPixmap(path, c.text, {56, 56});
    painter.drawPixmap(circle.adjusted(5, 5, -5, -5), pixmap, pixmap.rect());
    painter.setFont(getApp()->getFonts()->getFont(FontStyle::UiMedium, 1.0));
    painter.setPen(c.text);
    const auto textRect = rect.adjusted(42, 0, -12, 0);
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
                     painter.fontMetrics().elidedText(text, Qt::ElideRight,
                                                      textRect.width()));
    painter.restore();
}

QIcon icon(const QString &path, const QColor &color)
{
    const auto modern = iconPath(path);
    if (modern == path)
    {
        return QIcon(path);
    }
    return {iconPixmap(modern, color, {64, 64})};
}

const QPixmap &resource(const QPixmap &classic, const QString &name)
{
    if (!designEnabled || QThread::currentThread() != qApp->thread())
    {
        return classic;
    }
    const auto path = iconPath(name);
    if (path == name)
    {
        return classic;
    }
    static std::map<QString, QPixmap> pixmaps;
    const auto color = iconColor(name, *getTheme());
    const auto key = name + color.name();
    auto it = pixmaps.find(key);
    if (it == pixmaps.end())
    {
        it =
            pixmaps.emplace(key, iconPixmap(path, color, classic.size())).first;
    }
    return it->second;
}

}  // namespace chatterino::modernstyle
