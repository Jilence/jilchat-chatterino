// SPDX-FileCopyrightText: 2017 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/EmotePopup.hpp"

#include "Application.hpp"
#include "common/enums/MessageContext.hpp"
#include "common/QLogging.hpp"
#include "controllers/accounts/AccountController.hpp"
#include "controllers/emotes/EmoteController.hpp"
#include "controllers/hotkeys/HotkeyController.hpp"
#include "debug/Benchmark.hpp"
#include "messages/Emote.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"
#include "messages/Message.hpp"
#include "messages/MessageBuilder.hpp"
#include "messages/MessageElement.hpp"
#include "providers/bttv/BttvEmotes.hpp"
#include "providers/bttv/BttvPersonalEmotes.hpp"
#include "providers/emoji/Emojis.hpp"
#include "providers/ffz/FfzEmotes.hpp"
#include "providers/jiltv/Jiltv.hpp"
#include "providers/kick/KickAccount.hpp"
#include "providers/kick/KickChatServer.hpp"
#include "providers/seventv/SeventvEmotes.hpp"
#include "providers/seventv/SeventvPersonalEmotes.hpp"
#include "providers/twitch/TwitchAccount.hpp"
#include "providers/twitch/TwitchChannel.hpp"
#include "providers/twitch/TwitchUser.hpp"
#include "providers/twitch/TwitchUsers.hpp"
#include "singletons/Fonts.hpp"
#include "singletons/Settings.hpp"
#include "singletons/Theme.hpp"
#include "singletons/WindowManager.hpp"
#include "util/Helpers.hpp"
#include "util/QStringHash.hpp"
#include "widgets/helper/ChannelView.hpp"
#include "widgets/helper/EmoteSectionBar.hpp"
#include "widgets/Notebook.hpp"
#include "widgets/Scrollbar.hpp"

#include <QAbstractButton>
#include <QHBoxLayout>
#include <QPointer>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QStringBuilder>
#include <QTabWidget>

#include <algorithm>
#include <ranges>
#include <utility>

using namespace Qt::Literals;

namespace {

using namespace chatterino;
using namespace Qt::Literals;

constexpr int LINES_PER_EMOTE_CHUNK = 4;
constexpr qsizetype MAX_PRELOADED_EMOTES = 400;
constexpr qreal EMOTE_ROW_PADDING = 26;

bool emojiHasShortCode(const EmojiPtr &emoji, const QString &shortCode)
{
    auto it = std::ranges::find(emoji->shortCodes, shortCode);
    return it != emoji->shortCodes.end();
}

std::optional<EmotePtr> findEmoteByName(const EmoteName &name,
                                        const EmoteMap &emoteMap)
{
    auto it = emoteMap.find(name);
    return it == emoteMap.cend() ? std::nullopt
                                 : std::optional<EmotePtr>(it->second);
}

QString toEmojiShortCode(const QString &shortCodeWithColons)
{
    if (shortCodeWithColons.length() > 2)
    {
        return shortCodeWithColons.mid(1, shortCodeWithColons.length() - 2);
    }

    return shortCodeWithColons;
}

bool isFavouriteEmoteOrEmoji(const QString &identifier, bool isEmoji)
{
    if (isEmoji)
    {
        const auto &shortCodes = getSettings()->favouriteEmojis.getValue();
        auto shortCode = toEmojiShortCode(identifier);

        auto it = std::ranges::find_if(
            shortCodes, [&shortCode](const auto &otherShortCode) {
                return shortCode == otherShortCode;
            });
        return it != shortCodes.end();
    }

    const auto &emoteNames = getSettings()->favouriteEmotes.getValue();
    auto it = std::ranges::find_if(emoteNames,
                                   [identifier](const auto &otherEmoteName) {
                                       return identifier == otherEmoteName;
                                   });
    return it != emoteNames.end();
}

auto saveFavouriteEmojis(const std::unordered_map<QString, EmojiPtr> &emojis)
{
    QStringList emojiNames;
    emojiNames.reserve(static_cast<qsizetype>(emojis.size()));

    std::ranges::transform(emojis, std::back_inserter(emojiNames),
                           [](const auto &it) {
                               return it.first;
                           });

    getSettings()->favouriteEmojis = emojiNames;
}

auto makeTitleMessage(const QString &title)
{
    MessageBuilder builder;
    builder.emplace<TextElement>(title, MessageElementFlag::Text);
    builder->flags.set(MessageFlag::Centered);
    return builder.release();
}

auto makeEmoteMessageSorted(const std::vector<EmotePtr> &emotes,
                            const QString &emptyText = {})
{
    MessageBuilder builder;
    builder->flags.set(MessageFlag::Centered);
    builder->flags.set(MessageFlag::DisableCompactEmotes);

    if (emotes.empty())
    {
        builder.emplace<TextElement>(emptyText, MessageElementFlag::Text,
                                     MessageColor::System);
        return builder.release();
    }

    for (const auto &emote : emotes)
    {
        builder
            .emplace<EmoteElement>(
                emote, MessageElementFlags{MessageElementFlag::AlwaysShow,
                                           MessageElementFlag::Emote})
            ->setLink(Link(Link::InsertText, emote->name.string));
    }

    return builder.release();
}

struct EmoteRows {
    qreal width = 0;
    qreal spacing = 0;
    qreal emoteScale = 1;
    float imageScale = 1;
};

std::vector<EmotePtr> sortedEmotes(const EmoteMap &map)
{
    std::vector<EmotePtr> emotes;
    emotes.reserve(map.size());
    for (const auto &[_name, ptr] : map)
    {
        emotes.emplace_back(ptr);
    }
    std::ranges::sort(emotes, [](const auto &l, const auto &r) {
        return compareEmoteStrings(l->name.string, r->name.string);
    });
    return emotes;
}

std::vector<std::vector<EmotePtr>> splitIntoChunks(
    const std::vector<EmotePtr> &emotes, const EmoteRows &rows)
{
    std::vector<std::vector<EmotePtr>> chunks(1);
    qreal x = 0;
    int line = 0;
    for (const auto &emote : emotes)
    {
        const auto width =
            emote->images.getImageOrLoadedNoLoad(rows.imageScale)
                ->size()
                .width() *
            rows.emoteScale;
        if (x > 0 && x + width > rows.width)
        {
            x = 0;
            if (++line == LINES_PER_EMOTE_CHUNK)
            {
                line = 0;
                chunks.emplace_back();
            }
        }
        chunks.back().push_back(emote);
        x += width + rows.spacing;
    }
    return chunks;
}

EmoteRows makeEmoteRows(int popupWidth, float scale, float imageScale)
{
    const auto spacing = getApp()
                             ->getFonts()
                             ->getFontMetrics(FontStyle::ChatMedium, scale)
                             .horizontalAdvance(' ');
    return {
        .width = popupWidth - EMOTE_ROW_PADDING * scale,
        .spacing = getSettings()->removeSpacesBetweenEmotes
                       ? 0.0
                       : static_cast<qreal>(spacing),
        .emoteScale = scale * getSettings()->emoteScale.getValue(),
        .imageScale = imageScale,
    };
}

void preloadEmotes(const std::shared_ptr<const EmoteMap> &emotes,
                   float imageScale)
{
    if (!emotes)
    {
        return;
    }
    const auto sorted = sortedEmotes(*emotes);
    for (const auto &emote : sorted | std::views::take(MAX_PRELOADED_EMOTES))
    {
        emote->images.getImageOrLoaded(imageScale);
    }
}

auto makeEmojiMessage(const std::vector<EmojiPtr> &emojiMap,
                      const QString &emptyText = {})
{
    MessageBuilder builder;
    builder->flags.set(MessageFlag::Centered);
    builder->flags.set(MessageFlag::DisableCompactEmotes);

    if (emojiMap.empty() && !emptyText.isEmpty())
    {
        builder.emplace<TextElement>(emptyText, MessageElementFlag::Text,
                                     MessageColor::System);
        return builder.release();
    }

    for (const auto &value : emojiMap)
    {
        builder
            .emplace<EmoteElement>(
                value->emote,
                MessageElementFlags{MessageElementFlag::AlwaysShow,
                                    MessageElementFlag::EmojiAll})
            ->setLink(
                Link(Link::Type::InsertText, ":" + value->shortCodes[0] + ":"));
    }

    return builder.release();
}

auto makeUnavailableEmoteMessage(const std::vector<QString> &emoteNames)
{
    MessageBuilder builder;
    builder->flags.set(MessageFlag::Centered);

    for (const auto &emoteName : emoteNames)
    {
        builder
            .emplace<TextElement>(
                emoteName, MessageElementFlags{MessageElementFlag::EmoteText,
                                               MessageElementFlag::AlwaysShow})
            ->setLink(Link(Link::Type::InsertText, emoteName));
    }

    return builder.release();
}

auto makeInfoTextMessage(const QString &text)
{
    MessageBuilder builder;
    builder->flags.set(MessageFlag::Centered);
    builder.emplace<TextElement>(
        text,
        MessageElementFlags{MessageElementFlag::Text,
                            MessageElementFlag::AlwaysShow},
        MessageColor::System);

    return builder.release();
}

void preloadJiltvEmotes(TwitchChannel *channel, float imageScale)
{
    auto &jiltv = Jiltv::instance();
    if (channel != nullptr)
    {
        preloadEmotes(jiltv.channelEmotes(channel->roomId()), imageScale);
        preloadEmotes(
            jiltv.personalEmotes(
                getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
                channel->getName()),
            imageScale);
    }
    preloadEmotes(jiltv.globalEmotes(), imageScale);
}

void addEmotes(Channel &channel, const EmoteMap &emotes, const QString &title,
               const EmoteRows &rows)
{
    channel.addMessage(makeTitleMessage(title), MessageContext::Original);
    for (const auto &chunk : splitIntoChunks(sortedEmotes(emotes), rows))
    {
        channel.addMessage(makeEmoteMessageSorted(chunk, "No emotes available"),
                           MessageContext::Original);
    }
}

ChannelPtr makeEmoteChannel()
{
    auto channel = std::make_shared<Channel>("", Channel::Type::None);
    channel->growMessageLimit(1);
    return channel;
}

void showEmoteChannel(ChannelView &view, const ChannelPtr &channel)
{
    view.setChannel(channel);
    view.getScrollBar().scrollToTop();
}

void addSection(std::vector<EmoteSectionBar::Section> &sections,
                const Channel &channel, const QString &title,
                const EmoteMap &emotes,
                std::shared_ptr<TwitchUser> owner = nullptr)
{
    if (emotes.empty())
    {
        return;
    }
    const bool hasOwner = owner && !owner->id.isEmpty();
    sections.push_back({
        .key = hasOwner ? owner->id : title,
        .title = title,
        .owner = hasOwner ? std::move(owner) : nullptr,
        .image =
            hasOwner
                ? nullptr
                : sortedEmotes(emotes).front()->images.getImageOrLoadedNoLoad(
                      1),
        .firstMessage = channel.countMessages(),
    });
}

void addTwitchEmoteSets(const std::shared_ptr<const EmoteMap> &local,
                        const std::shared_ptr<const TwitchEmoteSetMap> &sets,
                        Channel &globalChannel, Channel &subChannel,
                        const QString &currentChannelID,
                        const QString &channelName, const EmoteRows &rows,
                        const EmoteRows &subRows,
                        std::vector<EmoteSectionBar::Section> &sections)
{
    if (!local->empty())
    {
        addSection(sections, subChannel, channelName, *local,
                   getApp()->getTwitchUsers()->resolveID({currentChannelID}));
        addEmotes(subChannel, *local, channelName % u" (Follower)", subRows);
    }

    std::vector<
        std::pair<QString, std::reference_wrapper<const TwitchEmoteSet>>>
        sortedSets;
    sortedSets.reserve(sets->size());
    for (const auto &[_id, set] : *sets)
    {
        if (set.owner->id == currentChannelID)
        {
            addSection(sections, subChannel, set.title(), set.emotes,
                       set.owner);
            addEmotes(subChannel, set.emotes, set.title(), subRows);
        }
        else
        {
            sortedSets.emplace_back(set.title(), std::cref(set));
        }
    }

    std::ranges::sort(sortedSets, [](const auto &a, const auto &b) {
        return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
    });

    for (const auto &[title, set] : sortedSets)
    {
        if (set.get().isSubLike)
        {
            addSection(sections, subChannel, title, set.get().emotes,
                       set.get().owner);
            addEmotes(subChannel, set.get().emotes, title, subRows);
        }
        else
        {
            addEmotes(globalChannel, set.get().emotes, title, rows);
        }
    }
}

void loadEmojis(ChannelView &view, const std::vector<EmojiPtr> &emojiMap)
{
    static auto emoteCategoryMap = [&] {
        std::map<QString, std::vector<EmojiPtr>> emoteCatMap;

        for (const auto &emoji : emojiMap)
        {
            auto cat = emoteCatMap.find(emoji->category);
            if (cat != emoteCatMap.end())
            {
                auto &vec = cat->second;
                vec.push_back(emoji);
            }
            else
            {
                emoteCatMap.emplace(emoji->category,
                                    std::vector<EmojiPtr>{emoji});
            }
        }
        return emoteCatMap;
    }();

    ChannelPtr emojiChannel(new Channel("", Channel::Type::None));

    view.setChannel(emojiChannel);

    for (auto &it : emoteCategoryMap)
    {
        if (it.first == "Component")
        {
            continue;
        }

        emojiChannel->addMessage(makeTitleMessage(it.first),
                                 MessageContext::Original);
        emojiChannel->addMessage(makeEmojiMessage(it.second),
                                 MessageContext::Original);
    }

    emojiChannel->addMessage(makeTitleMessage("Component"),
                             MessageContext::Original);
    emojiChannel->addMessage(makeEmojiMessage(emoteCategoryMap["Component"]),
                             MessageContext::Original);
}

void loadEmojis(Channel &channel, const std::vector<EmojiPtr> &emojiMap,
                const QString &title)
{
    channel.addMessage(makeTitleMessage(title), MessageContext::Original);
    channel.addMessage(makeEmojiMessage(emojiMap), MessageContext::Original);
}

bool emoteMatchesSearchAndTags(const EmotePtr &emote, const QString &queryText,
                               const QStringList &queryTags)
{
    bool tagsMatch =
        queryTags.empty() ||
        std::ranges::any_of(queryTags, [&](const QString &queryTag) {
            return std::ranges::any_of(
                emote->tags, [&](const QString &emoteTag) {
                    return emoteTag.contains(queryTag, Qt::CaseInsensitive);
                });
        });

    return tagsMatch &&
           (emote->name.string.contains(queryText, Qt::CaseInsensitive) ||
            (emote->baseName.has_value() &&
             emote->baseName.value().string.contains(queryText,
                                                     Qt::CaseInsensitive)));
}

EmoteMap filterEmoteMap(const QString &text, const QStringList &tags,
                        const EmoteMap &emotes)
{
    EmoteMap filteredMap;

    for (const auto &emote : emotes)
    {
        if (emoteMatchesSearchAndTags(emote.second, text, tags))
        {
            filteredMap.insert(emote);
        }
    }

    return filteredMap;
}

/// Extracts the search word and tags from the search input. If two search words
/// exist that don't have the `tag:` prefix, only the first one is considered.
/// Examples:
///  - "tag:foo bar tag:baz" returns ("bar", ["foo", "baz"])
///  - "asdf ta" returns ("asdf", [])
std::pair<QString, QStringList> getSearchWordAndTags(const QString &text)
{
    static const QRegularExpression regex(
        R"((?:tag:(\S+))|(\S+))", QRegularExpression::CaseInsensitiveOption);

    QStringList tags;
    QString searchWord;

    for (const auto &match : regex.globalMatch(text))
    {
        if (match.hasCaptured(1))
        {
            tags.append(match.captured(1));
        }
        else if (match.hasCaptured(2) && searchWord.isEmpty())
        {
            // it might happen that we match the second capture group twice
            // if we are in the middle of typing a tag after the emote name
            // e.g. "emote ta". We therefore only consider the first match of
            // the second capture group.
            searchWord = match.captured(2);
        }
    }

    return {searchWord, tags};
}

}  // namespace

namespace chatterino {

EmotePopup::EmotePopup(QWidget *parent)
    : BasePopup({BaseWindow::EnableCustomFrame, BaseWindow::DisableLayoutSave},
                parent)
    , search_(new QLineEdit())
    , notebook_(new Notebook(this))
{
    // this->setStayInScreenRect(true);
    this->setWindowRole(u"chatterino.emote-popup"_s);
    auto bounds = getApp()->getWindows()->emotePopupBounds();
    if (bounds.size().isEmpty())
    {
        bounds.setSize(QSize{300, 500} * this->scale());
    }
    this->setInitialBounds(bounds, widgets::BoundsChecking::DesiredPosition);

    auto *layout = new QVBoxLayout();
    this->getLayoutContainer()->setLayout(layout);

    QRegularExpression searchRegex(R"((?:tag:\S+ )*\S+(?: tag:\S+)*)");
    searchRegex.setPatternOptions(QRegularExpression::CaseInsensitiveOption);

    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *layout2 = new QHBoxLayout();
    layout2->setContentsMargins(8, 8, 8, 8);
    layout2->setSpacing(8);

    this->search_->setPlaceholderText("Search all emotes...");
    this->search_->setValidator(new QRegularExpressionValidator(searchRegex));
    this->search_->setClearButtonEnabled(true);
    this->search_->findChild<QAbstractButton *>()->setIcon(
        QPixmap(":/buttons/clearSearch.png"));
    this->search_->installEventFilter(this);
    layout2->addWidget(this->search_);

    layout->addLayout(layout2);

    QObject::connect(this->search_, &QLineEdit::textChanged, this,
                     &EmotePopup::filterEmotes);

    auto clicked = [this](const MessageLayoutElement *hoveredElement,
                          Qt::KeyboardModifiers modifiers) {
        if (modifiers.testFlag(Qt::KeyboardModifier::ControlModifier))
        {
            if (hoveredElement == nullptr)
            {
                return;
            }

            const auto *page = this->notebook_->getSelectedPage();

            auto identifier = hoveredElement->getLink().value;
            if (identifier.isEmpty())
            {
                return;
            }

            if (this->favouritesView_ == page)
            {
                auto isEmoji = hoveredElement->getCreator().getFlags().hasAny(
                    MessageElementFlag::EmojiAll);

                if (isEmoji)
                {
                    this->removeFavouriteEmoji(toEmojiShortCode(identifier));
                }
                else
                {
                    this->removeFavouriteEmote(EmoteName{identifier});
                }
            }
            else if (this->viewEmojis_ == page)
            {
                this->addFavouriteEmoji(toEmojiShortCode(identifier));
            }
            else
            {
                this->addFavouriteEmote(EmoteName{identifier});
            }

            if (!modifiers.testFlag(Qt::KeyboardModifier::ShiftModifier))
            {
                return;
            }
        }

        this->linkClicked.invoke(hoveredElement->getLink());
    };

    auto makeView = [&](QString tabTitle, bool addToNotebook = true) {
        auto *view = new ChannelView(nullptr);

        view->setOverrideFlags(MessageElementFlags{
            MessageElementFlag::Default, MessageElementFlag::AlwaysShow,
            MessageElementFlag::EmoteImage});
        view->setEnableScrollingToBottom(false);
        // We can safely ignore this signal connection since the ChannelView is deleted
        // either when the notebook is deleted, or when our main layout is deleted.
        std::ignore = view->elementClicked.connect(clicked);

        if (addToNotebook)
        {
            this->notebook_->addPage(view, std::move(tabTitle));
        }

        std::ignore = view->messageMenuCreated.connect(
            [this](QMenu *menu, const MessageLayoutElement *hoveredElement) {
                if (hoveredElement == nullptr)
                {
                    return;
                }

                auto flags = hoveredElement->getCreator().getFlags();

                if (!flags.hasAny(MessageElementFlag::EmojiAll,
                                  MessageElementFlag::Emote))
                {
                    return;
                }

                QAction *favouriteAction;
                if (menu->actions().isEmpty())
                {
                    favouriteAction = menu->addAction("Favourite");
                }
                else
                {
                    favouriteAction = new QAction("Favourite");
                    menu->insertAction(menu->actions().constFirst(),
                                       favouriteAction);
                }

                auto isEmoji = flags.hasAny(MessageElementFlag::EmojiAll);
                const auto &identifier = hoveredElement->getLink().value;

                favouriteAction->setCheckable(true);
                favouriteAction->setChecked(
                    isFavouriteEmoteOrEmoji(identifier, isEmoji));

                QObject::connect(
                    favouriteAction, &QAction::triggered,
                    [this, identifier, isEmoji](bool checked) {
                        if (!checked)
                        {
                            if (isEmoji)
                            {
                                this->removeFavouriteEmoji(
                                    toEmojiShortCode(identifier));
                            }
                            else
                            {
                                this->removeFavouriteEmote(
                                    EmoteName{identifier});
                            }
                        }
                        else
                        {
                            if (isEmoji)
                            {
                                this->addFavouriteEmoji(
                                    toEmojiShortCode(identifier));
                            }
                            else
                            {
                                this->addFavouriteEmote(EmoteName{identifier});
                            }
                        }
                    });
            });

        return view;
    };

    this->searchView_ = makeView("", false);
    this->searchView_->hide();
    layout->addWidget(this->searchView_);

    layout->addWidget(this->notebook_);
    layout->setContentsMargins(0, 0, 0, 0);

    this->favouritesView_ = makeView("Favourite");
    this->subEmotesView_ = makeView("", false);
    this->subPage_ = new QWidget;
    this->sectionBar_ = new EmoteSectionBar;
    this->sectionBar_->hide();
    auto *subLayout = new QHBoxLayout(this->subPage_);
    subLayout->setContentsMargins(0, 0, 0, 0);
    subLayout->setSpacing(0);
    subLayout->addWidget(this->sectionBar_);
    subLayout->addWidget(this->subEmotesView_, 1);
    this->notebook_->addPage(this->subPage_, "Subs");
    this->sectionBar_->onSelected = [this](size_t message) {
        auto &scrollBar = this->subEmotesView_->getScrollBar();
        scrollBar.setDesiredValue(scrollBar.getMinimum() +
                                  static_cast<qreal>(message));
    };
    this->signalHolder_.managedConnect(
        this->subEmotesView_->getScrollBar().getCurrentValueChanged(), [this] {
            const auto value =
                this->subEmotesView_->getScrollBar().getRelativeCurrentValue();
            this->sectionBar_->setCurrentMessage(
                static_cast<size_t>(std::max(0.0, value + 0.001)));
        });
    this->channelEmotesView_ = makeView("Channel");
    this->globalEmotesView_ = makeView("Global");
    this->viewEmojis_ = makeView("Emojis");

    this->notebook_->select(this->subPage_);

    loadEmojis(*this->viewEmojis_,
               getApp()->getEmotes()->getEmojis()->getEmojis());
    this->addShortcuts();
    this->signalHolder_.managedConnect(getApp()->getHotkeys()->onItemsUpdated,
                                       [this]() {
                                           this->clearShortcuts();
                                           this->addShortcuts();
                                       });

    this->search_->setFocus();

    this->signalHolder_.managedConnect(
        getApp()->getAccounts()->twitch.emotesReloaded,
        [this](auto *, const auto &result) {
            if (!result)
            {
                return;
            }
            this->reloadEmotes();
        });

    this->resizeTimer_.setSingleShot(true);
    this->resizeTimer_.setInterval(100);
    QObject::connect(&this->resizeTimer_, &QTimer::timeout, this, [this] {
        if (this->width() == this->builtWidth_)
        {
            return;
        }
        this->reloadEmotes();
        if (!this->search_->text().isEmpty())
        {
            this->filterEmotes(this->search_->text());
        }
    });

    this->themeChangedEvent();
}

void EmotePopup::addShortcuts()
{
    HotkeyController::HotkeyMap actions{
        {"openTab",
         [this](std::vector<QString> arguments) -> QString {
             if (arguments.empty())
             {
                 qCWarning(chatterinoHotkeys)
                     << "openTab shortcut called without arguments. Takes "
                        "only one argument: tab specifier";
                 return "openTab shortcut called without arguments. "
                        "Takes only one argument: tab specifier";
             }
             auto target = arguments.at(0);
             if (target == "last")
             {
                 this->notebook_->selectLastTab();
             }
             else if (target == "next")
             {
                 this->notebook_->selectNextTab();
             }
             else if (target == "previous")
             {
                 this->notebook_->selectPreviousTab();
             }
             else
             {
                 bool ok{false};
                 int result = target.toInt(&ok);
                 if (ok)
                 {
                     this->notebook_->selectVisibleIndex(result, false);
                 }
                 else
                 {
                     qCWarning(chatterinoHotkeys)
                         << "Invalid argument for openTab shortcut";
                     return QString("Invalid argument for openTab "
                                    "shortcut: \"%1\". Use \"last\", "
                                    "\"next\", \"previous\" or an integer.")
                         .arg(target);
                 }
             }
             return "";
         }},
        {"delete",
         [this](const std::vector<QString> &) -> QString {
             this->close();
             return "";
         }},
        {"scrollPage",
         [this](std::vector<QString> arguments) -> QString {
             if (arguments.empty())
             {
                 qCWarning(chatterinoHotkeys)
                     << "scrollPage hotkey called without arguments!";
                 return "scrollPage hotkey called without arguments!";
             }
             auto direction = arguments.at(0);
             auto *page = this->notebook_->getSelectedPage();
             auto *channelView = page == this->subPage_
                                     ? this->subEmotesView_
                                     : dynamic_cast<ChannelView *>(page);

             auto &scrollbar = channelView->getScrollBar();
             if (direction == "up")
             {
                 scrollbar.offset(-scrollbar.getPageSize());
             }
             else if (direction == "down")
             {
                 scrollbar.offset(scrollbar.getPageSize());
             }
             else
             {
                 qCWarning(chatterinoHotkeys) << "Unknown scroll direction";
             }
             return "";
         }},

        {"reject", nullptr},
        {"accept", nullptr},
        {"search",
         [this](const std::vector<QString> &) -> QString {
             this->search_->setFocus();
             this->search_->selectAll();
             return "";
         }},
    };

    this->shortcuts_ = getApp()->getHotkeys()->shortcutsForCategory(
        HotkeyCategory::PopupWindow, actions, this);
}

void EmotePopup::preload(const ChannelPtr &channel, float imageScale)
{
    auto *twitchChannel = dynamic_cast<TwitchChannel *>(channel.get());
    preloadJiltvEmotes(twitchChannel, imageScale);
    if (twitchChannel == nullptr)
    {
        return;
    }

    const auto login =
        getApp()->getAccounts()->twitch.getCurrent()->getUserName();
    const auto name = twitchChannel->getName();
    if (Jiltv::instance().personalEmotes(login, name))
    {
        return;
    }
    Jiltv::instance().loadPersonalEmotes(
        login,
        [login, name, imageScale] {
            preloadEmotes(Jiltv::instance().personalEmotes(login, name),
                          imageScale);
        },
        name);
}

void EmotePopup::loadChannel(ChannelPtr channel)
{
    BenchmarkGuard guard("loadChannel");

    this->channel_ = std::move(channel);
    this->twitchChannel_ = dynamic_cast<TwitchChannel *>(this->channel_.get());
    this->kickChannel_ = dynamic_cast<KickChannel *>(this->channel_.get());

    this->setWindowTitle("Emotes in #" + this->channel_->getName());

    this->searchView_->setChannel(
        std::make_shared<Channel>("", Channel::Type::None));
    this->favouritesView_->setChannel(
        std::make_shared<Channel>("", Channel::Type::None));

    this->reloadEmotes();

    // The own JilTV personal emotes are asked for each time, as they can
    // change on the website
    if (this->twitchChannel_)
    {
        Jiltv::instance().loadPersonalEmotes(
            getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
            [self = QPointer(this)] {
                if (self)
                {
                    self->reloadEmotes();
                }
            },
            this->twitchChannel_->getName());
    }
}

void EmotePopup::addFavouriteEmoji(const QString &shortCode)
{
    if (shortCode.isEmpty())
    {
        return;
    }
    if (this->favouriteEmojis_.contains(shortCode))
    {
        return;
    }

    for (const auto &emoji : getApp()->getEmotes()->getEmojis()->getEmojis())
    {
        if (emojiHasShortCode(emoji, shortCode))
        {
            this->favouriteEmojis_.emplace(shortCode, emoji);
            break;
        }
    }

    this->updateFavouriteEmotesAndEmojis();
    saveFavouriteEmojis(this->favouriteEmojis_);
}

void EmotePopup::addFavouriteEmote(const EmoteName &name)
{
    //
    // Note that we are checking the persistent list of favourite emote names
    // rather than the internal vector of favouriteEmotes_. We do this because
    // in order to populate the favouriteEmotes_ list, we first need to download
    // all Emotes we have access to from Twitch. This can take considerable
    // time during which the persistent list and the internal list are
    // effectively out of sync. If there is a connection issue, these two lists
    // may not sync up at all. Using the persistent list is the safe choice.
    //
    auto emoteNames = getSettings()->favouriteEmotes.getValue();
    for (const auto &emotePresentName : emoteNames)
    {
        if (emotePresentName == name.string)
        {
            return;
        }
    }
    auto emote = this->findEmote(name);
    if (!emote)
    {
        return;
    }

    this->favouriteEmotes_.push_back(std::move(*emote));

    emoteNames.push_back(name.string);
    getSettings()->favouriteEmotes = emoteNames;

    this->updateFavouriteEmotesAndEmojis();
}

void EmotePopup::removeFavouriteEmoji(const QString &shortCode)
{
    this->favouriteEmojis_.erase(shortCode);
    saveFavouriteEmojis(this->favouriteEmojis_);

    this->updateFavouriteEmotesAndEmojis();
}

void EmotePopup::removeFavouriteEmote(const EmoteName &name)
{
    std::erase_if(this->favouriteEmotes_, [name](const auto &emote) {
        return emote->name == name;
    });

    auto emoteNames = getSettings()->favouriteEmotes.getValue();
    emoteNames.removeIf([name](const auto &emoteName) {
        return emoteName == name.string;
    });
    getSettings()->favouriteEmotes = emoteNames;

    this->updateFavouriteEmotesAndEmojis();
}

void EmotePopup::updateFavouriteEmotesAndEmojis()
{
    auto chan = this->favouritesView_->underlyingChannel();
    chan->clearMessages();

    if (this->favouriteEmotes_.empty() && this->favouriteEmojis_.empty())
    {
        auto msg = makeInfoTextMessage(
            "No favourites. You can add them by Ctrl+clicking on an Emote or "
            "marking it as favourite in the context menu");
        chan->addMessage(msg, MessageContext::Original);

        return;
    }

    // Add Emotes
    if (!this->favouriteEmotes_.empty())
    {
        chan->addMessage(makeEmoteMessageSorted(this->favouriteEmotes_),
                         MessageContext::Original);
    }

    // Add Emojis
    if (!this->favouriteEmojis_.empty())
    {
        std::vector<EmojiPtr> emojis;
        emojis.reserve(this->favouriteEmotes_.size());
        std::ranges::transform(this->favouriteEmojis_,
                               std::back_inserter(emojis), [](const auto &v) {
                                   return v.second;
                               });
        chan->addMessage(makeEmojiMessage(emojis), MessageContext::Original);
    }

    // Show favourited Emotes that are currently not available
    std::vector<QString> unavailableEmotes;
    for (const auto &emoteName : getSettings()->favouriteEmotes.getValue())
    {
        auto it = std::ranges::find_if(
            this->favouriteEmotes_, [emoteName](const auto &emote) {
                return emoteName == emote->name.string;
            });
        if (it == this->favouriteEmotes_.end())
        {
            unavailableEmotes.push_back(emoteName);
        }
    }
    if (!unavailableEmotes.empty())
    {
        static const auto explainUnavailability =
            u"Emotes can be unavailable because they are specific for a "
            u"particular channel, you are no longer subscribed to a channel "
            u"that provides the emotes or we were unable to verify that you "
            u"have access to an emote due to network issues."_s;

        auto msg =
            makeInfoTextMessage("Currently unavailable favourite emotes");
        chan->addMessage(msg, MessageContext::Original);

        msg = makeInfoTextMessage(explainUnavailability);
        chan->addMessage(msg, MessageContext::Original);

        chan->addMessage(makeUnavailableEmoteMessage(unavailableEmotes),
                         MessageContext::Original);
    }
}

void EmotePopup::reloadEmotes()
{
    const float imageScale =
        this->scale() * static_cast<float>(this->devicePixelRatio());
    const auto rows = makeEmoteRows(this->width(), this->scale(), imageScale);
    const auto subRows = makeEmoteRows(
        this->width() - EmoteSectionBar::widthForScale(this->scale()),
        this->scale(), imageScale);
    std::vector<EmoteSectionBar::Section> sections;
    this->builtWidth_ = this->width();
    const auto subChannel = makeEmoteChannel();
    const auto globalChannel = makeEmoteChannel();
    const auto channelChannel = makeEmoteChannel();

    const auto jiltvGlobal = Jiltv::instance().globalEmotes();
    preloadJiltvEmotes(this->twitchChannel_, imageScale);
    if (jiltvGlobal)
    {
        addEmotes(*globalChannel, *jiltvGlobal, "JilTV", rows);
    }

    if (this->twitchChannel_)
    {
        addTwitchEmoteSets(
            twitchChannel_->localTwitchEmotes(),
            *getApp()->getAccounts()->twitch.getCurrent()->accessEmoteSets(),
            *globalChannel, *subChannel, twitchChannel_->roomId(),
            twitchChannel_->getName(), rows, subRows, sections);

        // channel, JilTV first
        if (auto jiltv =
                Jiltv::instance().channelEmotes(this->twitchChannel_->roomId()))
        {
            addEmotes(*channelChannel, *jiltv, "JilTV", rows);
        }
        if (getSettings()->enableBTTVChannelEmotes)
        {
            addEmotes(*channelChannel, *this->twitchChannel_->bttvEmotes(),
                      "BetterTTV", rows);
        }
        if (getSettings()->enableFFZChannelEmotes)
        {
            addEmotes(*channelChannel, *this->twitchChannel_->ffzEmotes(),
                      "FrankerFaceZ", rows);
        }
        if (getSettings()->enableSevenTVChannelEmotes)
        {
            addEmotes(*channelChannel, *this->twitchChannel_->seventvEmotes(),
                      "7TV", rows);
        }

        // (the preset assigned to this channel, if there is one)
        if (auto jiltvPersonal = Jiltv::instance().personalEmotes(
                getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
                this->twitchChannel_->getName()))
        {
            addSection(sections, *subChannel, "JilTV (Personal)",
                       *jiltvPersonal);
            addEmotes(*subChannel, *jiltvPersonal, "JilTV (Personal)", subRows);
        }
        for (const auto &map :
             getApp()->getSeventvPersonalEmotes()->getEmoteSetsForTwitchUser(
                 getApp()->getAccounts()->twitch.getCurrent()->getUserId()))
        {
            addSection(sections, *subChannel, "7TV (Personal)", *map);
            addEmotes(*subChannel, *map, "7TV (Personal)", subRows);
        }
        if (auto bttvPersonal = BttvPersonalEmotes::instance().getEmotes(
                getApp()->getAccounts()->twitch.getCurrent()->getUserId()))
        {
            addSection(sections, *subChannel, "BetterTTV (Personal)",
                       *bttvPersonal);
            addEmotes(*subChannel, *bttvPersonal, "BetterTTV (Personal)",
                      subRows);
        }
    }
    if (this->kickChannel_)
    {
        addEmotes(*globalChannel,
                  *getApp()->getKickChatServer()->globalEmotes(), "Kick", rows);

        if (Settings::instance().enableSevenTVChannelEmotes)
        {
            addEmotes(*channelChannel, *this->kickChannel_->seventvEmotes(),
                      "7TV", rows);
        }

        const auto personalEmotes =
            getApp()->getSeventvPersonalEmotes()->getEmoteSetsForKickUser(
                getApp()->getAccounts()->kick.current()->userID());
        for (const auto &map : personalEmotes)
        {
            addSection(sections, *subChannel, "7TV (Personal)", *map);
            addEmotes(*subChannel, *map, "7TV (Personal)", subRows);
        }
    }
    // global
    if (getSettings()->enableBTTVGlobalEmotes)
    {
        addEmotes(*globalChannel, *getApp()->getBttvEmotes()->emotes(),
                  "BetterTTV", rows);
    }
    if (getSettings()->enableFFZGlobalEmotes)
    {
        addEmotes(*globalChannel, *getApp()->getFfzEmotes()->emotes(),
                  "FrankerFaceZ", rows);
    }
    if (getSettings()->enableSevenTVGlobalEmotes)
    {
        addEmotes(*globalChannel, *getApp()->getSeventvEmotes()->globalEmotes(),
                  "7TV", rows);
    }

    this->favouriteEmotes_.clear();
    const auto &emoteNames = getSettings()->favouriteEmotes;
    for (const auto &emoteName : emoteNames.getValue())
    {
        auto emote = this->findEmote(EmoteName{emoteName});
        if (emote)
        {
            this->favouriteEmotes_.push_back(*emote);
        }
    }
    this->favouriteEmojis_.clear();
    const auto &emojiShortCodes = getSettings()->favouriteEmojis;
    for (const auto &shortCode : emojiShortCodes.getValue())
    {
        for (const auto &emoji :
             getApp()->getEmotes()->getEmojis()->getEmojis())
        {
            if (emojiHasShortCode(emoji, shortCode))
            {
                this->favouriteEmojis_.emplace(shortCode, emoji);
                break;
            }
        }
    }
    this->updateFavouriteEmotesAndEmojis();

    if (!subChannel->hasMessages())
    {
        MessageBuilder builder;
        builder->flags.set(MessageFlag::Centered);
        builder->flags.set(MessageFlag::DisableCompactEmotes);
        builder.emplace<TextElement>("no subscription emotes available",
                                     MessageElementFlag::Text,
                                     MessageColor::System);
        subChannel->addMessage(builder.release(), MessageContext::Original);
    }

    this->sectionBar_->setSections(std::move(sections));
    this->sectionBar_->setVisible(!this->sectionBar_->isEmpty());
    showEmoteChannel(*this->subEmotesView_, subChannel);
    showEmoteChannel(*this->globalEmotesView_, globalChannel);
    showEmoteChannel(*this->channelEmotesView_, channelChannel);
}

bool EmotePopup::eventFilter(QObject *object, QEvent *event)
{
    if (object == this->search_ && event->type() == QEvent::KeyPress)
    {
        auto *keyEvent = dynamic_cast<QKeyEvent *>(event);
        if (keyEvent == QKeySequence::DeleteStartOfWord &&
            this->search_->selectionLength() > 0)
        {
            this->search_->backspace();
            return true;
        }
    }
    return false;
}

void EmotePopup::filterTwitchEmotes(std::shared_ptr<Channel> searchChannel,
                                    const QString &searchWord,
                                    const QStringList &tags)
{
    const float imageScale =
        this->scale() * static_cast<float>(this->devicePixelRatio());
    const auto rows = makeEmoteRows(this->width(), this->scale(), imageScale);
    if (this->twitchChannel_)
    {
        auto local = filterEmoteMap(searchWord, tags,
                                    *this->twitchChannel_->localTwitchEmotes());
        if (!local.empty())
        {
            addEmotes(*searchChannel, local,
                      this->twitchChannel_->getName() % u" (Follower)", rows);
        }

        for (const auto &[_id, set] :
             **getApp()->getAccounts()->twitch.getCurrent()->accessEmoteSets())
        {
            auto filtered = filterEmoteMap(searchWord, tags, set.emotes);
            if (!filtered.empty())
            {
                addEmotes(*searchChannel, std::move(filtered), set.title(),
                          rows);
            }
        }
    }
    if (this->kickChannel_)
    {
        auto globalEmotes = filterEmoteMap(
            searchWord, tags, *getApp()->getKickChatServer()->globalEmotes());
        if (!globalEmotes.empty())
        {
            addEmotes(*searchChannel, std::move(globalEmotes), "Kick", rows);
        }
    }

    auto bttvGlobalEmotes =
        filterEmoteMap(searchWord, tags, *getApp()->getBttvEmotes()->emotes());
    auto ffzGlobalEmotes =
        filterEmoteMap(searchWord, tags, *getApp()->getFfzEmotes()->emotes());
    auto seventvGlobalEmotes = filterEmoteMap(
        searchWord, tags, *getApp()->getSeventvEmotes()->globalEmotes());

    if (!bttvGlobalEmotes.empty())
    {
        addEmotes(*searchChannel, bttvGlobalEmotes, "BetterTTV (Global)", rows);
    }
    if (!ffzGlobalEmotes.empty())
    {
        addEmotes(*searchChannel, ffzGlobalEmotes, "FrankerFaceZ (Global)",
                  rows);
    }
    if (!seventvGlobalEmotes.empty())
    {
        addEmotes(*searchChannel, seventvGlobalEmotes, "7TV (Global)", rows);
    }
    if (auto jiltv = Jiltv::instance().globalEmotes())
    {
        auto jiltvGlobalEmotes = filterEmoteMap(searchWord, tags, *jiltv);
        if (!jiltvGlobalEmotes.empty())
        {
            addEmotes(*searchChannel, jiltvGlobalEmotes, "JilTV (Global)",
                      rows);
        }
    }

    if (this->kickChannel_)
    {
        auto seventvChannelEmotes = filterEmoteMap(
            searchWord, tags, *this->kickChannel_->seventvEmotes());

        if (!seventvChannelEmotes.empty())
        {
            addEmotes(*searchChannel, seventvChannelEmotes, "7TV (Channel)",
                      rows);
        }

        const auto personalEmotes =
            getApp()->getSeventvPersonalEmotes()->getEmoteSetsForKickUser(
                getApp()->getAccounts()->kick.current()->userID());
        for (const auto &map : personalEmotes)
        {
            auto seventvPersonalEmotes = filterEmoteMap(searchWord, tags, *map);
            if (!seventvPersonalEmotes.empty())
            {
                addEmotes(*searchChannel, seventvPersonalEmotes,
                          "SevenTV (Personal)", rows);
            }
        }
    }

    if (this->twitchChannel_ == nullptr)
    {
        return;
    }

    if (auto jiltv =
            Jiltv::instance().channelEmotes(this->twitchChannel_->roomId()))
    {
        auto jiltvChannelEmotes = filterEmoteMap(searchWord, tags, *jiltv);
        if (!jiltvChannelEmotes.empty())
        {
            addEmotes(*searchChannel, jiltvChannelEmotes, "JilTV (Channel)",
                      rows);
        }
    }

    auto bttvChannelEmotes =
        filterEmoteMap(searchWord, tags, *this->twitchChannel_->bttvEmotes());
    auto ffzChannelEmotes =
        filterEmoteMap(searchWord, tags, *this->twitchChannel_->ffzEmotes());
    auto seventvChannelEmotes = filterEmoteMap(
        searchWord, tags, *this->twitchChannel_->seventvEmotes());

    if (!bttvChannelEmotes.empty())
    {
        addEmotes(*searchChannel, bttvChannelEmotes, "BetterTTV (Channel)",
                  rows);
    }
    if (!ffzChannelEmotes.empty())
    {
        addEmotes(*searchChannel, ffzChannelEmotes, "FrankerFaceZ (Channel)",
                  rows);
    }
    if (!seventvChannelEmotes.empty())
    {
        addEmotes(*searchChannel, seventvChannelEmotes, "7TV (Channel)", rows);
    }

    if (auto jiltvPersonal = Jiltv::instance().personalEmotes(
            getApp()->getAccounts()->twitch.getCurrent()->getUserName(),
            this->twitchChannel_->getName()))
    {
        auto jiltvPersonalEmotes =
            filterEmoteMap(searchWord, tags, *jiltvPersonal);
        if (!jiltvPersonalEmotes.empty())
        {
            addEmotes(*searchChannel, jiltvPersonalEmotes, "JilTV (Personal)",
                      rows);
        }
    }
    for (const auto &map :
         getApp()->getSeventvPersonalEmotes()->getEmoteSetsForTwitchUser(
             getApp()->getAccounts()->twitch.getCurrent()->getUserId()))
    {
        auto seventvPersonalEmotes = filterEmoteMap(searchWord, tags, *map);
        if (!seventvPersonalEmotes.empty())
        {
            addEmotes(*searchChannel, seventvPersonalEmotes,
                      "SevenTV (Personal)", rows);
        }
    }
    if (auto bttvPersonal = BttvPersonalEmotes::instance().getEmotes(
            getApp()->getAccounts()->twitch.getCurrent()->getUserId()))
    {
        auto bttvPersonalEmotes =
            filterEmoteMap(searchWord, tags, *bttvPersonal);
        if (!bttvPersonalEmotes.empty())
        {
            addEmotes(*searchChannel, bttvPersonalEmotes,
                      "BetterTTV (Personal)", rows);
        }
    }
}

void EmotePopup::filterEmotes(const QString &searchText)
{
    if (searchText.length() == 0)
    {
        this->notebook_->show();
        this->searchView_->hide();

        return;
    }
    const auto searchChannel = makeEmoteChannel();

    auto [searchWord, tags] = getSearchWordAndTags(searchText);

    // true in special channels like /mentions
    if (this->channel_->isTwitchOrKickChannel())
    {
        this->filterTwitchEmotes(searchChannel, searchWord, tags);
    }

    std::vector<EmojiPtr> filteredEmojis{};
    int emojiCount = 0;

    if (tags.empty())
    {
        const auto &emojis = getApp()->getEmotes()->getEmojis()->getEmojis();
        for (const auto &emoji : emojis)
        {
            if (emoji->shortCodes[0].contains(searchWord, Qt::CaseInsensitive))
            {
                filteredEmojis.push_back(emoji);
                emojiCount++;
            }
        }
    }

    if (emojiCount > 0)
    {
        loadEmojis(*searchChannel, filteredEmojis, "Emojis");
    }

    showEmoteChannel(*this->searchView_, searchChannel);
    this->notebook_->hide();
    this->searchView_->show();
}

std::optional<EmotePtr> EmotePopup::findEmote(const EmoteName &name)
{
    if (this->twitchChannel_)
    {
        auto emotesToTry = this->twitchChannel_->localTwitchEmotes();

        auto emote = findEmoteByName(name, *emotesToTry);
        if (emote)
        {
            return emote;
        }

        auto twitchEmotes =
            *getApp()->getAccounts()->twitch.getCurrent()->accessEmoteSets();
        //
        // Check the Emote set for the currently active channel first.
        // If multiple channels share an Emote name, it probably makes sense
        // to use the Emote for the channel that is active - the channel we
        // would send the Emote to. This gives the user a chance to see what
        // Emote would the other chatters see in their own chats.
        //
        auto currentChannelID = this->twitchChannel_->roomId();
        auto currentChannelIt = std::ranges::find_if(
            *twitchEmotes, [currentChannelID](const auto &it) {
                return it.second.owner->id == currentChannelID;
            });
        if (currentChannelIt != twitchEmotes->end())
        {
            const auto &emoteSet = currentChannelIt->second;
            auto emote = findEmoteByName(name, emoteSet.emotes);
            if (emote)
            {
                return emote;
            }
        }

        for (const auto &[setId, emoteSet] : *twitchEmotes)
        {
            auto emote = findEmoteByName(name, emoteSet.emotes);
            if (emote)
            {
                return emote;
            }
        }

        emote = this->twitchChannel_->ffzEmote(name);
        if (emote)
        {
            return emote;
        }

        emote = this->twitchChannel_->bttvEmote(name);
        if (emote)
        {
            return emote;
        }

        emote = this->twitchChannel_->seventvEmote(name);
        if (emote)
        {
            return emote;
        }
    }

    auto emote = getApp()->getFfzEmotes()->emote(name);
    if (emote)
    {
        return emote;
    }

    emote = getApp()->getBttvEmotes()->emote(name);
    if (emote)
    {
        return emote;
    }

    emote = getApp()->getSeventvEmotes()->globalEmote(name);
    if (emote)
    {
        return emote;
    }

    return std::nullopt;
}

void EmotePopup::saveBounds() const
{
    if (isAppAboutToQuit())
    {
        return;
    }

    auto bounds = this->getBounds();
    if (!bounds.isNull())
    {
        getApp()->getWindows()->setEmotePopupBounds(bounds);
    }
}

void EmotePopup::resizeEvent(QResizeEvent *event)
{
    this->saveBounds();
    BasePopup::resizeEvent(event);
    if (this->channel_ && event->size().width() != event->oldSize().width())
    {
        this->resizeTimer_.start();
    }
}

void EmotePopup::moveEvent(QMoveEvent *event)
{
    this->saveBounds();
    BasePopup::moveEvent(event);
}

void EmotePopup::themeChangedEvent()
{
    BasePopup::themeChangedEvent();

    this->setPalette(getTheme()->palette);
}

void EmotePopup::closeEvent(QCloseEvent *event)
{
    this->saveBounds();
    BasePopup::closeEvent(event);
}

}  // namespace chatterino
