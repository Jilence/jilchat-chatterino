// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/JiltvEmotesDialog.hpp"

#include "Application.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "messages/Image.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "providers/jiltv/JiltvAuth.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "widgets/dialogs/JiltvSignInDialog.hpp"
#include "widgets/helper/ModernStyle.hpp"
#include "widgets/Window.hpp"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace {

using namespace chatterino;

constexpr int SEARCH_TAB = 0;
constexpr int SET_TAB = 1;
constexpr int IN_SET_ROLE = Qt::UserRole + 1;
constexpr QSize TILE_SIZE(104, 92);
constexpr int IMAGE_HEIGHT = 52;
constexpr QSize MODERN_TILE_SIZE(112, 104);
constexpr int MODERN_IMAGE_HEIGHT = 56;

class EmoteTileDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem & /*option*/,
                   const QModelIndex & /*index*/) const override
    {
        return TILE_SIZE;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHints(QPainter::Antialiasing |
                                QPainter::SmoothPixmapTransform);
        const auto tile = QRectF(option.rect).adjusted(3, 3, -3, -3);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
        const bool inSet = index.data(IN_SET_ROLE).toBool();
        const auto accent = option.palette.color(QPalette::Highlight);
        if (selected || hovered)
        {
            auto fill = accent;
            fill.setAlpha(selected ? 90 : 40);
            painter->setBrush(fill);
        }
        painter->setPen(inSet ? QPen(accent, 1.5) : QPen(Qt::NoPen));
        painter->drawRoundedRect(tile, 6, 6);

        const QRectF imageArea(tile.left() + 5, tile.top() + 5,
                               tile.width() - 10, IMAGE_HEIGHT);
        const auto image = index.data(Qt::UserRole).value<ImagePtr>();
        if (image)
        {
            if (const auto pixmap = image->pixmapOrLoad())
            {
                const auto size =
                    QSizeF(pixmap->size())
                        .scaled(imageArea.size(), Qt::KeepAspectRatio);
                QRectF target(QPointF(), size);
                target.moveCenter(imageArea.center());
                painter->drawPixmap(target, *pixmap, pixmap->rect());
            }
        }

        const QRectF textArea(tile.left() + 4, imageArea.bottom() + 2,
                              tile.width() - 8,
                              tile.bottom() - imageArea.bottom() - 4);
        painter->setPen(option.palette.color(QPalette::Text));
        painter->drawText(textArea, Qt::AlignCenter,
                          option.fontMetrics.elidedText(
                              index.data().toString(), Qt::ElideRight,
                              static_cast<int>(textArea.width())));
        painter->restore();
    }
};

void drawImage(QPainter *painter, const ImagePtr &image, const QRectF &area)
{
    if (!image)
    {
        return;
    }
    if (const auto pixmap = image->pixmapOrLoad())
    {
        const auto size =
            QSizeF(pixmap->size()).scaled(area.size(), Qt::KeepAspectRatio);
        QRectF target(QPointF(), size);
        target.moveCenter(area.center());
        painter->drawPixmap(target, *pixmap, pixmap->rect());
    }
}

class ModernTileDelegate : public QStyledItemDelegate
{
public:
    ModernTileDelegate(modernstyle::Colors colors, QListWidget *list)
        : QStyledItemDelegate(list)
        , colors_(std::move(colors))
        , list_(list)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem & /*option*/,
                   const QModelIndex & /*index*/) const override
    {
        return this->list_->gridSize();
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        painter->save();
        painter->setRenderHints(QPainter::Antialiasing |
                                QPainter::SmoothPixmapTransform);
        const auto tile = QRectF(option.rect).adjusted(4, 4, -4, -4);
        const bool selected = option.state.testFlag(QStyle::State_Selected);
        const bool hovered = option.state.testFlag(QStyle::State_MouseOver);

        painter->setBrush(hovered || selected ? this->colors_.surfaceHover
                                              : this->colors_.surface);
        painter->setPen(selected ? QPen(this->colors_.accent, 2)
                                 : QPen(Qt::NoPen));
        painter->drawRoundedRect(tile, 18, 18);

        const QRectF imageArea(tile.left() + 8, tile.top() + 8,
                               tile.width() - 16, MODERN_IMAGE_HEIGHT);
        drawImage(painter, index.data(Qt::UserRole).value<ImagePtr>(),
                  imageArea);

        const QRectF textArea(tile.left() + 6, imageArea.bottom() + 3,
                              tile.width() - 12,
                              tile.bottom() - imageArea.bottom() - 6);
        auto font = option.font;
        font.setPixelSize(12);
        painter->setFont(font);
        painter->setPen(selected || hovered ? this->colors_.text
                                            : this->colors_.mutedText);
        painter->drawText(textArea, Qt::AlignCenter,
                          QFontMetrics(font).elidedText(
                              index.data().toString(), Qt::ElideRight,
                              static_cast<int>(textArea.width())));

        if (index.data(IN_SET_ROLE).toBool())
        {
            const QPointF center(tile.right() - 11, tile.top() + 11);
            painter->setPen(QPen(this->colors_.surface, 2));
            painter->setBrush(this->colors_.accent);
            painter->drawEllipse(center, 9, 9);
            painter->setPen(QPen(this->colors_.accentText, 1.8, Qt::SolidLine,
                                 Qt::RoundCap, Qt::RoundJoin));
            painter->drawPolyline(QPolygonF{center + QPointF(-3.5, 0.2),
                                            center + QPointF(-1, 2.8),
                                            center + QPointF(3.8, -2.6)});
        }
        painter->restore();
    }

private:
    modernstyle::Colors colors_;
    QListWidget *list_;
};

ImagePtr previewImage(const QString &host, qreal ratio)
{
    if (host.isEmpty())
    {
        return Image::getEmpty();
    }
    const auto *file = ratio > 1.25 ? "/3x.webp" : "/2x.webp";
    return Image::fromUrl({host + QLatin1String(file)}, 1, {},
                          Image::Source::Jiltv);
}

}  // namespace

namespace chatterino {

class EmotePreview : public QWidget
{
public:
    explicit EmotePreview(QWidget *parent)
        : QWidget(parent)
    {
        this->setFixedSize(56, 44);
    }

    void setImage(ImagePtr image)
    {
        this->image_ = std::move(image);
        this->update();
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        drawImage(&painter, this->image_, this->rect());
    }

private:
    ImagePtr image_;
};

void JiltvEmotesDialog::open(const Request &request)
{
    static QPointer<JiltvEmotesDialog> dialog;
    if (dialog && dialog->modern_ != getSettings()->useNewDesign)
    {
        delete dialog;
    }
    if (!dialog)
    {
        dialog = new JiltvEmotesDialog(
            getApp()->getWindows()->getLastSelectedWindow());
    }
    dialog->apply(request);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    dialog->search_->setFocus();
}

JiltvEmotesDialog::JiltvEmotesDialog(QWidget *parent)
    : BasePopup({BaseWindow::DisableLayoutSave, BaseWindow::BoundsCheckOnShow,
                 BaseWindow::UseSettingsStylesheet},
                parent)
    , modern_(getSettings()->useNewDesign)
{
    this->setAttribute(Qt::WA_DeleteOnClose);
    this->setWindowTitle(QStringLiteral("JilTV emotes"));
    this->setMinimumSize(520, 460);
    this->resize(780, 660);

    const auto colors = modernstyle::colors(getApp()->getThemes()->accent);
    if (this->modern_)
    {
        this->setStyleSheet(this->styleSheet() +
                            modernstyle::styleSheet(colors));
    }
    else
    {
        this->setMinimumSize(480, 420);
        this->resize(700, 600);
    }

    auto *layout = new QVBoxLayout(this->getLayoutContainer());
    const int margin = this->modern_ ? 16 : 12;
    layout->setContentsMargins(margin, margin, margin, margin);
    layout->setSpacing(this->modern_ ? 12 : 8);

    auto *setRow = new QHBoxLayout;
    this->sets_ = new QComboBox(this);
    this->setInfo_ = new QLabel(this);
    this->signIn_ = new QPushButton(QStringLiteral("Sign in to JilTV"), this);
    this->signIn_->hide();
    this->setUsage_ = new QProgressBar(this);
    this->setUsage_->setTextVisible(false);
    this->setUsage_->setFixedWidth(110);
    this->setUsage_->hide();
    if (this->modern_)
    {
        this->setInfo_->setProperty("muted", true);
        this->setInfo_->setAlignment(Qt::AlignRight);
        auto *usageColumn = new QVBoxLayout;
        usageColumn->setSpacing(5);
        usageColumn->addStretch();
        usageColumn->addWidget(this->setInfo_);
        usageColumn->addWidget(this->setUsage_);
        usageColumn->addStretch();
        setRow->setSpacing(12);
        setRow->addWidget(this->sets_, 1);
        setRow->addLayout(usageColumn);
    }
    else
    {
        setRow->addWidget(new QLabel(QStringLiteral("Set:"), this));
        setRow->addWidget(this->sets_, 1);
        setRow->addWidget(this->setInfo_);
    }
    setRow->addWidget(this->signIn_);
    layout->addLayout(setRow);

    this->tabs_ = new QTabBar(this);
    this->tabs_->addTab(QStringLiteral("Add emotes"));
    this->tabs_->addTab(QStringLiteral("In this set"));
    this->tabs_->setExpanding(false);
    this->tabs_->setDrawBase(false);
    layout->addWidget(this->tabs_);

    this->search_ = new QLineEdit(this);
    this->search_->setClearButtonEnabled(true);
    if (this->modern_)
    {
        this->search_->addAction(QIcon(":/lucide/search.svg"),
                                 QLineEdit::LeadingPosition);
    }
    this->search_->installEventFilter(this);
    layout->addWidget(this->search_);

    auto *replaceRow = new QHBoxLayout;
    this->replaceLabel_ = new QLabel(this);
    this->replaceLabel_->setTextFormat(Qt::PlainText);
    this->cancelReplace_ =
        new QPushButton(QStringLiteral("Cancel replacing"), this);
    this->replaceLabel_->hide();
    this->cancelReplace_->hide();
    replaceRow->addWidget(this->replaceLabel_, 1);
    replaceRow->addWidget(this->cancelReplace_);
    layout->addLayout(replaceRow);

    this->list_ = new QListWidget(this);
    this->list_->setViewMode(QListView::IconMode);
    this->list_->setResizeMode(QListView::Adjust);
    this->list_->setMovement(QListView::Static);
    this->list_->setUniformItemSizes(true);
    this->list_->setGridSize(TILE_SIZE);
    this->list_->setMouseTracking(true);
    this->list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    if (this->modern_)
    {
        this->list_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        this->list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        this->list_->setGridSize(MODERN_TILE_SIZE);
        this->list_->setItemDelegate(
            new ModernTileDelegate(colors, this->list_));
        this->list_->viewport()->installEventFilter(this);
    }
    else
    {
        this->list_->setItemDelegate(new EmoteTileDelegate(this->list_));
    }
    this->list_->installEventFilter(this);
    layout->addWidget(this->list_, 1);

    auto *actionCard = new QFrame(this);
    auto *actionRow = new QHBoxLayout(actionCard);
    actionRow->setContentsMargins(0, 0, 0, 0);
    this->preview_ = new EmotePreview(this);
    this->preview_->setVisible(this->modern_);
    if (this->modern_)
    {
        actionCard->setProperty("card", true);
        actionRow->setContentsMargins(12, 10, 12, 10);
        actionRow->setSpacing(8);
    }
    this->name_ = new QLineEdit(this);
    this->name_->setPlaceholderText(QStringLiteral("Name in chat"));
    this->name_->installEventFilter(this);
    this->primary_ = new QPushButton(this);
    this->replace_ = new QPushButton(QStringLiteral("Replace..."), this);
    this->remove_ = new QPushButton(QStringLiteral("Remove"), this);
    this->primary_->setProperty("primary", true);
    this->signIn_->setProperty("primary", true);
    this->remove_->setProperty("danger", true);
    for (auto *button : {this->signIn_, this->cancelReplace_, this->primary_,
                         this->replace_, this->remove_})
    {
        button->setAutoDefault(false);
    }
    if (!this->modern_)
    {
        actionRow->addWidget(new QLabel(QStringLiteral("Name:"), this));
    }
    actionRow->addWidget(this->preview_);
    actionRow->addWidget(this->name_, 1);
    actionRow->addWidget(this->primary_);
    actionRow->addWidget(this->replace_);
    actionRow->addWidget(this->remove_);
    layout->addWidget(actionCard);

    this->status_ = new QLabel(this);
    this->status_->setWordWrap(true);
    this->status_->setTextFormat(Qt::PlainText);
    this->status_->setVisible(!this->modern_);
    layout->addWidget(this->status_);

    this->searchTimer_.setSingleShot(true);
    this->searchTimer_.setInterval(250);
    QObject::connect(&this->searchTimer_, &QTimer::timeout, this, [this] {
        this->startSearch();
    });
    QObject::connect(this->search_, &QLineEdit::textChanged, this, [this] {
        this->textChanged();
    });
    QObject::connect(this->sets_, &QComboBox::currentIndexChanged, this,
                     [this] {
                         this->stopReplacing();
                         this->setStatus({});
                         this->loadContents();
                     });
    QObject::connect(this->tabs_, &QTabBar::currentChanged, this,
                     [this](int index) {
                         if (index == SEARCH_TAB)
                         {
                             this->showSearch();
                         }
                         else
                         {
                             this->showSet();
                         }
                     });
    QObject::connect(this->list_, &QListWidget::currentRowChanged, this,
                     [this] {
                         const auto *entry = this->selected();
                         if (entry != nullptr && !this->replacing_)
                         {
                             this->name_->setText(entry->name);
                         }
                         this->updateActions();
                     });
    QObject::connect(this->list_, &QListWidget::itemDoubleClicked, this,
                     [this] {
                         if (this->searching())
                         {
                             this->runPrimary();
                         }
                     });
    QObject::connect(this->list_->verticalScrollBar(),
                     &QScrollBar::valueChanged, this, [this](int value) {
                         const auto *bar = this->list_->verticalScrollBar();
                         if (value > bar->maximum() - TILE_SIZE.height() * 3)
                         {
                             this->loadSearchPage();
                         }
                     });
    QObject::connect(this->name_, &QLineEdit::textChanged, this, [this] {
        this->updateActions();
    });
    QObject::connect(this->primary_, &QPushButton::clicked, this, [this] {
        this->runPrimary();
    });
    QObject::connect(this->replace_, &QPushButton::clicked, this, [this] {
        this->startReplacing();
    });
    QObject::connect(this->remove_, &QPushButton::clicked, this, [this] {
        this->removeSelected();
    });
    QObject::connect(this->cancelReplace_, &QPushButton::clicked, this, [this] {
        this->stopReplacing();
        this->updateActions();
    });
    QObject::connect(this->signIn_, &QPushButton::clicked, this, [this] {
        this->signIn();
    });

    this->signalHolder_.managedConnect(
        getApp()->getWindows()->gifRepaintRequested, [this] {
            this->list_->viewport()->update();
            this->preview_->update();
        });
    this->signalHolder_.managedConnect(getApp()->getWindows()->layoutRequested,
                                       [this](Channel *) {
                                           this->list_->viewport()->update();
                                           this->preview_->update();
                                       });
    this->userChanged_ =
        getApp()->getAccounts()->twitch.currentUserChanged.connect([this] {
            this->stopReplacing();
            this->loadAccount();
        });
}

void JiltvEmotesDialog::apply(const Request &request)
{
    this->request_ = request;
    this->requestPending_ = true;
    this->stopReplacing();
    const QSignalBlocker tabBlocker(this->tabs_);
    const QSignalBlocker searchBlocker(this->search_);
    if (request.action == Action::Remove)
    {
        this->tabs_->setCurrentIndex(SET_TAB);
        this->setFilter_ = request.name;
    }
    else
    {
        this->tabs_->setCurrentIndex(SEARCH_TAB);
        this->searchText_ =
            request.action == Action::Add ? request.name : request.replacement;
        if (this->searchText_.isEmpty())
        {
            this->searchText_ = request.name;
        }
    }
    this->loadAccount();
}

void JiltvEmotesDialog::loadAccount()
{
    const auto generation = ++this->accountGeneration_;
    ++this->contentsGeneration_;
    ++this->searchGeneration_;
    this->ready_ = false;
    this->contentsLoaded_ = false;
    this->contents_ = {};
    this->results_.clear();
    this->searchPage_ = 0;
    this->searchLoading_ = false;
    this->editable_.clear();
    {
        const QSignalBlocker blocker(this->sets_);
        this->sets_->clear();
    }
    this->setInfo_->clear();
    this->setUsage_->hide();
    this->signIn_->hide();
    if (this->searching())
    {
        this->showSearch();
    }
    else
    {
        this->showSet();
    }

    if (getApp()->getAccounts()->twitch.getCurrent()->isAnon())
    {
        this->setStatus(QStringLiteral("Log in to Twitch in JilChat first."),
                        true);
        return;
    }
    this->setStatus(QStringLiteral("Loading your sets..."));
    const QPointer<JiltvEmotesDialog> self = this;
    JiltvAuth::instance().load(this, [self, generation] {
        if (!self || generation != self->accountGeneration_)
        {
            return;
        }
        if (!JiltvAuth::instance().signedIn())
        {
            self->signIn_->show();
            self->setStatus(
                QStringLiteral("Sign in to JilTV to manage emotes."));
            return;
        }
        self->ready_ = true;
        if (self->searching())
        {
            self->startSearch();
        }
        self->loadSets();
    });
}

void JiltvEmotesDialog::signIn()
{
    const QPointer<JiltvEmotesDialog> self = this;
    QString error;
    const bool ok = showJiltvSignIn(this, error);
    if (!self)
    {
        return;
    }
    if (!ok)
    {
        if (!error.isEmpty())
        {
            this->setStatus(error, true);
        }
        return;
    }
    Jiltv::instance().updatePresence();
    this->loadAccount();
}

void JiltvEmotesDialog::loadSets()
{
    const QPointer<JiltvEmotesDialog> self = this;
    const auto generation = this->accountGeneration_;
    jiltvsets::fetchEditable(
        [self, generation](std::vector<jiltvsets::EditableSet> sets) {
            if (!self || generation != self->accountGeneration_)
            {
                return;
            }
            self->editable_ = std::move(sets);
            if (self->editable_.empty())
            {
                self->setStatus(
                    QStringLiteral("You have no JilTV sets you can change."),
                    true);
                return;
            }
            int index = -1;
            {
                const QSignalBlocker blocker(self->sets_);
                for (const auto &set : self->editable_)
                {
                    auto text =
                        set.owner.isEmpty()
                            ? set.name
                            : QStringLiteral("%1: %2").arg(set.owner, set.name);
                    if (!set.liveIn.isEmpty())
                    {
                        text +=
                            QStringLiteral(" (active in %1)").arg(set.liveIn);
                    }
                    self->sets_->addItem(text, set.id);
                    if (index < 0 && !self->request_.roomId.isEmpty() &&
                        set.liveInId == self->request_.roomId)
                    {
                        index = self->sets_->count() - 1;
                    }
                }
                self->sets_->setCurrentIndex(std::max(index, 0));
            }
            self->setStatus({});
            if (index < 0 && !self->request_.channelName.isEmpty())
            {
                self->setStatus(
                    QStringLiteral("You can't edit a JilTV set that is active "
                                   "in %1. Check the set above before you "
                                   "change anything.")
                        .arg(self->request_.channelName),
                    true);
            }
            self->loadContents();
        },
        [self, generation](const QString &error) {
            if (!self || generation != self->accountGeneration_)
            {
                return;
            }
            self->signIn_->setVisible(!JiltvAuth::instance().signedIn());
            self->setStatus(error, true);
        });
}

void JiltvEmotesDialog::loadContents(bool keepShown)
{
    const auto generation = ++this->contentsGeneration_;
    this->contentsLoaded_ = false;
    if (!keepShown)
    {
        this->contents_ = {};
        this->setInfo_->clear();
        this->setUsage_->hide();
        this->refreshList();
    }
    const auto id = this->setId();
    if (id.isEmpty())
    {
        return;
    }
    const QPointer<JiltvEmotesDialog> self = this;
    jiltvsets::fetchContents(
        id,
        [self, generation](jiltvsets::Contents contents) {
            if (!self || generation != self->contentsGeneration_)
            {
                return;
            }
            self->contents_ = std::move(contents);
            std::ranges::sort(
                self->contents_.emotes, [](const auto &a, const auto &b) {
                    return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                });
            self->contentsLoaded_ = true;
            self->setInfo_->setText(QStringLiteral("%1 / %2")
                                        .arg(self->contents_.emotes.size())
                                        .arg(self->contents_.capacity));
            self->setUsage_->setRange(0, std::max(self->contents_.capacity, 1));
            self->setUsage_->setValue(
                std::min(static_cast<int>(self->contents_.emotes.size()),
                         self->setUsage_->maximum()));
            self->setUsage_->setVisible(self->modern_);
            self->refreshList();
            self->applyPendingRequest();
        },
        [self, generation](const QString &error) {
            if (self && generation == self->contentsGeneration_)
            {
                self->setStatus(error, true);
            }
        });
}

void JiltvEmotesDialog::applyPendingRequest()
{
    if (!std::exchange(this->requestPending_, false) ||
        this->request_.action != Action::Replace ||
        this->request_.name.isEmpty())
    {
        return;
    }
    const auto *entry =
        jiltvsets::findByName(this->contents_, this->request_.name);
    if (entry == nullptr)
    {
        this->setFilter_ = this->request_.name;
        this->tabs_->setCurrentIndex(SET_TAB);
        this->setStatus(QStringLiteral("%1 isn't in this set. Pick the emote "
                                       "to replace.")
                            .arg(this->request_.name),
                        true);
        return;
    }
    this->replacing_ = *entry;
    this->replaceLabel_->setText(
        QStringLiteral("Replacing %1. Pick the new emote.").arg(entry->name));
    this->replaceLabel_->show();
    this->cancelReplace_->show();
    this->name_->setText(entry->name);
    this->updateActions();
}

bool JiltvEmotesDialog::searching() const
{
    return this->tabs_->currentIndex() == SEARCH_TAB;
}

void JiltvEmotesDialog::showSearch()
{
    {
        const QSignalBlocker blocker(this->search_);
        this->search_->setText(this->searchText_);
    }
    this->search_->setPlaceholderText(QStringLiteral("Search JilTV emotes"));
    this->refreshList();
    if (this->ready_ && this->searchPage_ == 0)
    {
        this->startSearch();
    }
}

void JiltvEmotesDialog::showSet()
{
    this->stopReplacing();
    {
        const QSignalBlocker blocker(this->search_);
        this->search_->setText(this->setFilter_);
    }
    this->search_->setPlaceholderText(QStringLiteral("Filter this set"));
    this->refreshList();
}

void JiltvEmotesDialog::textChanged()
{
    if (this->searching())
    {
        this->searchText_ = this->search_->text();
        ++this->searchGeneration_;
        this->searchLoading_ = false;
        this->searchTimer_.start();
        return;
    }
    this->setFilter_ = this->search_->text();
    this->refreshList();
}

void JiltvEmotesDialog::startSearch()
{
    this->searchTimer_.stop();
    if (!this->ready_)
    {
        return;
    }
    ++this->searchGeneration_;
    this->searchLoading_ = false;
    this->searchPage_ = 0;
    this->searchTotal_ = 0;
    this->results_.clear();
    this->refreshList();
    this->loadSearchPage();
}

void JiltvEmotesDialog::loadSearchPage()
{
    if (!this->ready_ || !this->searching() || this->searchLoading_ ||
        this->searchTimer_.isActive() ||
        (this->searchPage_ > 0 &&
         this->searchPage_ * jiltvsets::SEARCH_PAGE_SIZE >= this->searchTotal_))
    {
        return;
    }
    this->searchLoading_ = true;
    const auto page = this->searchPage_ + 1;
    const auto generation = this->searchGeneration_;
    const QPointer<JiltvEmotesDialog> self = this;
    jiltvsets::search(
        this->searchText_.trimmed(), page,
        [self, generation, page](jiltvsets::SearchPage result) {
            if (!self || generation != self->searchGeneration_)
            {
                return;
            }
            self->searchLoading_ = false;
            self->searchPage_ = page;
            self->searchTotal_ = result.total;
            for (auto &entry : result.emotes)
            {
                const bool known = std::ranges::any_of(
                    self->results_, [&entry](const auto &other) {
                        return other.id == entry.id;
                    });
                if (!known)
                {
                    self->results_.push_back(std::move(entry));
                }
            }
            if (self->searching())
            {
                self->refreshList();
                const auto none = QStringLiteral("No emotes found.");
                if (self->results_.empty())
                {
                    self->setStatus(none);
                }
                else if (self->status_->text() == none)
                {
                    self->setStatus({});
                }
                if (self->list_->verticalScrollBar()->maximum() == 0)
                {
                    self->loadSearchPage();
                }
            }
        },
        [self, generation](const QString &error) {
            if (!self || generation != self->searchGeneration_)
            {
                return;
            }
            self->searchLoading_ = false;
            self->setStatus(error, true);
        });
}

void JiltvEmotesDialog::refreshList()
{
    const auto *previous = this->selected();
    const auto previousId = previous == nullptr ? QString() : previous->id;
    const auto scroll = this->list_->verticalScrollBar()->value();

    std::vector<jiltvsets::Entry> entries;
    if (this->searching())
    {
        entries = this->results_;
    }
    else
    {
        const auto filter = this->setFilter_.trimmed();
        for (const auto &entry : this->contents_.emotes)
        {
            if (entry.name.contains(filter, Qt::CaseInsensitive) ||
                entry.originalName.contains(filter, Qt::CaseInsensitive))
            {
                entries.push_back(entry);
            }
        }
    }

    {
        const QSignalBlocker blocker(this->list_);
        this->list_->clear();
        this->shown_ = std::move(entries);
        int row = -1;
        for (const auto &entry : this->shown_)
        {
            auto *item = new QListWidgetItem(entry.name, this->list_);
            item->setData(Qt::UserRole,
                          QVariant::fromValue(previewImage(
                              entry.host, this->devicePixelRatioF())));
            item->setData(
                IN_SET_ROLE,
                this->searching() && this->findInSet(entry.id) != nullptr);
            auto tip = entry.name;
            if (entry.originalName != entry.name)
            {
                tip += QStringLiteral("\nOriginal name: %1")
                           .arg(entry.originalName);
            }
            if (!entry.uploader.isEmpty())
            {
                tip += QStringLiteral("\nBy %1").arg(entry.uploader);
            }
            item->setToolTip(tip.toHtmlEscaped().replace(u'\n', "<br>"));
            if (entry.id == previousId)
            {
                row = this->list_->count() - 1;
            }
        }
        if (row < 0 && !this->searching() && this->shown_.size() == 1)
        {
            row = 0;
        }
        if (row >= 0)
        {
            this->list_->setCurrentRow(row);
        }
    }
    this->list_->doItemsLayout();
    this->list_->verticalScrollBar()->setValue(scroll);

    const auto *entry = this->selected();
    if (!this->replacing_ && (entry == nullptr || entry->id != previousId))
    {
        this->name_->setText(entry == nullptr ? QString() : entry->name);
    }
    this->updateActions();
}

const jiltvsets::Entry *JiltvEmotesDialog::selected() const
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= static_cast<int>(this->shown_.size()))
    {
        return nullptr;
    }
    return &this->shown_[row];
}

const jiltvsets::Entry *JiltvEmotesDialog::findInSet(
    const QString &emoteId) const
{
    const auto it = std::ranges::find(this->contents_.emotes, emoteId,
                                      &jiltvsets::Entry::id);
    return it == this->contents_.emotes.end() ? nullptr : &*it;
}

QString JiltvEmotesDialog::setId() const
{
    return this->sets_->currentData().toString();
}

void JiltvEmotesDialog::updateActions()
{
    const auto *entry = this->selected();
    const auto name = this->name_->text().trimmed();
    const bool usable = this->contentsLoaded_ && !this->busy_ &&
                        entry != nullptr && !name.isEmpty();
    const bool searching = this->searching();
    this->preview_->setImage(
        entry == nullptr
            ? nullptr
            : previewImage(entry->host, this->devicePixelRatioF()));
    this->name_->setPlaceholderText(this->modern_ && entry == nullptr
                                        ? QStringLiteral("Select an emote")
                                        : QStringLiteral("Name in chat"));
    this->sets_->setEnabled(!this->busy_);
    this->name_->setEnabled(entry != nullptr || this->replacing_.has_value());
    this->replace_->setVisible(!searching);
    this->remove_->setVisible(!searching);
    this->replace_->setEnabled(usable);
    this->remove_->setEnabled(usable);
    if (!searching)
    {
        this->primary_->setText(QStringLiteral("Rename"));
        this->primary_->setEnabled(usable && name != entry->name);
        return;
    }
    if (entry != nullptr && this->findInSet(entry->id) != nullptr)
    {
        this->primary_->setText(QStringLiteral("Already in this set"));
        this->primary_->setEnabled(false);
        return;
    }
    this->primary_->setText(this->replacing_ ? QStringLiteral("Replace")
                                             : QStringLiteral("Add"));
    this->primary_->setEnabled(usable);
}

void JiltvEmotesDialog::runPrimary()
{
    if (!this->primary_->isEnabled())
    {
        return;
    }
    if (!this->searching())
    {
        this->renameSelected();
    }
    else if (this->replacing_)
    {
        this->replaceWithSelected();
    }
    else
    {
        this->addSelected();
    }
}

void JiltvEmotesDialog::addSelected()
{
    const auto entry = *this->selected();
    const auto alias = this->name_->text().trimmed();
    const auto set = this->setId();
    const auto setName = this->sets_->currentText();
    const auto taken = std::ranges::find(this->contents_.emotes, alias,
                                         &jiltvsets::Entry::name);
    const bool conflict = taken != this->contents_.emotes.end();
    const QPointer<JiltvEmotesDialog> self = this;
    if (conflict)
    {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("JilTV emotes"),
            QStringLiteral("%1 already has an emote called %2.\n\nReplace it "
                           "with this one?")
                .arg(setName, alias),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (!self || answer != QMessageBox::Yes || set != this->setId())
        {
            return;
        }
    }
    this->busy_ = true;
    this->setStatus(QStringLiteral("Adding %1...").arg(alias));
    this->updateActions();
    jiltvsets::add(
        set, entry.id, alias, conflict,
        [self, set, alias] {
            if (self)
            {
                self->finishEdit(set, QStringLiteral("Added %1.").arg(alias));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->failEdit(error);
            }
        });
}

void JiltvEmotesDialog::replaceWithSelected()
{
    const auto entry = *this->selected();
    const auto old = *this->replacing_;
    const auto alias = this->name_->text().trimmed();
    const auto set = this->setId();
    const QPointer<JiltvEmotesDialog> self = this;
    this->busy_ = true;
    this->setStatus(QStringLiteral("Replacing %1...").arg(old.name));
    this->updateActions();
    jiltvsets::replace(
        set, old.id, entry.id, alias,
        [self, set, old, alias] {
            if (self)
            {
                self->stopReplacing();
                self->finishEdit(
                    set, alias == old.name
                             ? QStringLiteral("Replaced %1.").arg(old.name)
                             : QStringLiteral("Replaced %1 with %2.")
                                   .arg(old.name, alias));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->failEdit(error);
            }
        });
}

void JiltvEmotesDialog::renameSelected()
{
    const auto entry = *this->selected();
    const auto alias = this->name_->text().trimmed();
    const auto set = this->setId();
    const QPointer<JiltvEmotesDialog> self = this;
    this->busy_ = true;
    this->setStatus(QStringLiteral("Renaming %1...").arg(entry.name));
    this->updateActions();
    jiltvsets::rename(
        set, entry.id, alias,
        [self, set, entry, alias] {
            if (self)
            {
                self->finishEdit(
                    set,
                    QStringLiteral("Renamed %1 to %2.").arg(entry.name, alias));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->failEdit(error);
            }
        });
}

void JiltvEmotesDialog::removeSelected()
{
    const auto *current = this->selected();
    if (current == nullptr || this->busy_)
    {
        return;
    }
    const auto entry = *current;
    const auto set = this->setId();
    const QPointer<JiltvEmotesDialog> self = this;
    this->busy_ = true;
    this->setStatus(QStringLiteral("Removing %1...").arg(entry.name));
    this->updateActions();
    jiltvsets::remove(
        set, entry.id,
        [self, set, entry] {
            if (self)
            {
                self->finishEdit(set,
                                 QStringLiteral("Removed %1.").arg(entry.name));
            }
        },
        [self](const QString &error) {
            if (self)
            {
                self->failEdit(error);
            }
        });
}

void JiltvEmotesDialog::startReplacing()
{
    const auto *entry = this->selected();
    if (entry == nullptr || this->busy_)
    {
        return;
    }
    const auto old = *entry;
    this->tabs_->setCurrentIndex(SEARCH_TAB);
    this->replacing_ = old;
    this->replaceLabel_->setText(
        QStringLiteral("Replacing %1. Pick the new emote.").arg(old.name));
    this->replaceLabel_->show();
    this->cancelReplace_->show();
    this->name_->setText(old.name);
    this->search_->setFocus();
    this->search_->selectAll();
    this->updateActions();
}

void JiltvEmotesDialog::stopReplacing()
{
    if (!this->replacing_)
    {
        return;
    }
    this->replacing_.reset();
    this->replaceLabel_->hide();
    this->cancelReplace_->hide();
    const auto *entry = this->selected();
    this->name_->setText(entry == nullptr ? QString() : entry->name);
}

void JiltvEmotesDialog::finishEdit(const QString &setId, const QString &message)
{
    this->busy_ = false;
    this->setStatus(message);
    if (setId == this->setId())
    {
        this->loadContents(true);
    }
    this->updateActions();
}

void JiltvEmotesDialog::failEdit(const QString &message)
{
    this->busy_ = false;
    this->signIn_->setVisible(!JiltvAuth::instance().signedIn());
    this->setStatus(message, true);
    this->updateActions();
}

void JiltvEmotesDialog::setStatus(const QString &text, bool error)
{
    this->status_->setStyleSheet(error ? QStringLiteral("color: #ff6b6b")
                                       : QString());
    this->status_->setText(text);
    this->status_->setVisible(!this->modern_ || !text.isEmpty());
}

void JiltvEmotesDialog::updateGrid()
{
    const auto width = this->list_->viewport()->width() - 1;
    const auto columns = std::max(width / MODERN_TILE_SIZE.width(), 1);
    const QSize grid(width / columns, MODERN_TILE_SIZE.height());
    if (grid != this->list_->gridSize())
    {
        this->list_->setGridSize(grid);
    }
}

bool JiltvEmotesDialog::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::Resize && object == this->list_->viewport())
    {
        this->updateGrid();
    }
    if (event->type() == QEvent::KeyPress)
    {
        const auto key = static_cast<QKeyEvent *>(event)->key();
        const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
        if (object == this->search_ && (enter || key == Qt::Key_Down))
        {
            if (this->list_->count() > 0)
            {
                if (this->list_->currentRow() < 0)
                {
                    this->list_->setCurrentRow(0);
                }
                this->list_->setFocus();
            }
            return true;
        }
        if ((object == this->name_ || object == this->list_) && enter)
        {
            if (object == this->name_ || this->searching())
            {
                this->runPrimary();
            }
            return true;
        }
        if (object == this->list_ && key == Qt::Key_Delete &&
            !this->searching())
        {
            this->removeSelected();
            return true;
        }
    }
    return BasePopup::eventFilter(object, event);
}

}  // namespace chatterino
