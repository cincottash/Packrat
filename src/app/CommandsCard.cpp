#include "CommandsCard.h"

#include "Asks.h"
#include "CommandDialogs.h"
#include "FileIcons.h"
#include "FileViews.h"
#include "FilesChrome.h"
#include "MenuHelp.h"
#include "PageTable.h"
#include "Settings.h"
#include "Themes.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QVBoxLayout>

using core::commands::Command;
using core::commands::Store;

namespace {

constexpr int kInset = 10;                     // the list is wider than what is above and under it: its chosen row reaches out

QFont codeFont(const QFont& from)
{
    static const QString family = [] {
        const QStringList all = QFontDatabase::families();
        for (const QString& f : {QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("DejaVu Sans Mono")})
            if (all.contains(f)) return f;
        return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    }();
    QFont f(family);
    f.setStyleHint(QFont::Monospace);
    f.setPointSizeF(qMax(7.0, (from.pointSizeF() > 0 ? from.pointSizeF() : 10.0) - 1.0));
    return f;
}

class CommandDelegate : public QStyledItemDelegate {
public:
    explicit CommandDelegate(CommandList* list) : QStyledItemDelegate(list), m_list(list) {}

    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const int line = QFontMetrics(o.font).lineSpacing();
        if (CommandList::isHeader(i)) return QSize(120, line + (i.row() ? 18 : 10));
        return QSize(120, line + QFontMetrics(codeFont(o.font)).lineSpacing() + 18);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QListWidgetItem* it = m_list->itemOf(i);
        if (m_list->isSliding(it)) return;                 // its picture is sliding to this place
        const QPalette pal = themes::now() ? themes::palette(*themes::now()) : o.palette;
        const QColor text = pal.color(QPalette::Text), muted = pal.color(QPalette::PlaceholderText);
        const bool header = CommandList::isHeader(i), chosen = o.state & QStyle::State_Selected, over = o.state & QStyle::State_MouseOver;
        const QRect r = o.rect.adjusted(0, header && i.row() ? 8 : 0, 0, 0);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (m_list->isDragged(it)) {                       // the place it lands
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(pal.color(QPalette::Highlight), 2, Qt::DashLine));
            p->drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
            p->restore();
            return;
        }
        if (chosen || (over && !m_list->dragging())) {
            p->setPen(Qt::NoPen);
            p->setBrush(chosen ? fileviews::chosenColor(pal) : fileviews::raised(cardColor(pal), pal));
            p->drawRoundedRect(QRectF(r), 6, 6);
        }
        if (header) paintHeader(p, o, i, r, chosen ? text : muted);
        else paintCommand(p, o, i, r, text, muted, chosen);
        if (chosen && m_list->hasFocus() && m_list->window()->testAttribute(Qt::WA_KeyboardFocusChange)) {
            p->setPen(QPen(pal.color(QPalette::Highlight), 1.5));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6);
        }
        p->restore();
    }

private:
    static QColor cardColor(const QPalette& pal) { return themes::now() ? QColor(themes::now()->c(QStringLiteral("card"))) : pal.color(QPalette::Window); }

    static void paintHeader(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const QRect& r, const QColor& ink)
    {
        const bool folded = i.data(CommandList::FoldedRole).toBool();
        icons::paint(p, folded ? QStringLiteral("right") : QStringLiteral("down"), QRectF(r.left() + 11, r.center().y() - 6.5, 14, 14), ink);
        QFont f(o.font);
        f.setPointSizeF(qMax(7.0, o.font.pointSizeF() - 1.5));
        f.setWeight(QFont::DemiBold);
        f.setLetterSpacing(QFont::PercentageSpacing, 104);
        const QFontMetrics fm(f);
        const QString count = QString::number(i.data(CommandList::CountRole).toInt());
        const QRect room = r.adjusted(36, 0, -12, 0);
        const int counts = fm.horizontalAdvance(count) + 10;
        const QString name = fm.elidedText(i.data(CommandList::FolderRole).toString().toUpper(), Qt::ElideRight, room.width() - counts);
        p->setFont(f);
        p->setPen(ink);
        p->drawText(room, Qt::AlignLeft | Qt::AlignVCenter, name);
        p->drawText(room.adjusted(fm.horizontalAdvance(name) + 10, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, count);
    }

    void paintCommand(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i, const QRect& r, const QColor& text, const QColor& muted, bool chosen) const
    {
        const bool held = !i.data(CommandList::WhyRole).toString().isEmpty();
        const QFontMetrics fm(o.font);
        const QFont code = codeFont(o.font);
        const QFontMetrics cm(code);
        const QRect arrow = m_list->arrowRect(i);
        const bool arrowShown = m_list->arrowShown(i);
        const int top = r.top() + (r.height() - fm.lineSpacing() - cm.lineSpacing() - 1) / 2;
        const int left = r.left() + 13, right = (arrowShown ? arrow.left() - 6 : r.right() - 12);
        const bool asks = i.data(CommandList::AsksRole).toBool();
        const QString plan = i.data(CommandList::PlanRole).toString();
        const int signs = (asks ? 22 : 0) + (plan.isEmpty() ? 0 : 22);
        if (held) p->setOpacity(0.5);
        const QString name = fm.elidedText(i.data(Qt::DisplayRole).toString(), Qt::ElideRight, qMax(20, right - left - signs));
        p->setFont(o.font);
        p->setPen(text);
        const QRect line(left, top, right - left, fm.lineSpacing());
        p->drawText(line, Qt::AlignLeft | Qt::AlignVCenter, name);
        double x = left + fm.horizontalAdvance(name) + 8;
        const double y = line.center().y() - 7;
        QColor under = chosen ? text : muted;
        if (chosen) under.setAlphaF(0.78f);
        if (asks) {
            // (on a chosen row of a light theme the amber would hardly be seen: the words' darker one there)
            icons::paint(p, QStringLiteral("shield"), QRectF(x, y, 16, 16), chosen ? QColor(theme().c(QStringLiteral("warn"))) : themes::mark(theme(), QStringLiteral("warn")));
            x += 22;
        }
        if (!plan.isEmpty()) {
            if (plan == QLatin1String("off")) p->setOpacity(0.5);
            icons::paint(p, QStringLiteral("clock"), QRectF(x, y, 16, 16), plan == QLatin1String("warn") ? themes::mark(theme(), QStringLiteral("err")) : under);
            p->setOpacity(held ? 0.5 : 1);
        }
        p->setFont(code);
        p->setPen(under);
        p->drawText(QRect(left, line.bottom() + 2, right - left, cm.lineSpacing()), Qt::AlignLeft | Qt::AlignVCenter,
                    cm.elidedText(i.data(CommandList::LineRole).toString(), Qt::ElideRight, right - left));
        if (!arrowShown) return;
        const bool on = m_list->overArrow(i) && !held;
        if (on) {
            QColor back = text;
            back.setAlphaF(0.12f);
            p->setPen(Qt::NoPen);
            p->setBrush(back);
            p->drawRoundedRect(arrow, 6, 6);
        }
        icons::paint(p, QStringLiteral("play"), QRectF(arrow.center().x() - 7.5, arrow.center().y() - 7.5, 16, 16), text);
    }
    static themes::Theme theme() { return themes::now() ? *themes::now() : themes::forChoice(QStringLiteral("dark")); }

    CommandList* m_list;
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The list

CommandList::CommandList(QWidget* parent) : SlidingList(parent)
{
    setObjectName(QStringLiteral("savedCommands"));
    setItemDelegate(new CommandDelegate(this));
    setMouseTracking(true);
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setAccessibleName(QStringLiteral("Saved Commands"));
}

QRect CommandList::arrowRect(const QModelIndex& i) const
{
    const QRect r = visualRect(i);
    return QRect(r.right() - 37, r.center().y() - 14, 30, 30);
}

bool CommandList::arrowShown(const QModelIndex& i) const
{
    if (!i.isValid() || isHeader(i) || dragging()) return false;
    return i == currentIndex() || visualRect(i).contains(viewport()->mapFromGlobal(QCursor::pos()));
}

bool CommandList::overArrow(const QModelIndex& i) const
{
    return viewport()->underMouse() && arrowRect(i).contains(viewport()->mapFromGlobal(QCursor::pos()));
}

void CommandList::mousePressEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    if (e->button() == Qt::LeftButton && i.isValid() && !isHeader(i) && arrowRect(i).contains(e->position().toPoint())) {
        setCurrentIndex(i);
        m_pressed = i;
        return;
    }
    m_pressed = QPersistentModelIndex();
    SlidingList::mousePressEvent(e);
}

void CommandList::mouseMoveEvent(QMouseEvent* e)
{
    if (m_pressed.isValid()) return;                          // a slip of the hand on the arrow drags nothing
    SlidingList::mouseMoveEvent(e);
    if (!dragging()) {
        const QModelIndex i = indexAt(e->position().toPoint());
        const bool hand = i.isValid() && (isHeader(i) || arrowRect(i).contains(e->position().toPoint()));
        viewport()->setCursor(hand ? Qt::PointingHandCursor : Qt::ArrowCursor);
        viewport()->update();
    }
}

void CommandList::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_pressed.isValid()) {
        const QModelIndex i = m_pressed;
        m_pressed = QPersistentModelIndex();
        if (e->button() == Qt::LeftButton && arrowRect(i).contains(e->position().toPoint())) emit arrowClicked(i.data(IdRole).toString());
        return;
    }
    SlidingList::mouseReleaseEvent(e);
}

void CommandList::mouseDoubleClickEvent(QMouseEvent* e)
{
    const QModelIndex i = indexAt(e->position().toPoint());
    if (i.isValid() && !isHeader(i) && arrowRect(i).contains(e->position().toPoint())) return;   // the first click ran it: not twice
    SlidingList::mouseDoubleClickEvent(e);
}

bool CommandList::viewportEvent(QEvent* e)
{
    if (e->type() == QEvent::ToolTip) {
        const auto* h = static_cast<QHelpEvent*>(e);
        const QModelIndex i = indexAt(h->pos());
        if (i.isValid() && !isHeader(i) && arrowRect(i).contains(h->pos()) && i.data(WhyRole).toString().isEmpty()) {
            const bool blanks = !core::commands::blanks(i.data(LineRole).toString()).isEmpty();
            QToolTip::showText(h->globalPos(), blanks ? QStringLiteral("Asks for its values, then types it in or runs it.")
                                               : i.data(AsksRole).toBool() ? QStringLiteral("Types it into the session. It runs when Enter is pressed.")
                                                                           : QStringLiteral("Runs it in the session."), viewport(), arrowRect(i));
            return true;
        }
    }
    if (e->type() == QEvent::Leave) viewport()->update();
    return SlidingList::viewportEvent(e);
}

// A folder in the hand: its own commands go with it, so they aren't seen while it is dragged.
void CommandList::dragStarts(QListWidgetItem* it)
{
    if (!it->data(IdRole).toString().isEmpty()) return;
    for (int r = row(it) + 1; r < count() && !item(r)->data(IdRole).toString().isEmpty(); ++r) item(r)->setHidden(true);
    executeDelayedItemsLayout();
}

void CommandList::dragEnds() { emit dragOver(); }

// ---------------------------------------------------------------------------------------------------------------
// The card

CommandsCard::CommandsCard(Settings& s, QWidget* parent) : QWidget(parent), m_s(s)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    const auto inset = [v](QLayout* l) {
        l->setContentsMargins(kInset, 0, kInset, 0);
        v->addLayout(l);
    };
    auto* top = new QHBoxLayout;
    m_search = new SearchBox;
    m_search->setPlaceholderText(QStringLiteral("Search"));
    m_search->setAccessibleName(QStringLiteral("Search Saved Commands"));
    m_search->installEventFilter(this);
    top->addWidget(m_search);
    inset(top);
    m_list = new CommandList;
    m_list->installEventFilter(this);
    m_list->setMinimumHeight(140);
    v->addWidget(m_list, 1);
    m_empty = new pagetable::EmptyText(m_list);

    auto* legend = new QHBoxLayout;
    legend->setSpacing(6);
    struct Sign : QLabel {                                    // in the theme's color, also after another one was chosen
        QString icon;
        explicit Sign(const QString& i) : icon(i) { setFixedSize(16, 16); }
        void paintEvent(QPaintEvent*) override
        {
            QPainter p(this);
            icons::paint(&p, icon, QRectF(rect()), icon == QLatin1String("shield") && themes::now() ? themes::mark(*themes::now(), QStringLiteral("warn")) : palette().color(QPalette::PlaceholderText));
        }
    };
    const auto explain = [legend](const QString& icon, const QString& text, const QString& tip) {
        auto* sign = new Sign(icon);
        auto* words = new QLabel(text);
        words->setObjectName(QStringLiteral("muted"));
        sign->setToolTip(tip);
        words->setToolTip(tip);
        legend->addWidget(sign);
        legend->addWidget(words);
    };
    explain(QStringLiteral("shield"), QStringLiteral("Asks first"), QStringLiteral("It changes something: it is only typed into the session, and runs when Enter is pressed."));
    legend->addSpacing(12);
    explain(QStringLiteral("clock"), QStringLiteral("On a schedule"), QStringLiteral("The server runs it automatically, also while this PC is off."));
    legend->addStretch(1);
    inset(legend);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto* add = m_add = new QPushButton(QStringLiteral("New…"));
    add->setObjectName(QStringLiteral("newCommand"));
    add->setToolTip(QStringLiteral("Saves a command to run again later."));
    auto* folder = new QPushButton(QStringLiteral("New Folder…"));
    folder->setToolTip(QStringLiteral("A folder keeps commands together. Drag them into it."));
    buttons->addWidget(add);
    buttons->addWidget(folder);
    buttons->addStretch(1);
    inset(buttons);

    connect(add, &QPushButton::clicked, this, &CommandsCard::newCommand);
    connect(folder, &QPushButton::clicked, this, &CommandsCard::newFolder);
    connect(m_search, &QLineEdit::textChanged, this, &CommandsCard::refresh);
    connect(m_list, &CommandList::arrowClicked, this, &CommandsCard::runWanted);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        const QString id = it->data(CommandList::IdRole).toString();
        if (!id.isEmpty()) emit runWanted(id);
    });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* it) {
        if (it->data(CommandList::IdRole).toString().isEmpty() && m_search->text().trimmed().isEmpty())
            setFolded(it->data(CommandList::FolderRole).toString(), !it->data(CommandList::FoldedRole).toBool());
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const QModelIndex i = m_list->indexAt(at);
        if (i.isValid()) m_list->setCurrentIndex(i);
        QMenu* m = menuFor(i);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(m_list->viewport()->mapToGlobal(at));
    });
    connect(m_list, &SlidingList::moved, this, [this](int, int to) { dropped(to); });
    connect(m_list, &CommandList::dragOver, this, &CommandsCard::refresh);
    refresh();
}

void CommandsCard::applyLook()
{
    m_add->setIcon(icons::icon(QStringLiteral("plus"), (themes::now() ? themes::palette(*themes::now()) : palette()).color(QPalette::ButtonText), 18));
    m_list->viewport()->update();
}

Store& CommandsCard::store() const { return m_s.savedCommands; }

void CommandsCard::setSigns(const QHash<QString, Sign>& signs)
{
    if (m_signs == signs) return;
    m_signs = signs;
    refresh();
}

void CommandsCard::setHeld(const QString& why)
{
    if (m_held == why) return;
    m_held = why;
    refresh();
}

void CommandsCard::refresh()
{
    if (m_list->dragging()) return;                           // (dragOver comes)
    const QStringList words = m_search->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto found = [&words](const Command& c) {
        const QString all = c.name + QLatin1Char('\n') + c.line + QLatin1Char('\n') + c.folder;
        return std::all_of(words.cbegin(), words.cend(), [&all](const QString& w) { return all.contains(w, Qt::CaseInsensitive); });
    };
    const QListWidgetItem* now = m_list->currentItem();
    const QString id = now ? now->data(CommandList::IdRole).toString() : QString(), folder = now ? now->data(CommandList::FolderRole).toString() : QString();
    const int scrolled = m_list->verticalScrollBar()->value();
    const QSignalBlocker quiet(m_list);
    m_list->setUpdatesEnabled(false);
    m_list->clear();
    QListWidgetItem* choose = nullptr;
    int shown = 0;
    const auto addCommands = [&](const QString& in, bool folded) {
        for (const Command& c : store().in(in)) {
            if (!found(c)) continue;
            ++shown;
            if (folded) continue;
            auto* it = new QListWidgetItem(c.name);
            it->setData(CommandList::IdRole, c.id);
            it->setData(CommandList::FolderRole, c.folder);
            it->setData(CommandList::LineRole, c.line);
            it->setData(CommandList::AsksRole, c.asks);
            const Sign sign = m_signs.value(c.id);
            if (c.plan) it->setData(CommandList::PlanRole, sign.tone.isEmpty() ? c.plan->on ? QStringLiteral("on") : QStringLiteral("off") : sign.tone);
            const QString why = c.asks ? m_held : QString();
            it->setData(CommandList::WhyRole, why);
            QStringList tip{c.line};
            if (!why.isEmpty()) tip << why;
            else if (c.asks) tip << QStringLiteral("Asks first: it is typed into the session and runs when Enter is pressed.");
            if (c.plan && !sign.tip.isEmpty()) tip << sign.tip;
            it->setToolTip(tip.join(QLatin1Char('\n')));
            it->setData(Qt::AccessibleDescriptionRole, tip.join(QLatin1Char(' ')));
            m_list->addItem(it);
            if (c.id == id) choose = it;
        }
    };
    addCommands(QString(), false);
    for (const QString& f : std::as_const(store().folders)) {
        const QList<Command> in = store().in(f);
        const int hits = int(std::count_if(in.cbegin(), in.cend(), found));
        if (!words.isEmpty() && !hits) continue;
        const bool folded = words.isEmpty() && store().folded.contains(f);
        auto* it = new QListWidgetItem(f);
        it->setData(CommandList::FolderRole, f);
        it->setData(CommandList::CountRole, hits);
        it->setData(CommandList::FoldedRole, folded);
        it->setToolTip(folded ? QStringLiteral("Click to open this folder.") : QStringLiteral("Click to fold this folder."));
        m_list->addItem(it);
        if (id.isEmpty() && f == folder && now) choose = it;
        addCommands(f, folded);
    }
    if (choose && !words.isEmpty() && choose->data(CommandList::IdRole).toString().isEmpty()) choose = nullptr;
    if (choose) m_list->setCurrentItem(choose);
    else if (!words.isEmpty())                                // Enter in the search field is about the first one found
        for (int r = 0; r < m_list->count(); ++r)
            if (!m_list->item(r)->data(CommandList::IdRole).toString().isEmpty()) {
                m_list->setCurrentRow(r);
                break;
            }
    m_list->setReorderEnabled(words.isEmpty());
    m_list->setUpdatesEnabled(true);
    m_list->verticalScrollBar()->setValue(scrolled);
    m_empty->show(words.isEmpty() ? QStringLiteral("No Saved Commands\nNew… keeps a command here, to run it again with one click.")
                                  : QStringLiteral("Nothing Found\nNo saved command has these words."), words.isEmpty() ? m_list->count() == 0 : shown == 0);
}

QString CommandsCard::chosen() const { return m_list->currentItem() ? m_list->currentItem()->data(CommandList::IdRole).toString() : QString(); }

void CommandsCard::choose(const QString& id)
{
    const Command* c = store().find(id);
    if (!c) return;
    if (store().folded.contains(c->folder)) setFolded(c->folder, false);
    for (int r = 0; r < m_list->count(); ++r)
        if (m_list->item(r)->data(CommandList::IdRole).toString() == id) m_list->setCurrentRow(r);
}

QString CommandsCard::folderNow() const { return m_list->currentItem() ? m_list->currentItem()->data(CommandList::FolderRole).toString() : QString(); }

// Let go at this row: its folder is the nearest one above it.
void CommandsCard::dropped(int to)
{
    const auto data = [this](int r, int role) { return r >= 0 && r < m_list->count() ? m_list->item(r)->data(role).toString() : QString(); };
    const QString id = data(to, CommandList::IdRole), folder = data(to, CommandList::FolderRole);
    if (id.isEmpty()) {
        QString before;
        for (int r = to + 1; r < m_list->count() && before.isEmpty(); ++r)
            if (data(r, CommandList::IdRole).isEmpty()) before = data(r, CommandList::FolderRole);
        store().moveFolder(folder, before);
    } else {
        QString in;
        for (int r = to - 1; r >= 0 && in.isEmpty(); --r)
            if (data(r, CommandList::IdRole).isEmpty()) in = data(r, CommandList::FolderRole);
        store().move(id, in, data(to + 1, CommandList::IdRole));
        store().folded.removeAll(in);                         // what was put there is seen
        m_list->item(to)->setData(CommandList::FolderRole, in);
    }
    emit changed();
}

void CommandsCard::setFolded(const QString& folder, bool on)
{
    store().folded.removeAll(folder);
    if (on) store().folded << folder;
    refresh();
    emit changed();
}

bool CommandsCard::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() != QEvent::KeyPress) return QWidget::eventFilter(o, e);
    const auto* k = static_cast<QKeyEvent*>(e);
    const bool enter = k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter;
    const QString id = chosen();
    if (o == m_search) {
        if (enter) {
            if (!id.isEmpty() && !m_search->text().trimmed().isEmpty()) emit runWanted(id);
            return true;
        }
        if (k->key() == Qt::Key_Down && m_list->count()) {
            m_list->setFocus(Qt::OtherFocusReason);
            if (!m_list->currentItem()) m_list->setCurrentRow(0);
            return true;
        }
        if (k->key() == Qt::Key_Escape && !m_search->text().isEmpty()) return m_search->clear(), true;
        return QWidget::eventFilter(o, e);
    }
    if (o != m_list || m_list->dragging() || !m_list->currentItem()) return QWidget::eventFilter(o, e);
    const QString folder = folderNow();
    if (id.isEmpty()) {
        const bool folded = m_list->currentItem()->data(CommandList::FoldedRole).toBool();
        if (enter || (k->key() == Qt::Key_Left && !folded) || (k->key() == Qt::Key_Right && folded)) return setFolded(folder, !folded), true;
        if (k->key() == Qt::Key_F2) return renameFolder(folder), true;
        if (k->key() == Qt::Key_Delete) return removeFolder(folder), true;
        return QWidget::eventFilter(o, e);
    }
    if (enter) return emit runWanted(id), true;
    if (k->key() == Qt::Key_F2) return edit(id), true;
    if (k->key() == Qt::Key_Delete) return remove(id), true;
    if (k->matches(QKeySequence::Copy)) {
        if (const Command* c = store().find(id)) QApplication::clipboard()->setText(c->line);
        emit said(QStringLiteral("Copied the command."), QStringLiteral("ok"), {}, {});
        return true;
    }
    return QWidget::eventFilter(o, e);
}

QMenu* CommandsCard::menuFor(const QModelIndex& i)
{
    auto* m = new PopMenu(this);
    const QString id = i.data(CommandList::IdRole).toString(), folder = i.data(CommandList::FolderRole).toString();
    const Command* c = store().find(id);
    if (c) {
        const bool blanks = !core::commands::blanks(c->line).isEmpty();
        QAction* run = m->add(QStringLiteral("play"), blanks ? QStringLiteral("Run…") : QStringLiteral("Run"), [this, id] { emit runWanted(id); }, QKeySequence(Qt::Key_Return));
        QAction* type = m->add(QStringLiteral("console"), blanks ? QStringLiteral("Only Type It…") : QStringLiteral("Only Type It"), [this, id] { emit typeWanted(id); });
        if (c->asks && !blanks) m->removeAction(run);         // the same as the other one
        const QString why = c->asks ? m_held : QString();
        menus::setAvailable(run, why.isEmpty(), why);
        menus::setAvailable(type, why.isEmpty(), why);
        m->addSeparator();
        m->add(QStringLiteral("rename"), QStringLiteral("Edit…"), [this, id] { edit(id); }, QKeySequence(Qt::Key_F2));
        m->add(QStringLiteral("copy"), QStringLiteral("Copy Command"), [this, line = c->line] {
            QApplication::clipboard()->setText(line);
            emit said(QStringLiteral("Copied the command."), QStringLiteral("ok"), {}, {});
        }, QKeySequence(QKeySequence::Copy));
        m->add(QStringLiteral("plus"), QStringLiteral("Duplicate…"), [this, id] {
            const Command* one = store().find(id);
            if (!one) return;
            Command copy = *one;
            copy.id = core::commands::newId();
            copy.plan.reset();
            openEditor(copy, true);
        });
        PopMenu* to = m->sub(QStringLiteral("Move to Folder"), QStringLiteral("folder"));
        const auto moveTo = [this, id](const QString& f) {
            store().move(id, f, {});
            store().folded.removeAll(f);
            refresh();
            emit changed();
        };
        for (const QString& f : std::as_const(store().folders)) {
            QAction* a = to->add(QStringLiteral("folder"), PopMenu::plain(f), [moveTo, f] { moveTo(f); });
            menus::setAvailable(a, f != c->folder, QStringLiteral("It is in this folder."));
        }
        if (!store().folders.isEmpty()) to->addSeparator();
        menus::setAvailable(to->add({}, QStringLiteral("No Folder"), [moveTo] { moveTo({}); }), !c->folder.isEmpty(), QStringLiteral("It is in no folder."));
        m->addSeparator();
        m->add(QStringLiteral("clock"), QStringLiteral("On a Schedule…"), [this, id] { emit scheduleWanted(id); });
        if (c->plan) {
            const bool on = c->plan->on;
            m->add({}, on ? QStringLiteral("Turn Schedule Off") : QStringLiteral("Turn Schedule On…"), [this, id, on] { emit switchWanted(id, !on); });
            m->add(QStringLiteral("list"), QStringLiteral("Show Output…"), [this, id] { emit outputWanted(id); });
        }
        m->addSeparator();
        m->add(QStringLiteral("trash"), QStringLiteral("Remove…"), [this, id] { remove(id); }, QKeySequence(Qt::Key_Delete), true);
        return m;
    }
    if (i.isValid() && !folder.isEmpty()) {
        m->add(QStringLiteral("rename"), QStringLiteral("Rename Folder…"), [this, folder] { renameFolder(folder); }, QKeySequence(Qt::Key_F2));
        m->add(QStringLiteral("trash"), QStringLiteral("Remove Folder…"), [this, folder] { removeFolder(folder); }, QKeySequence(Qt::Key_Delete), true);
        m->addSeparator();
    }
    m->add(QStringLiteral("plus"), QStringLiteral("New Command…"), [this] { newCommand(); });
    m->add(QStringLiteral("folder"), QStringLiteral("New Folder…"), [this] { newFolder(); });
    m->addSeparator();
    QAction* back = m->add({}, QStringLiteral("Bring Back Packrat's Commands"), [this] { bringBack(); });
    menus::setAvailable(back, core::commands::missingStarters(store()) > 0, QStringLiteral("All of them are here."));
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Changing the list

void CommandsCard::openEditor(const Command& c, bool isNew)
{
    commanddialogs::edit(this, c, isNew, store().folders, [this, isNew](const Command& now) {
        Command* was = store().find(now.id);
        if (!isNew && !was) return;                           // removed meanwhile
        if (isNew) {
            store().commands << now;
        } else {
            const bool moved = was->folder != now.folder, other = was->line != now.line || was->name != now.name;
            const std::optional<core::commands::Plan> plan = was->plan;
            *was = now;
            was->plan = plan;                                 // (the schedule's window may have changed it meanwhile)
            if (moved) store().move(now.id, now.folder, {});
            if (other) emit edited(now.id);
        }
        m_search->clear();
        refresh();
        choose(now.id);
        emit changed();
    });
}

void CommandsCard::newCommand()
{
    Command c;
    c.id = core::commands::newId();
    c.folder = folderNow();
    openEditor(c, true);
}

void CommandsCard::edit(const QString& id)
{
    if (const Command* c = store().find(id)) openEditor(*c, false);
}

void CommandsCard::newFolder()
{
    const auto name = asks::name(this, {QStringLiteral("New Folder"), QStringLiteral("Name"), {}, QStringLiteral("Add"), QStringLiteral("Drag commands into it, to keep them together."), false, true,
                                        [this](const QString& n) { return store().folders.contains(n.trimmed(), Qt::CaseInsensitive) ? QStringLiteral("There is a folder with this name.") : QString(); }});
    if (!name || name->trimmed().isEmpty()) return;
    store().folders << name->trimmed();
    m_search->clear();
    refresh();
    m_list->scrollToBottom();
    emit changed();
}

void CommandsCard::renameFolder(const QString& folder)
{
    const auto name = asks::name(this, {QStringLiteral("Rename Folder"), QStringLiteral("New Name"), folder, QStringLiteral("Rename"), {}, false, true, [this, folder](const QString& n) {
                                            const QString t = n.trimmed();
                                            return t.compare(folder, Qt::CaseInsensitive) != 0 && store().folders.contains(t, Qt::CaseInsensitive) ? QStringLiteral("There is a folder with this name.") : QString();
                                        }});
    if (!name || name->trimmed().isEmpty()) return;
    store().renameFolder(folder, name->trimmed());
    if (QListWidgetItem* it = m_list->currentItem()) it->setData(CommandList::FolderRole, name->trimmed());
    refresh();
    emit changed();
}

void CommandsCard::removeFolder(const QString& folder)
{
    const int in = int(store().in(folder).size());
    if (in && !asks::sure(this, {QStringLiteral("Remove the folder “%1”?").arg(folder), in == 1 ? QStringLiteral("Its command stays, in no folder.") : QStringLiteral("Its %1 commands stay, in no folder.").arg(in),
                                 QStringLiteral("Remove Folder"), false, QStringLiteral("Remove Folder")}))
        return;
    const Store was = store();
    store().removeFolder(folder);
    refresh();
    emit changed();
    emit said(QStringLiteral("Removed the folder “%1”.").arg(folder), QStringLiteral("ok"), QStringLiteral("Undo"), [self = QPointer<CommandsCard>(this), was, folder] {
        if (!self || self->store().folders.contains(folder)) return;
        self->store().folders.insert(qMin(was.folders.indexOf(folder), self->store().folders.size()), folder);
        for (Command& c : self->store().commands)
            if (const Command* old = was.find(c.id); old && old->folder == folder && c.folder.isEmpty()) c.folder = folder;
        self->refresh();
        emit self->changed();
    });
}

void CommandsCard::remove(const QString& id)
{
    const Command* c = store().find(id);
    if (!c) return;
    if (c->plan) return emit removeWanted(id);                // its lines on the server go first
    if (asks::sure(this, {QStringLiteral("Remove “%1”?").arg(c->name), QStringLiteral("It goes from this list. Nothing on a server changes."), QStringLiteral("Remove"), false, QStringLiteral("Remove Command")}))
        take(id);
}

void CommandsCard::take(const QString& id)
{
    int at = -1;
    for (int i = 0; i < store().commands.size(); ++i)
        if (store().commands.at(i).id == id) at = i;
    if (at < 0) return;
    const Command was = store().commands.takeAt(at);
    refresh();
    emit changed();
    emit said(QStringLiteral("Removed “%1”.").arg(was.name), QStringLiteral("ok"), QStringLiteral("Undo"), [self = QPointer<CommandsCard>(this), was, at] {
        if (!self || self->store().find(was.id)) return;
        Command back = was;
        if (!self->store().folders.contains(back.folder)) back.folder.clear();
        self->store().commands.insert(qMin(at, int(self->store().commands.size())), back);
        self->refresh();
        self->choose(back.id);
        emit self->changed();
    });
}

void CommandsCard::bringBack()
{
    const int n = core::commands::missingStarters(store());
    if (!n) return;
    QStringList media;
    for (const core::SshProfile& p : std::as_const(m_s.servers))
        if (media.isEmpty() || p.name == m_s.currentServer) media = p.mediaPaths();
    core::commands::bringBack(&store(), media);
    m_search->clear();
    refresh();
    emit changed();
    emit said(n == 1 ? QStringLiteral("Brought back 1 command.") : QStringLiteral("Brought back %1 commands.").arg(n), QStringLiteral("ok"), {}, {});
}
