#include "AutoTab.h"

#include "Asks.h"
#include "AutoLibrary.h"
#include "AutoParts.h"
#include "CardBoard.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "PageTable.h"
#include "PathCombo.h"
#include "Settings.h"
#include "StagingPage.h"
#include "SteadyText.h"
#include "Themes.h"
#include "core/Format.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace ad = core::autodl;
using core::fmt::countOf;

namespace {

const QString kFeeds = QStringLiteral("FEEDS"), kRules = QStringLiteral("RULES"), kRule = QStringLiteral("RULE"), kTried = QStringLiteral("TRIED ON THE FEEDS");
const QString kOther = QStringLiteral("\n");                 // the entry of a drop-down that asks for another one

QIcon plus()
{
    const themes::Theme* t = themes::now();
    return icons::icon(QStringLiteral("plus"), t ? QColor(t->c(QStringLiteral("text"))) : QColor(Qt::gray));
}
bool isOpen(const QComboBox* b) { return b->view()->isVisible(); }   // its list is looked at: it isn't filled anew under the pointer

QString everyText(int minutes)
{
    if (minutes <= 0) return QStringLiteral("By Hand");
    if (minutes == 24 * 60) return QStringLiteral("Every Day");
    if (minutes == 60) return QStringLiteral("Every Hour");
    return minutes % 60 ? QStringLiteral("Every %1 Minutes").arg(minutes) : QStringLiteral("Every %1 Hours").arg(minutes / 60);
}
void choose(QComboBox* b, const QVariant& data)
{
    const QSignalBlocker quiet(b);
    b->setCurrentIndex(qMax(0, b->findData(data)));
}
QLabel* label(const QString& text, QWidget* of)
{
    auto* l = new QLabel(text);
    l->setBuddy(of);
    return l;
}

}  // namespace

AutoTab::AutoTab(Settings& s, AutoDownloads* a, QWidget* parent) : QWidget(parent), m_s(s), m_a(a), m_board(new CardBoard(s, QStringLiteral("auto")))
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* around = new QWidget;
    auto* av = new QVBoxLayout(around);
    av->setContentsMargins(12, 12, 12, 12);
    av->addWidget(m_board);
    v->addWidget(around, 1);
    buildFeeds();
    buildRules();
    buildRule();
    buildTried();
    m_board->finish({kTried, kRules});
    v->addWidget(buildBottom());
    connect(m_board, &CardBoard::changed, this, &AutoTab::changed);
    m_rule = m_s.autoRule;
    m_minute.setInterval(30000);
    connect(&m_minute, &QTimer::timeout, this, [this] {
        if (!isVisible()) return;
        fillFeeds();
        tryRule();
    });
    m_minute.start();
    connect(m_a, &AutoDownloads::changed, this, &AutoTab::refresh);
    connect(m_a, &AutoDownloads::byHandDone, this, [this](const QString& title, bool ok, const QString& said) {
        if (!ok) emit failed(QStringLiteral("%1 wasn't added. %2").arg(title, said));
        else emit told(said.isEmpty() ? QStringLiteral("%1 is being downloaded.").arg(title) : QStringLiteral("%1: %2").arg(title, said), QStringLiteral("ok"), {}, {});
    });
    applyLook();
    refresh();
}

const ad::Rule* AutoTab::rule() const { return m_a->book().rule(m_rule); }

// ---------------------------------------------------------------------------------------------------------------
// The cards

void AutoTab::buildFeeds()
{
    QVBoxLayout* b = nullptr;
    m_board->add(CardBoard::Left, kFeeds, &b);
    m_feeds = new LineList(44);
    m_feeds->setAccessibleName(QStringLiteral("Feeds"));
    m_feeds->setRoom(3, 6);
    m_noFeeds = new pagetable::EmptyText(m_feeds);
    b->addWidget(m_feeds, 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_every = new QComboBox;
    for (const int n : {15, 30, 60, 120, 360, 720, 1440, 0}) m_every->addItem(everyText(n), n);
    m_every->setToolTip(QStringLiteral("How often the feeds are looked at while Packrat runs. One that doesn't answer is asked less often.\nBy Hand: only with Look Now in a feed's menu."));
    m_every->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_every->setMinimumContentsLength(9);
    m_every->setMinimumWidth(m_every->fontMetrics().horizontalAdvance(everyText(30)) + 42);
    m_every->setMaximumWidth(210);
    auto* add = new QPushButton(QStringLiteral("Add Feed…"));
    add->setObjectName(QStringLiteral("addFeed"));
    m_addFeed = add;
    add->setToolTip(QStringLiteral("Adds an RSS or Atom feed with torrents. What is in it is shown first."));
    row->addWidget(add);                                    // (as under RULES: the button, then how often)
    row->addStretch(0);
    row->addWidget(m_every, 1);
    b->addLayout(row);
    connect(add, &QPushButton::clicked, this, &AutoTab::addFeed);
    connect(m_every, &QComboBox::activated, this, [this] { m_a->setMinutes(m_every->currentData().toInt()); });
    connect(m_feeds, &LineList::menuWanted, this, &AutoTab::feedMenu);
    connect(m_feeds, &LineList::opened, this, [this](const QString& id) { m_a->lookAt(id); });
}

void AutoTab::buildRules()
{
    QVBoxLayout* b = nullptr;
    m_board->add(CardBoard::Left, kRules, &b);
    m_rules = new LineList(48);
    m_rules->setAccessibleName(QStringLiteral("Rules"));
    m_rules->setRoom(3, 8);
    m_noRules = new pagetable::EmptyText(m_rules);
    b->addWidget(m_rules, 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* add = new QPushButton(QStringLiteral("New Rule…"));
    add->setObjectName(QStringLiteral("newRule"));
    add->setToolTip(QStringLiteral("A new rule is off: it can be tried on the feeds first."));
    m_perDay = new QComboBox;
    for (const char* p : {"n1", "n3", "n5", "n10", "n20", "n50", "g10", "g25", "g50", "g100", "g250"}) m_perDay->addItem(ad::perDayText(QString::fromLatin1(p)), QString::fromLatin1(p));
    m_perDay->insertSeparator(6);
    m_perDay->setToolTip(QStringLiteral("How much all rules together may download in a day. What is more waits for the next day.\nNothing comes either while the drive is nearly full."));
    m_perDay->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_perDay->setMinimumContentsLength(9);
    m_perDay->setMaximumWidth(210);
    row->addWidget(add);
    // Its drop-down begins where the one under FEEDS does.
    const int wide = add->fontMetrics().horizontalAdvance(m_addFeed->text()) + 60;
    for (QPushButton* b2 : {m_addFeed, add}) b2->setMinimumWidth(wide);
    row->addStretch(0);
    row->addWidget(m_perDay, 1);
    b->addLayout(row);
    connect(add, &QPushButton::clicked, this, [this] { newRule(); });
    connect(m_perDay, &QComboBox::activated, this, [this] { m_a->setPerDay(m_perDay->currentData().toString()); });
    connect(m_rules, &LineList::picked, this, &AutoTab::showRule);
    connect(m_rules, &LineList::menuWanted, this, &AutoTab::ruleMenu);
    connect(m_rules, &LineList::ticked, this, [this](const QString& id, bool on) {
        if (on) turnOn(id);
        else m_a->turnOff(id);
    });
}

void AutoTab::buildRule()
{
    QVBoxLayout* b = nullptr;
    m_board->add(CardBoard::Right, kRule, &b);
    m_name = new QLineEdit;
    m_name->setMaxLength(80);
    m_look = new QLineEdit;
    m_look->setToolTip(QStringLiteral("Words that are all in the entry's name, in any order. Capitals, dots and accents don't matter.\nA comma means: one or the other. \"keaton, chaplin\" finds both."));
    m_look->setPlaceholderText(QStringLiteral("Words of the Name"));
    m_without = new QLineEdit;
    m_without->setToolTip(QStringLiteral("An entry with one of these in its name isn't taken. A comma stands between them: \"dubbed, cam, sample\"."));
    m_quality = new QComboBox;
    m_quality->setToolTip(QStringLiteral("Of several versions the first quality comes, once.\nRepacks First: a mended release (REPACK, PROPER) goes before the others."));
    m_episodes = new QComboBox;
    m_episodes->setToolTip(QStringLiteral("Only New Ones: from this episode on.\nOnly Missing Ones: gaps in the seasons that are in the library. A season that isn't there at all is no gap: Only New Ones has it."));
    m_size = new QComboBox;
    m_size->setToolTip(QStringLiteral("What is larger isn't taken, and what doesn't say its size neither. The size in the torrent itself counts, too."));
    m_from = new QComboBox;
    m_from->setToolTip(QStringLiteral("Which feeds the rule looks at."));
    m_saveTo = new PathCombo(12);
    for (QComboBox* c : {m_quality, m_episodes, m_size, m_from}) {
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        c->setMinimumContentsLength(14);
    }
    QList<QLabel*> labels;
    const auto half = [&](const QList<QPair<QString, QWidget*>>& rows) {
        auto* w = new QWidget;
        auto* g = new QGridLayout(w);
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(12);
        g->setVerticalSpacing(8);
        g->setColumnStretch(1, 1);
        for (int i = 0; i < rows.size(); ++i) {
            labels << label(rows.at(i).first, rows.at(i).second);
            rows.at(i).second->setMinimumWidth(126);
            if (auto* box = qobject_cast<QComboBox*>(rows.at(i).second)) box->setMaxVisibleItems(16);       // (Any Size and the largest one at the same time)
            g->addWidget(labels.last(), i, 0);
            g->addWidget(rows.at(i).second, i, 1);
        }
        g->setRowStretch(int(rows.size()), 1);
        return w;
    };
    QWidget* first = half({{QStringLiteral("Name"), m_name}, {QStringLiteral("Look For"), m_look}, {QStringLiteral("Not With"), m_without}, {QStringLiteral("Quality"), m_quality}});
    QWidget* second = half({{QStringLiteral("Episodes"), m_episodes}, {QStringLiteral("Size"), m_size}, {QStringLiteral("Feeds"), m_from}, {QStringLiteral("Save To"), m_saveTo}});
    int wide = 0;                                            // one column for all of them, also when the halves are one below the other
    for (const QLabel* l : std::as_const(labels)) wide = qMax(wide, l->sizeHint().width());
    m_labelWidth = wide + 8;
    for (QLabel* l : std::as_const(labels)) l->setFixedWidth(m_labelWidth);
    m_form = new TwoHalves(first, second, 34, 8);
    b->addWidget(m_form);
    m_library = new QLabel;
    m_library->setObjectName(QStringLiteral("muted"));
    m_library->setWordWrap(true);
    m_library->setTextFormat(Qt::PlainText);
    b->addWidget(m_library);
    b->addStretch(1);

    connect(m_name, &QLineEdit::textEdited, this, [this](const QString& t) { edit([&](ad::Rule& r) { r.name = t; }); });
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        if (m_name->text().trimmed().isEmpty() && rule()) edit([](ad::Rule& r) { r.name = r.lookFor.trimmed().isEmpty() ? QStringLiteral("Rule") : r.lookFor.simplified(); });
    });
    connect(m_look, &QLineEdit::textEdited, this, [this](const QString& t) { edit([&](ad::Rule& r) { r.lookFor = t; }); });
    connect(m_without, &QLineEdit::textEdited, this, [this](const QString& t) { edit([&](ad::Rule& r) { r.notWith = t; }); });
    connect(m_quality, &QComboBox::activated, this, [this] {
        const QString d = m_quality->currentData().toString();
        edit([&](ad::Rule& r) {
            if (d == QLatin1String("repacks")) {
                r.repacks = !r.repacks;
                return;
            }
            r.qualities.clear();
            for (const QString& n : d.split(QLatin1Char(','), Qt::SkipEmptyParts)) r.qualities << n.toInt();
        });
        fillForm();
    });
    connect(m_episodes, &QComboBox::activated, this, &AutoTab::episodesChosen);
    connect(m_size, &QComboBox::activated, this, [this] { edit([this](ad::Rule& r) { r.most = m_size->currentData().toLongLong(); }); });
    connect(m_from, &QComboBox::activated, this, &AutoTab::feedsChosen);
    connect(m_saveTo, &QComboBox::activated, this, &AutoTab::folderChosen);
}

void AutoTab::buildTried()
{
    QVBoxLayout* b = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Right, kTried, &b, &title);
    m_count = new SteadyLines;
    m_showLabel = new QLabel(QStringLiteral("Show"));
    m_showLabel->setObjectName(QStringLiteral("muted"));
    m_show = new PathCombo(7);
    m_showLabel->setBuddy(m_show);
    m_show->setToolTip(QStringLiteral("Close Ones: entries whose name is right or almost right, with the reason why they don't fit.\nDownloaded So Far: what this rule brought."));
    if (auto* head = qobject_cast<QHBoxLayout*>(title->parentWidget()->layout())) {
        const int at = head->indexOf(title);
        head->setStretch(at, 0);
        head->insertSpacing(at + 1, 8);
        head->insertWidget(at + 2, m_count, 1);
        head->insertWidget(at + 3, m_showLabel);
        head->insertWidget(at + 4, m_show);
        head->insertSpacing(at + 5, 6);
    }
    m_model = new TriedModel(this);
    m_sort = new QSortFilterProxyModel(this);
    m_sort->setSourceModel(m_model);
    m_sort->setSortRole(pagetable::kSortRole);
    m_table = new ListTable;
    m_table->setModel(m_sort);
    m_table->setAccessibleName(QStringLiteral("Entries"));
    m_table->setTextElideMode(Qt::ElideRight);       // (the name, the episode and the quality stand first)
    m_table->setMinimumHeight(150);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->setColumns({QStringLiteral("auto_entries"), {34, 300, 150, 76, 76, 200}, TriedModel::Entry, 200, 34, TriedModel::Result, Qt::AscendingOrder, {34, 0, 90, 0, 0, 152},
                         {TriedModel::FeedName, TriedModel::Age, TriedModel::Size}, {}},
                        &m_s.listStates[QStringLiteral("auto_entries")], &m_s.tablesKeepWidths);
    m_noEntries = new pagetable::EmptyText(m_table);
    b->addWidget(m_table, 1);
    connect(m_table, &ListTable::columnsChanged, this, &AutoTab::changed);
    connect(m_table, &QWidget::customContextMenuRequested, this, &AutoTab::entryMenu);
    connect(m_show, &QComboBox::activated, this, [this] {
        m_s.autoShow = m_show->currentData().toString();
        emit changed();
        tryRule();
    });
}

QWidget* AutoTab::buildBottom()
{
    auto* f = new QFrame;
    f->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(f);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(8);
    m_state = new SteadyLines;
    m_state->setObjectName(QStringLiteral("muted"));
    m_remove = new QPushButton(QStringLiteral("Remove Rule…"));
    m_turn = new QPushButton;
    m_turn->setObjectName(QStringLiteral("primary"));
    keepRoomFor(m_turn, {QStringLiteral("Turn On Rule…"), QStringLiteral("Turn Off Rule")});
    h->addWidget(m_state, 1);
    h->addWidget(m_remove);
    h->addWidget(m_turn);
    connect(m_remove, &QPushButton::clicked, this, [this] { removeRule(m_rule); });
    connect(m_turn, &QPushButton::clicked, this, [this] {
        const ad::Rule* r = rule();
        if (r && r->on) m_a->turnOff(r->id);
        else if (r) turnOn(r->id);
    });
    return f;
}

// ---------------------------------------------------------------------------------------------------------------
// What they show

void AutoTab::refresh()
{
    if (!rule()) m_rule = m_a->book().rules.isEmpty() ? QString() : m_a->book().rules.first().id;
    fillFeeds();
    fillRules();
    fillForm();
    tryRule();
    updateButtons();
}

void AutoTab::fillFeeds()
{
    QList<LineList::Line> l;
    for (const ad::Feed& f : m_a->book().feeds) {
        bool bad = false;
        const QString line = m_a->feedLine(f, &bad);
        QStringList tip{core::feed::hide(f.address)};        // (never with its key)
        if (!f.problem.isEmpty()) tip << f.problem;
        if (f.broken) tip << QStringLiteral("A part of it is broken. What could be read is there.");
        l << LineList::Line{.id = f.id, .text = f.name, .under = line, .icon = QStringLiteral("feed"), .tone = bad ? QStringLiteral("warn") : QString(), .tip = tip.join(QLatin1Char('\n')), .dots = true};
    }
    m_feeds->setLines(l);
    m_noFeeds->show(QStringLiteral("No Feeds Yet\nA feed is a site's list of what is new. Add its address to begin."), l.isEmpty());
    if (!isOpen(m_every)) {
        if (m_every->findData(m_a->book().minutes) < 0) m_every->addItem(everyText(m_a->book().minutes), m_a->book().minutes);
        choose(m_every, m_a->book().minutes);
    }
    if (m_perDay->findData(m_a->book().perDay) < 0) m_perDay->addItem(ad::perDayText(m_a->book().perDay), m_a->book().perDay);
    choose(m_perDay, m_a->book().perDay);
}

void AutoTab::fillRules()
{
    QList<LineList::Line> l;
    const QDateTime now = m_a->now();
    for (const ad::Rule& r : m_a->book().rules) {
        const QString tip = r.on ? QStringLiteral("On since %1. The box turns it off.").arg(ad::sinceText(r.since, now))
                            : r.changed ? QStringLiteral("It was changed while it was on, so it is off: what it finds now, nobody has seen yet. The box turns it on again and asks first.")
                                        : QStringLiteral("Off: nothing is downloaded. The box asks before the rule is turned on.");
        l << LineList::Line{.id = r.id, .text = r.name.trimmed().isEmpty() ? QStringLiteral("No Name") : r.name, .under = ad::ruleText(m_a->book(), r, now, r.id == m_rule), .tip = tip, .checks = true, .checked = r.on};
    }
    m_rules->setLines(l);
    m_rules->choose(m_rule);
    m_noRules->show(QStringLiteral("No Rules Yet\nA rule says what is to come: a name, a quality, a size. It is off until you turn it on."), l.isEmpty());
}

void AutoTab::fillForm()
{
    const ad::Rule* r = rule();
    const ad::Rule none;
    const QString why = QStringLiteral("Make a rule first, with New Rule…");
    for (QWidget* w : std::initializer_list<QWidget*>{m_name, m_look, m_without, m_quality, m_episodes, m_size, m_from, m_saveTo}) menus::setAvailable(w, r != nullptr, why);
    if (!r) r = &none;
    m_filling = true;
    const auto text = [](QLineEdit* f, const QString& t) {
        if (f->text() == t) return;
        f->setText(t);
        if (!f->hasFocus()) f->setCursorPosition(0);              // (a long one shows its beginning)
    };
    text(m_name, r->name);
    text(m_look, r->lookFor);
    text(m_without, r->notWith);
    if (!isOpen(m_quality)) {
        m_quality->clear();
        const auto data = [](const QList<int>& l) {
            QStringList s;
            for (const int n : l) s << QString::number(n);
            return s.join(QLatin1Char(','));
        };
        const QString more = r->repacks ? QStringLiteral(", Repacks First") : QString();
        QList<QList<int>> all{{}, {2160}, {2160, 1080}, {1080}, {1080, 720}, {720}, {720, 480}};
        if (!all.contains(r->qualities)) all << r->qualities;
        for (const QList<int>& l : std::as_const(all)) m_quality->addItem(ad::qualityText(l) + (l == r->qualities ? more : QString()), data(l));
        m_quality->insertSeparator(m_quality->count());
        m_quality->addItem(r->repacks ? QStringLiteral("Repacks Not First") : QStringLiteral("Repacks First"), QStringLiteral("repacks"));
        choose(m_quality, data(r->qualities));
    }
    if (!isOpen(m_episodes)) {
        m_episodes->clear();
        ad::Rule from = *r;
        from.which = ad::Which::New;
        m_episodes->addItem(QStringLiteral("All Episodes"), int(ad::Which::All));
        if (r->which == ad::Which::New) m_episodes->addItem(ad::whichText(from), int(ad::Which::New));
        m_episodes->addItem(QStringLiteral("Only Missing Ones"), int(ad::Which::Missing));
        m_episodes->addItem(r->which == ad::Which::New ? QStringLiteral("Only New Ones, from Another…") : QStringLiteral("Only New Ones, from…"), kOther);
        choose(m_episodes, int(r->which));
        m_form->setSecondWants(m_labelWidth + 12 + m_episodes->fontMetrics().horizontalAdvance(m_episodes->currentText()) + 39);
    }
    if (!isOpen(m_size)) {
        m_size->clear();
        constexpr qint64 MB = 1LL << 20, GB = 1LL << 30;
        QList<qint64> all{200 * MB, 500 * MB, GB, 2 * GB, 3 * GB, 5 * GB, 10 * GB, 20 * GB, 50 * GB, 100 * GB};
        if (r->most > 0 && !all.contains(r->most)) all << r->most;
        std::sort(all.begin(), all.end());
        for (const qint64 n : std::as_const(all)) m_size->addItem(ad::mostText(n), n);
        m_size->addItem(ad::mostText(0), 0);
        choose(m_size, r->most);
    }
    if (!isOpen(m_from)) {
        m_from->clear();
        m_from->addItem(QStringLiteral("All Feeds"), QString());
        for (const ad::Feed& f : m_a->book().feeds) m_from->addItem(f.name, f.id);
        const QString mine = r->feeds.join(QLatin1Char(','));
        if (m_from->findData(mine) < 0) {
            const auto there = std::count_if(r->feeds.cbegin(), r->feeds.cend(), [this](const QString& id) { return m_a->book().feed(id) != nullptr; });
            m_from->insertItem(1, there == 0 ? QStringLiteral("A Feed That Was Removed") : countOf(there, QStringLiteral("Feed"), QStringLiteral("Feeds")), mine);
        }
        if (m_a->book().feeds.size() > 2) m_from->addItem(QStringLiteral("Several…"), kOther);
        choose(m_from, mine);
    }
    if (!isOpen(m_saveTo)) {
        m_saveTo->clear();
        m_saveTo->addItem(QStringLiteral("Default Folder"), QString());
        QStringList all = StagingPage::qbittorrentFolders();
        if (!m_s.torrentSaveTo.isEmpty()) all << m_s.torrentSaveTo;
        for (const ad::Rule& x : m_a->book().rules)
            if (!x.saveTo.isEmpty()) all << x.saveTo;
        all.removeDuplicates();
        for (const QString& f : std::as_const(all)) m_saveTo->addItem(QDir::toNativeSeparators(f), f);
        m_saveTo->addItem(QStringLiteral("Choose Folder…"), kOther);
        choose(m_saveTo, r->saveTo);
        const QString usual = m_s.torrentSaveTo.isEmpty() ? m_defaultFolder : m_s.torrentSaveTo;
        m_saveTo->setToolTip(QStringLiteral("Where its downloads go. Default Folder is the one chosen under Add Torrent%1.").arg(usual.isEmpty() ? QString() : QStringLiteral(", now %1").arg(QDir::toNativeSeparators(usual))));
    }
    m_filling = false;
}

void AutoTab::setDefaultFolder(const QString& folder)
{
    if (folder == m_defaultFolder) return;
    m_defaultFolder = folder;
    fillForm();
}

void AutoTab::tryRule()
{
    const ad::Rule* r = rule();
    const ad::Book& book = m_a->book();
    const QDateTime now = m_a->now();
    if (!isOpen(m_show)) {
        const QSignalBlocker quiet(m_show);
        m_show->clear();
        m_show->addItem(QStringLiteral("Close Ones"), QStringLiteral("near"));
        m_show->addItem(QStringLiteral("Only What Fits"), QStringLiteral("fits"));
        m_show->addItem(QStringLiteral("All Entries"), QStringLiteral("all"));
        m_show->addItem(QStringLiteral("Added So Far"), QStringLiteral("came"));
        m_show->setCurrentIndex(qMax(0, m_show->findData(m_s.autoShow)));
        fitShow();
    }
    menus::setAvailable(m_show, r != nullptr, QStringLiteral("Make a rule first, with New Rule…"));
    const QString show = m_show->currentData().toString();
    const auto feedName = [&](const ad::Item& i) {
        const ad::Feed* f = book.feed(i.feed);
        return f ? f->name : QString();
    };
    QList<TriedModel::Row> rows;
    int all = 0, fit = 0, failed = 0, taken = 0;
    if (!r) {                                                // no rule yet: what is there, to make one like it
        for (const ad::Item* i : book.items()) {
            ++all;
            rows << TriedModel::Row{.id = i->id(), .title = i->entry.title, .feed = feedName(*i), .bytes = i->entry.bytes, .when = i->entry.when.isValid() ? i->entry.when : i->seen};
        }
        m_library->clear();
        m_library->hide();
    } else {
        const QList<ad::Verdict> tried = m_a->tried(*r);
        fit = ad::fitting(tried);
        all = int(tried.size());
        QList<const ad::Read*> named;                        // the different titles that have the right name
        for (const ad::Verdict& v : tried) {
            if (v.why != ad::Why::OtherName && std::none_of(named.cbegin(), named.cend(), [&](const ad::Read* x) { return x->plain == v.item->read.plain; })) named << &v.item->read;
            if (show == QLatin1String("came") || (show == QLatin1String("fits") && !v.fits()) || (show == QLatin1String("near") && !v.near)) continue;
            TriedModel::Row row{.id = v.item->id(), .title = v.item->entry.title, .feed = feedName(*v.item), .result = v.text, .bytes = v.item->entry.bytes,
                                .when = v.item->entry.when.isValid() ? v.item->entry.when : v.item->seen, .good = v.fits()};
            if (const QString why = v.fits() ? m_a->waitsFor(row.id) : QString(); !why.isEmpty() && !why.startsWith(QLatin1String("Its turn"))) {
                row.waits = true;
                row.result = why;
            } else if (v.fits() && row.result == QLatin1String("Comes next") && m_a->book().leftToday(m_a->now()) == 0) {
                row.result = QStringLiteral("Comes tomorrow");       // (as many as may come in a day have come)
            }
            if (const ad::Taken* t = book.takenItem(*v.item)) {
                const ad::Rule* by = book.rule(t->rule);
                row.came = v.why == ad::Why::Came || (v.why == ad::Why::OtherName && ad::Book::blocks(*t));
                taken += row.came;
                row.bad = t->state == ad::Taken::Failed;
                if (t->bytes > 0) row.bytes = t->bytes;      // the torrent's own size, not the feed's word
                if (!t->problem.isEmpty()) row.tip = t->problem;
                else if (v.why == ad::Why::Came) row.tip = t->rule.isEmpty() ? QStringLiteral("%1, by hand.").arg(v.text) : by ? QStringLiteral("%1, by the rule %2.").arg(v.text, by->name) : v.text;
            }
            rows << row;
        }
        if (show == QLatin1String("came"))
            for (qsizetype n = book.taken.size() - 1; n >= 0; --n) {
                const ad::Taken& t = book.taken.at(n);
                if (t.rule != r->id) continue;
                rows << TriedModel::Row{.id = t.item, .title = t.title, .feed = t.feed, .result = ad::cameText(t, now), .tip = t.problem, .bytes = t.bytes, .when = t.at, .came = ad::Book::blocks(t), .bad = !ad::Book::blocks(t)};
                failed += rows.last().bad;
            }
        const ad::Library& lib = m_a->library()->now();
        const ad::Read typed = ad::read(r->lookFor.section(QLatin1Char(','), 0, 0).simplified());
        QString line;
        if (named.size() > 1 && lib.from == ad::Library::Server) line = QStringLiteral("Packrat reads from %1 what is there, so nothing comes twice.").arg(lib.server);
        else line = ad::librarySentence(lib, named.isEmpty() ? typed : *named.first());
        m_library->setText(line.isEmpty() ? QStringLiteral(" ") : line);         // (its place stays: nothing below it jumps while the name is typed)
        m_library->show();
    }
    const QStringList chosen = selected();
    const int at = m_table->verticalScrollBar()->value();
    m_model->setRows(rows, now);
    if (selected() != chosen)
        for (int i = 0; i < chosen.size(); ++i) pagetable::selectId(m_table, chosen.at(i), i > 0);
    m_table->verticalScrollBar()->setValue(at);
    m_count->setText(!r ? countOf(all, QStringLiteral("entry"), QStringLiteral("entries"))
                     : show == QLatin1String("came") ? QStringLiteral("%1 added").arg(core::fmt::count(rows.size() - failed)) + (failed ? QStringLiteral(", %1 failed").arg(core::fmt::count(failed)) : QString())
                     : fit == 0 && taken > 0 ? QStringLiteral("%1 of %2 added, no other fits").arg(core::fmt::count(taken), countOf(all, QStringLiteral("entry"), QStringLiteral("entries")))
                                             : QStringLiteral("%1 of %2 fit").arg(core::fmt::count(fit), countOf(all, QStringLiteral("entry"), QStringLiteral("entries"))));
    QString empty;
    if (book.feeds.isEmpty()) empty = QStringLiteral("Nothing to Try It On Yet\nWith a feed, its entries are here, each with the reason why it fits or doesn't.");
    else if (show == QLatin1String("came") && r) empty = QStringLiteral("Nothing Yet\nThis rule hasn't downloaded anything.");
    else if (all == 0) empty = QStringLiteral("No Entries\nThere is nothing in %1 now.").arg(r && !r->feeds.isEmpty() ? QStringLiteral("the rule's feeds") : QStringLiteral("the feeds"));
    else if (r && !ad::problemOf(*r).isEmpty()) empty = QStringLiteral("Look For Is Empty\nType a word of the name, and what fits is shown here.");
    else if (show == QLatin1String("fits")) empty = QStringLiteral("Nothing Fits Now\nClose Ones, under Show, says why not.");
    else empty = QStringLiteral("Nothing Like It in the Feeds Now\nAll Entries, under Show, has the others.");
    m_noEntries->show(empty, rows.isEmpty());
}

// The Show box is as wide as its words where there is room for them.
void AutoTab::fitShow()
{
    const int card = m_table->width(), wants = m_show->fontMetrics().horizontalAdvance(m_show->currentText()) + 52;
    m_showLabel->setVisible(card >= 480);
    m_show->setFixedWidth(qMin(wants, qBound(136, card - 330, 260)));
}

void AutoTab::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    QTimer::singleShot(0, this, &AutoTab::fitShow);          // once the cards have their new sizes
}

// The ages stood still while another page was open.
void AutoTab::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    if (e->spontaneous()) return;
    fillFeeds();
    tryRule();
}

void AutoTab::updateButtons()
{
    const ad::Rule* r = rule();
    const bool on = r && r->on;
    m_turn->setText(on ? QStringLiteral("Turn Off Rule") : QStringLiteral("Turn On Rule…"));
    if (const QString look = on ? QString() : QStringLiteral("primary"); m_turn->objectName() != look) {      // (the filled one is for what the page is for)
        m_turn->setObjectName(look);
        m_turn->style()->unpolish(m_turn);
        m_turn->style()->polish(m_turn);
    }
    const QString why = !r ? QStringLiteral("Make a rule first, with New Rule…") : ad::problemOf(*r);
    menus::setAvailable(m_turn, on || why.isEmpty(), why);
    menus::setAvailable(m_remove, r != nullptr, why);
    QString line;
    if (!r) line = QStringLiteral("Nothing is downloaded by itself: there is no rule.");
    else if (!on) line = r->changed ? QStringLiteral("This rule was changed, so it is off. Nothing is downloaded before it is turned on again.") : QStringLiteral("This rule is off. Nothing is downloaded before it is turned on.");
    else {
        int waits = 0;
        QString first;
        for (const ad::Verdict& v : m_a->tried(*r)) {
            if (!v.fits()) break;
            const QString w = m_a->waitsFor(v.item->id());
            if (w.isEmpty() || w.startsWith(QLatin1String("Its turn"))) continue;
            ++waits;
            if (first.isEmpty()) first = w;
        }
        const QString many = waits == 1 ? QStringLiteral("1 waits") : QStringLiteral("%1 wait").arg(core::fmt::count(waits));
        const QString tomorrow = QStringLiteral("Tomorrow: ");
        line = waits > 0 ? first.startsWith(tomorrow) ? QStringLiteral("%1 until tomorrow: %2").arg(many, first.mid(tomorrow.size())) : QStringLiteral("%1: %2").arg(many, first)
                         : QStringLiteral("This rule is on. What comes to the feeds and fits is downloaded, %1.").arg(ad::perDayText(m_a->book().perDay).replace(0, 1, QStringLiteral("a")).replace(QStringLiteral(" Most "), QStringLiteral(" most ")).replace(QStringLiteral(" a Day"), QStringLiteral(" a day")));
    }
    m_state->setText(line);
}

void AutoTab::applyLook()
{
    for (const char* name : {"addFeed", "newRule"})
        if (auto* b = findChild<QPushButton*>(QString::fromLatin1(name))) b->setIcon(plus());
    m_feeds->viewport()->update();
    m_rules->viewport()->update();
    m_table->viewport()->update();
}

void AutoTab::unitsChanged()
{
    fillForm();
    tryRule();
    m_table->viewport()->update();
}

void AutoTab::resetView()
{
    m_board->cards()->resetView();
    m_table->resetColumns();
    m_s.autoShow = Settings().autoShow;
    choose(m_show, m_s.autoShow);
    fitShow();
    tryRule();
}

void AutoTab::saveState()
{
    m_table->keepState();
    m_a->saveNow();
}

void AutoTab::focusSearch()
{
    if (!m_look->isEnabled()) return;
    m_look->setFocus();
    m_look->selectAll();
}

void AutoTab::selectAll() { m_table->selectAll(); }

QStringList AutoTab::selected() const { return pagetable::selectedIds(m_table); }

void AutoTab::showRule(const QString& id)
{
    if (id == m_rule || !m_a->book().rule(id)) return;
    m_rule = id;
    m_s.autoRule = id;
    emit changed();
    m_table->clearSelection();
    refresh();
}

// ---------------------------------------------------------------------------------------------------------------
// Changing the rule

void AutoTab::edit(const std::function<void(ad::Rule&)>& change)
{
    const ad::Rule* r = rule();
    if (!r || m_filling) return;
    const ad::Rule was = *r;
    ad::Rule n = was;
    change(n);
    m_a->setRule(n);
    fillRules();
    tryRule();
    updateButtons();
    const ad::Rule* now = rule();
    if (was.on && now && !now->on)
        emit told(QStringLiteral("%1 is off now: it finds something else than before.").arg(was.name), QStringLiteral("warn"), QStringLiteral("Undo"), [self = QPointer<AutoTab>(this), was] {
            if (self) self->m_a->putBack(was);
        });
}

void AutoTab::episodesChosen()
{
    const QVariant d = m_episodes->currentData();
    const ad::Rule* r = rule();
    if (!r) return;
    if (d.toString() != kOther) {
        edit([&](ad::Rule& x) { x.which = ad::Which(d.toInt()); });
        return fillForm();
    }
    // The one after the last that is in the library.
    int season = r->fromSeason, episode = r->fromEpisode;
    const ad::Show there = m_a->library()->now().shows.value(core::normalizeTitle(r->lookFor));
    if (r->which != ad::Which::New)
        for (auto it = there.have.cbegin(); it != there.have.cend(); ++it)
            if (!it->isEmpty() && it.key() >= season) {
                season = it.key();
                episode = *std::max_element(it->cbegin(), it->cend()) + 1;
            }
    const QString id = m_rule;
    const auto typed = asks::name(this, {.title = QStringLiteral("Only New Episodes"), .label = QStringLiteral("From Episode"), .start = ad::episodeText(season, episode), .okText = QStringLiteral("Use It"),
                                         .about = QStringLiteral("This one and all after it, as S04E01 or 4x01."), .problem = [](const QString& t) { return ad::episodeTyped(t) ? QString() : QStringLiteral("Type a season and an episode, as S04E01."); }});
    if (const auto from = typed ? ad::episodeTyped(*typed) : std::nullopt; from && m_rule == id)
        edit([&](ad::Rule& x) {
            x.which = ad::Which::New;
            x.fromSeason = from->first;
            x.fromEpisode = from->second;
        });
    fillForm();
}

void AutoTab::feedsChosen()
{
    const QString d = m_from->currentData().toString();
    const ad::Rule* r = rule();
    if (!r) return;
    if (d != kOther) {
        edit([&](ad::Rule& x) { x.feeds = d.split(QLatin1Char(','), Qt::SkipEmptyParts); });
        return fillForm();
    }
    const QString id = m_rule;
    QPointer<QDialog> dialog = new QDialog(this);
    dialog->setObjectName(QStringLiteral("ask"));
    dialog->setWindowTitle(QStringLiteral("Feeds of %1").arg(r->name));
    auto* v = new QVBoxLayout(dialog);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(8);
    QList<QPair<QString, QCheckBox*>> boxes;
    for (const ad::Feed& f : m_a->book().feeds) {
        auto* c = new QCheckBox(QString(f.name).replace(QLatin1Char('&'), QStringLiteral("&&")));
        c->setChecked(r->feeds.isEmpty() || r->feeds.contains(f.id));
        v->addWidget(c);
        boxes << qMakePair(f.id, c);
    }
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* ok = new QPushButton(QStringLiteral("Use These"));
    ok->setObjectName(QStringLiteral("primary"));
    ok->setDefault(true);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    row->addStretch(1);
    row->addWidget(ok);
    row->addWidget(cancel);
    v->addSpacing(6);
    v->addLayout(row);
    const auto check = [ok, boxes] { menus::setAvailable(ok, std::any_of(boxes.cbegin(), boxes.cend(), [](const auto& b) { return b.second->isChecked(); }), QStringLiteral("Choose one at least.")); };
    for (const auto& b : std::as_const(boxes)) connect(b.second, &QCheckBox::toggled, dialog, check);
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    dialog->setMinimumWidth(340);
    if (dialog->exec() == QDialog::Accepted && dialog && m_rule == id) {
        QStringList l;
        for (const auto& b : std::as_const(boxes))
            if (b.second->isChecked()) l << b.first;
        if (l.size() == boxes.size()) l.clear();             // all of them: also those that are added later
        edit([&](ad::Rule& x) { x.feeds = l; });
    }
    if (dialog) dialog->deleteLater();
    fillForm();
}

void AutoTab::folderChosen()
{
    QString d = m_saveTo->currentData().toString();
    const ad::Rule* r = rule();
    if (!r) return;
    const QString id = m_rule;
    if (d == kOther) {
        const QString start = !r->saveTo.isEmpty() ? r->saveTo : !m_s.torrentSaveTo.isEmpty() ? m_s.torrentSaveTo : m_defaultFolder;
        d = QFileDialog::getExistingDirectory(this, QStringLiteral("Save Its Downloads To"), start, filedialogs::options(QFileDialog::ShowDirsOnly));
        if (d.isEmpty()) return fillForm();
        d = QDir::cleanPath(QDir::fromNativeSeparators(d));
    }
    if (m_rule == id) edit([&](ad::Rule& x) { x.saveTo = d; });
    fillForm();
}

// ---------------------------------------------------------------------------------------------------------------
// Feeds

void AutoTab::addFeed()
{
    QPointer<FeedDialog> d = new FeedDialog(m_a, nullptr, window());
    if (d->exec() == QDialog::Accepted && d) {
        const QString id = m_a->addFeed(d->address(), d->name(), d->doc(), d->got());
        refresh();
        if (const ad::Feed* f = m_a->book().feed(id)) emit told(QStringLiteral("%1 was added.").arg(f->name), QStringLiteral("ok"), {}, {});
    }
    if (d) d->deleteLater();
}

void AutoTab::feedMenu(const QString& id, const QPoint& at)
{
    const ad::Feed* f = m_a->book().feed(id);
    if (!f) return;
    QMenu m(this);
    m.setToolTipsVisible(true);
    menus::setAvailable(m.addAction(QStringLiteral("Look Now"), this, [this, id] { m_a->lookAt(id); }), !m_a->isLooking(id), QStringLiteral("It is being looked at."));
    m.addSeparator();
    m.addAction(QStringLiteral("Rename…"), this, [this, id] {
        const ad::Feed* f = m_a->book().feed(id);
        if (!f) return;
        if (const auto n = asks::name(this, {.title = QStringLiteral("Rename Feed"), .label = QStringLiteral("New Name"), .start = f->name, .okText = QStringLiteral("Rename"), .changed = true})) m_a->renameFeed(id, *n);
    });
    m.addAction(QStringLiteral("Edit Address…"), this, [this, id] {
        const ad::Feed* f = m_a->book().feed(id);
        if (!f) return;
        const ad::Feed copy = *f;
        QPointer<FeedDialog> d = new FeedDialog(m_a, &copy, window());
        if (d->exec() == QDialog::Accepted && d) {
            m_a->setAddress(id, d->address(), d->doc(), d->got());
            emit told(QStringLiteral("%1 has a new address.").arg(copy.name), QStringLiteral("ok"), {}, {});
        }
        if (d) d->deleteLater();
    });
    m.addAction(QStringLiteral("Copy Address"), this, [this, id] {
        const QString a = m_a->addressToCopy(id);
        if (a.isEmpty()) return;
        QGuiApplication::clipboard()->setText(a);
        const bool key = core::feed::hasSecret(a);
        emit told(key ? QStringLiteral("Address copied. Your own key is in it: keep it to yourself.") : QStringLiteral("Address copied."), key ? QStringLiteral("warn") : QStringLiteral("ok"), {}, {});
    });
    m.addSeparator();
    m.addAction(QStringLiteral("Remove…"), this, [this, id] { removeFeed(id); });
    menus::giveIcons(&m);
    m.exec(at);
}

void AutoTab::removeFeed(const QString& id)
{
    const ad::Feed* f = m_a->book().feed(id);
    if (!f) return;
    const QString name = f->name;
    const QStringList only = m_a->rulesOnlyWith(id);
    QString more = QStringLiteral("Its entries go too. What was downloaded stays, and nothing of it comes again.");
    if (!only.isEmpty()) more += QStringLiteral(" %1 at no other feed, and is off then.").arg(only.size() == 1 ? QStringLiteral("The rule %1 looks").arg(only.first()) : QStringLiteral("Each of the rules %1 looks").arg(only.join(QStringLiteral(", "))));
    if (!asks::sure(this, {QStringLiteral("Remove the feed %1?").arg(name), more, QStringLiteral("Remove"), false, QStringLiteral("Remove Feed")})) return;
    m_a->removeFeed(id);
    refresh();
    emit told(QStringLiteral("%1 was removed.").arg(name), {}, {}, {});
}

// ---------------------------------------------------------------------------------------------------------------
// Rules

void AutoTab::newRule(const std::optional<ad::Rule>& like)
{
    ad::Rule r = like.value_or(ad::Rule());
    if (!like) {
        r.notWith = QStringLiteral("cam, sample");
        r.qualities = {1080, 720};
    }
    const auto n = asks::name(this, {.title = QStringLiteral("New Rule"), .label = like ? QStringLiteral("Name") : QStringLiteral("What to Look For"), .start = r.name, .okText = QStringLiteral("Make Rule"),
                                     .about = QStringLiteral("The rule is off at first: it can be tried on the feeds before anything is downloaded.")});
    if (!n) return;
    r.name = *n;
    if (!like) r.lookFor = n->simplified();
    m_rule = m_a->addRule(r);
    m_s.autoRule = m_rule;
    if (m_s.autoShow == QLatin1String("came")) m_s.autoShow = QStringLiteral("near");
    emit changed();
    refresh();
    if (!like) focusSearch();
}

void AutoTab::ruleMenu(const QString& id, const QPoint& at)
{
    const ad::Rule* r = m_a->book().rule(id);
    if (!r) return;
    QMenu m(this);
    m.setToolTipsVisible(true);
    if (r->on) m.addAction(QStringLiteral("Turn Off Rule"), this, [this, id] { m_a->turnOff(id); });
    else menus::setAvailable(m.addAction(QStringLiteral("Turn On Rule…"), this, [this, id] { turnOn(id); }), ad::problemOf(*r).isEmpty(), ad::problemOf(*r));
    m.addSeparator();
    m.addAction(QStringLiteral("Rename…"), this, [this, id] { renameRule(id); });
    m.addAction(QStringLiteral("Duplicate"), this, [this, id] {
        const ad::Rule* r = m_a->book().rule(id);
        if (!r) return;
        ad::Rule n = *r;
        n.name += QStringLiteral(" Copy");
        showRule(m_a->addRule(n));
    });
    m.addSeparator();
    m.addAction(QStringLiteral("Remove Rule…"), this, [this, id] { removeRule(id); });
    menus::giveIcons(&m);
    m.exec(at);
}

void AutoTab::renameRule(const QString& id)
{
    const ad::Rule* r = m_a->book().rule(id);
    if (!r) return;
    const auto n = asks::name(this, {.title = QStringLiteral("Rename Rule"), .label = QStringLiteral("New Name"), .start = r->name, .okText = QStringLiteral("Rename"), .changed = true});
    r = m_a->book().rule(id);
    if (!n || !r) return;
    ad::Rule x = *r;
    x.name = *n;
    m_a->setRule(x);
}

void AutoTab::removeRule(const QString& id)
{
    const ad::Rule* r = m_a->book().rule(id);
    if (!r) return;
    if (!asks::sure(this, {QStringLiteral("Remove the rule %1?").arg(r->name), QStringLiteral("What it downloaded stays, and doesn't come again by another rule."), QStringLiteral("Remove"), false, QStringLiteral("Remove Rule")})) return;
    const QList<ad::Rule>& all = m_a->book().rules;
    const int at = int(std::find_if(all.cbegin(), all.cend(), [&](const ad::Rule& x) { return x.id == id; }) - all.cbegin());
    if (at >= all.size()) return;
    const ad::Rule was = all.at(at);
    m_a->removeRule(id);
    if (m_rule == id) m_rule = all.isEmpty() ? QString() : all.at(qMin(at, int(all.size()) - 1)).id;
    refresh();
    emit told(QStringLiteral("%1 was removed.").arg(was.name), {}, QStringLiteral("Undo"), [self = QPointer<AutoTab>(this), was, at] {
        if (!self) return;
        self->m_a->restoreRule(was, at);
        self->showRule(was.id);
    });
}

void AutoTab::turnOn(const QString& id)
{
    const ad::Rule* r = m_a->book().rule(id);
    if (!r || r->on) return;
    showRule(id);
    if (const QString why = ad::problemOf(*r); !why.isEmpty()) return emit failed(why);
    QList<TurnOnDialog::Entry> now;
    for (const ad::Verdict& v : ad::judge(m_a->book(), *r, m_a->library()->now(), m_a->now(), true)) {
        if (!v.fits()) break;
        now << TurnOnDialog::Entry{v.item->id(), v.item->entry.title, v.item->entry.bytes};
    }
    QStringList more;
    const QString folder = !r->saveTo.isEmpty() ? r->saveTo : m_s.torrentSaveTo;
    const QString limit = ad::perDayText(m_a->book().perDay);
    more << QStringLiteral("Its downloads go to %1. All rules together bring %2.")
                .arg(folder.isEmpty() ? QStringLiteral("the torrent engine's default folder") : QDir::toNativeSeparators(folder), limit.startsWith(QLatin1String("At Most ")) ? QStringLiteral("at most ") + limit.mid(8).replace(QStringLiteral(" a Day"), QStringLiteral(" a day")) : limit);
    const int left = m_a->book().leftToday(m_a->now());         // of what may come in a day
    if (left < now.size()) more << (left == 0 ? QStringLiteral("Today's number is used up, so what is there now would begin tomorrow.") : QStringLiteral("%1 can still come today, the others would come from tomorrow on.").arg(core::fmt::count(left)));
    if (const QString why = m_a->nothingMay(); !why.isEmpty()) more << QStringLiteral("Nothing can come at the moment. %1").arg(why);
    QPointer<TurnOnDialog> d = new TurnOnDialog(*r, now, more, window());
    const bool yes = d->exec() == QDialog::Accepted;
    if (!d) return;
    const QStringList also = d->also();
    d->deleteLater();
    if (!yes) return;
    m_a->turnOn(id, also);
    refresh();
    const ad::Rule* x = m_a->book().rule(id);
    if (!x || !x->on) return;
    const QString waits = also.isEmpty() ? QString() : m_a->nothingMay();
    const QString many = also.size() == 1 ? QStringLiteral("one entry") : QStringLiteral("%1 entries").arg(also.size());
    emit told(also.isEmpty()    ? QStringLiteral("%1 is on. What comes from now on is downloaded.").arg(x->name)
              : waits.isEmpty() && left == 0 ? QStringLiteral("%1 is on, and %2 from tomorrow on: today's number is used up.").arg(x->name, many + (also.size() == 1 ? QStringLiteral(" comes") : QStringLiteral(" come")))
              : waits.isEmpty() && left < also.size() ? QStringLiteral("%1 is on. %2 of %3 come now, the others from tomorrow on.").arg(x->name, core::fmt::count(left), many)
              : waits.isEmpty() ? QStringLiteral("%1 is on, and %2 now.").arg(x->name, many + (also.size() == 1 ? QStringLiteral(" comes") : QStringLiteral(" come")))
                                : QStringLiteral("%1 is on, and %2. %3").arg(x->name, many + (also.size() == 1 ? QStringLiteral(" waits") : QStringLiteral(" wait")), waits),
              QStringLiteral("ok"), {}, {});
}

// ---------------------------------------------------------------------------------------------------------------
// Entries

void AutoTab::entryMenu(const QPoint& pos)
{
    const QModelIndex at = m_table->indexAt(pos);
    if (at.isValid() && !m_table->selectionModel()->isRowSelected(at.row(), {})) m_table->selectionModel()->select(at, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const QStringList ids = selected();
    if (ids.isEmpty()) return;
    const ad::Book& book = m_a->book();
    QList<const ad::Item*> items;                            // (what came long ago isn't in the feeds any more)
    for (const QString& id : ids)
        if (const ad::Item* i = book.item(id)) items << i;
    const bool several = ids.size() > 1;
    const QString gone = QStringLiteral("It isn't in the feed any more.");
    QMenu m(this);
    m.setToolTipsVisible(true);
    const bool links = std::any_of(items.cbegin(), items.cend(), [](const ad::Item* i) { return !i->entry.link.isEmpty(); });
    menus::setAvailable(m.addAction(several ? QStringLiteral("Download These %1…").arg(ids.size()) : QStringLiteral("Download This One"), this, [this, ids] { download(ids); }), links,
                        items.isEmpty() ? gone : items.first()->linkLater ? QStringLiteral("Its link comes with the next look at the feed.") : QStringLiteral("There is no torrent in this entry."));
    m.addSeparator();
    m.addAction(several ? QStringLiteral("Copy Names") : QStringLiteral("Copy Name"), this, [this, ids] {
        QStringList l;
        for (int r = 0; r < m_model->rowCount(); ++r)
            if (ids.contains(m_model->at(r)->id)) l << m_model->at(r)->title;
        QGuiApplication::clipboard()->setText(l.join(QLatin1Char('\n')));
    });
    const bool never = !items.isEmpty() && std::all_of(items.cbegin(), items.cend(), [&](const ad::Item* i) { return book.isNever(*i); });
    menus::setAvailable(m.addAction(never ? QStringLiteral("Allow Again") : several ? QStringLiteral("Never These %1").arg(ids.size()) : QStringLiteral("Never This One"), this,
                                    [this, ids, never] {
                                        for (const QString& id : ids) m_a->setNever(id, !never);
                                        refresh();
                                    }),
                        !items.isEmpty(), gone, never ? QStringLiteral("The rules may take it again.") : QStringLiteral("No rule takes it, in no feed."));
    menus::setAvailable(m.addAction(QStringLiteral("Make a Rule Like This…"), this, [this, id = ids.first()] {
        if (const ad::Item* i = m_a->book().item(id)) newRule(ad::ruleLike(*i, {}));
    }), !several && !items.isEmpty(), several ? QStringLiteral("Choose one entry only.") : gone);
    menus::giveIcons(&m);
    m.exec(m_table->viewport()->mapToGlobal(pos));
}

void AutoTab::download(const QStringList& ids)
{
    const ad::Book& book = m_a->book();
    const ad::Library& lib = m_a->library()->now();
    QStringList take;
    QString first, had;
    qint64 bytes = 0;
    for (const QString& id : ids) {
        const ad::Item* i = book.item(id);
        if (!i || i->entry.link.isEmpty()) continue;
        take << id;
        bytes += qMax<qint64>(0, i->entry.bytes);
        if (first.isEmpty()) first = i->read.name();
        if (!had.isEmpty()) continue;
        const ad::Taken* t = book.takenItem(*i);
        if (!t || !ad::Book::blocks(*t)) t = book.takenKeys(i->read);
        if (t) had = QStringLiteral("%1: %2.").arg(i->read.name(), ad::cameText(*t, m_a->now()).toLower());
        else if (lib.from == ad::Library::Server && i->read.what == ad::Read::Episodes && lib.shows.value(i->read.plain).have.value(i->read.season).contains(i->read.episodes.value(0)))
            had = QStringLiteral("%1 is in the library already.").arg(i->read.name());
        else if (lib.from == ad::Library::Server && i->read.what == ad::Read::Film && lib.hasFilm(i->read.plain, i->read.year)) had = QStringLiteral("%1 is in the library already.").arg(i->read.name());
    }
    if (take.isEmpty()) return;
    if (take.size() > 1 || !had.isEmpty()) {
        const QString what = take.size() == 1 ? first : countOf(take.size(), QStringLiteral("entry"), QStringLiteral("entries"));
        QStringList more;
        if (!had.isEmpty()) more << had;
        if (bytes > 0) more << QStringLiteral("%1 together.").arg(core::fmt::size(bytes));
        if (!asks::sure(this, {had.isEmpty() ? QStringLiteral("Download %1?").arg(what) : QStringLiteral("Download %1 all the same?").arg(what), (take.size() == 1 && !had.isEmpty() ? had : more.join(QLatin1Char(' '))), QStringLiteral("Download"), false, QStringLiteral("Automatic Downloads")})) return;
    }
    emit whenReady(take.size() == 1 ? first : QString(), [self = QPointer<AutoTab>(this), take] {
        if (!self) return;
        for (const QString& id : take) self->m_a->byHand(id);
    });
}

void AutoTab::addCommands(QMenu* m)
{
    m->addSeparator();
    QAction* look = m->addAction(QStringLiteral("&Look at Feeds Now"), this, [this] { m_a->lookAtAll(); });
    m->addAction(QStringLiteral("Add Fee&d…"), this, &AutoTab::addFeed);
    m->addAction(QStringLiteral("&New Rule…"), this, [this] { newRule(); });
    connect(m, &QMenu::aboutToShow, this, [this, look] { menus::setAvailable(look, !m_a->book().feeds.isEmpty(), QStringLiteral("Add a feed first.")); });
}
