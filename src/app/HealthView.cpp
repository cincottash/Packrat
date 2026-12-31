#include "HealthView.h"

#include "Asks.h"
#include "CardBoard.h"
#include "DashParts.h"
#include "DockerDialogs.h"
#include "DockerHost.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "GuideParts.h"
#include "Jobs.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "Page.h"
#include "PageTable.h"
#include "ReadOnly.h"
#include "RowList.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "Themes.h"
#include "WrapRow.h"
#include "core/Docker.h"
#include "core/Format.h"
#include "core/JobBook.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace hl = core::health;
namespace sm = core::smart;
using namespace pagetable;

namespace {

const QString kNow = QStringLiteral("NOW"), kDrives = QStringLiteral("DRIVES"), kHistory = QStringLiteral("HISTORY"), kRules = QStringLiteral("RULES");

QString q(const char* t) { return QString::fromUtf8(t); }

QLabel* heading(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("cardTitle"));
    return l;
}

QString iconOf(hl::Kind k)
{
    switch (k) {
    case hl::Kind::DriveFull:
    case hl::Kind::DriveFails: return QStringLiteral("drive");
    case hl::Kind::Container: return QStringLiteral("docker");
    case hl::Kind::Service: return QStringLiteral("tasks");
    case hl::Kind::Server: return QStringLiteral("server");
    case hl::Kind::Jellyfin: return QStringLiteral("jellyfin");
    case hl::Kind::Heat: return QStringLiteral("activity");
    case hl::Kind::Updates: return QStringLiteral("shield");
    case hl::Kind::SignIns: return QStringLiteral("key");
    case hl::Kind::Backup: return QStringLiteral("save");
    }
    return QStringLiteral("alert");
}

QString toneOf(sm::Level l) { return l == sm::Level::Failing ? QStringLiteral("err") : l == sm::Level::Look ? QStringLiteral("warn") : l == sm::Level::Good ? QStringLiteral("ok") : QStringLiteral("muted"); }

// The drives' and the history's cells: a drive with its second line, numbers at the right, the health with its icon, a
// time that stands back.
class HealthCells : public RowDelegate {
public:
    using RowDelegate::RowDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = RowDelegate::sizeHint(o, i);
        if (i.data(kStateRole).toBool()) z.rwidth() += 26;                  // the icon
        return z;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const QString tone = i.data(kToneRole).toString();
        if (tone.isEmpty()) return RowDelegate::paintCell(p, o, i);
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const QColor ink = (o.state & QStyle::State_Selected) && tone == QLatin1String("text") ? o.palette.color(QPalette::HighlightedText) : onChosen(dash::tone(o.palette, tone), o.state & QStyle::State_Selected);
        const bool right = Qt::Alignment(i.data(Qt::TextAlignmentRole).toInt()) & Qt::AlignRight;
        QRect r = o.rect.adjusted(10, 0, right ? -12 : -8, 0);
        p->save();
        if (i.data(kStateRole).toBool()) {
            icons::paint(p, tone == QLatin1String("ok") ? QStringLiteral("check") : QStringLiteral("alert"), QRectF(r.left(), r.center().y() - 7.5, 16, 16), ink);
            r.setLeft(r.left() + 24);
        }
        p->setPen(ink);
        p->drawText(r, Qt::AlignVCenter | (right ? Qt::AlignRight : Qt::AlignLeft), o.fontMetrics.elidedText(i.data().toString(), Qt::ElideRight, r.width()));
        p->restore();
    }
};

QStandardItem* toned(const QString& text, const QVariant& sortKey, const char* tone, bool right = false)
{
    QStandardItem* it = cell(text, sortKey);
    it->setData(QLatin1String(tone), kToneRole);
    if (right) it->setData(int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    return it;
}

const char* const kBoth[] = {"Window and Notification", "Only in the Window"};       // where it's told ...
const char* const kShort[] = {"Notification", "Window Only"};                        // ... in a narrow card

// The rules: a tick, when, and where it's told. In a narrow card the two boxes stand under their rule.
class RuleList : public QFrame {
public:
    struct Row {
        QWidget *head, *when, *tell;
    };
    RuleList()
    {
        setObjectName(QStringLiteral("ruleList"));
        m_grid = new QGridLayout(this);
        m_grid->setContentsMargins(10, 0, 10, 8);
        m_grid->setHorizontalSpacing(10);
        m_grid->setVerticalSpacing(6);
        m_grid->setSizeConstraint(QLayout::SetNoConstraint);
        const auto head = [this](const char* t) {
            auto* l = new QLabel(QString::fromLatin1(t), this);
            l->setObjectName(QStringLiteral("ruleHead"));
            return l;
        };
        m_heads = {head("Watch For"), head("When"), head("Tell")};
        m_line = new QFrame(this);
        m_line->setObjectName(QStringLiteral("fileLine"));
        m_line->setFixedHeight(1);
    }
    void add(const Row& r)
    {
        for (QWidget* w : {r.head, r.when, r.tell}) w->setParent(this);
        m_rows << r;
    }
    // One line for each rule; narrow: its two boxes under its name; stacked: these below each other, too.
    enum Way { Wide, Narrow, Stacked };
    void place(Way way)
    {
        const bool narrow = way != Wide, stacked = way == Stacked;
        m_way = way;
        while (QLayoutItem* it = m_grid->takeAt(0)) delete it;
        int at = 0;
        m_heads.at(1)->setVisible(!narrow);
        m_heads.at(2)->setVisible(!narrow);
        m_grid->addWidget(m_heads.at(0), at, 0, 1, narrow ? 2 : 1);
        if (!narrow) {
            m_grid->addWidget(m_heads.at(1), at, 1);
            m_grid->addWidget(m_heads.at(2), at, 2);
        }
        m_grid->addWidget(m_line, ++at, 0, 1, narrow ? 2 : 3);
        for (const Row& r : std::as_const(m_rows)) {
            if (auto* c = qobject_cast<QComboBox*>(r.tell))
                for (int i = 0; i < c->count(); ++i) c->setItemText(i, QString::fromLatin1(narrow ? kShort[i] : kBoth[i]));
            // One under the other they are as wide as their words: none is cut in the middle of a letter.
            for (QWidget* w : {r.when, r.tell})
                if (auto* c = qobject_cast<QComboBox*>(w)) {
                    int words = 0;
                    for (int i = 0; i < c->count(); ++i) words = qMax(words, c->fontMetrics().horizontalAdvance(c->itemText(i)));
                    c->setMinimumWidth(narrow ? words + 44 : 96);
                }
            ++at;
            if (r.head->layout()) r.head->layout()->setContentsMargins(0, narrow ? 8 : 0, 0, 0);      // nearer to its own boxes than to the ones above it
            if (narrow) {
                m_grid->addWidget(r.head, at, 0, 1, 2);
                ++at;
                m_grid->addWidget(r.when, at, 0, 1, stacked ? 2 : 1);
                m_grid->addWidget(r.tell, stacked ? ++at : at, stacked ? 0 : 1, 1, stacked ? 2 : 1);
            } else {
                m_grid->addWidget(r.head, at, 0);
                m_grid->addWidget(r.when, at, 1);
                m_grid->addWidget(r.tell, at, 2);
            }
        }
        for (int c = 0; c < 3; ++c) m_grid->setColumnStretch(c, narrow ? (c == 0 ? 15 : c == 1 ? 12 : 0) : (c == 0 ? 20 : c == 1 ? 14 : 17));
        updateGeometry();
    }
    int least() const
    {
        int n = 0;
        for (const Row& r : m_rows) n = qMax(n, qMax(r.head->minimumSizeHint().width(), qMax(r.when->minimumSizeHint().width(), r.tell->minimumSizeHint().width())));
        return n + 22;
    }
    int narrowAt() const                                                 // ... and below this the two boxes haven't theirs beside each other
    {
        int a = 0, b = 0;
        const auto words = [](QWidget* w, bool shorter) {
            const auto* c = qobject_cast<QComboBox*>(w);
            int n = 0;
            for (int i = 0; c && i < c->count(); ++i) n = qMax(n, c->fontMetrics().horizontalAdvance(shorter ? QString::fromLatin1(kShort[i]) : c->itemText(i)));
            return n + 44;
        };
        for (const Row& r : m_rows) {
            a = qMax(a, words(r.when, false));
            b = qMax(b, words(r.tell, true));
        }
        return a + b + 30;
    }
    Way wayFor(int w) const { return w >= wideAt() ? Wide : w >= narrowAt() ? Narrow : Stacked; }
    int wideAt() const                                                   // from here on all three have their place in one line
    {
        int a = 0, b = 0, c = 0;
        for (const Row& r : m_rows) {
            a = qMax(a, r.head->sizeHint().width());
            b = qMax(b, r.when->sizeHint().width());
            const QFontMetrics fm = r.tell->fontMetrics();      // (as with its long words)
            c = qMax(c, r.tell->sizeHint().width() + (m_way != Wide ? fm.horizontalAdvance(QLatin1String(kBoth[0])) - fm.horizontalAdvance(QLatin1String(kShort[0])) : 0));
        }
        return a + b + c + 44;
    }
    QSize minimumSizeHint() const override { return {least(), m_grid->hasHeightForWidth() ? m_grid->heightForWidth(qMax(width(), least())) : m_grid->minimumSize().height()}; }
    QSize sizeHint() const override { return {wideAt(), minimumSizeHint().height()}; }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QFrame::resizeEvent(e);
        if (const Way way = wayFor(width()); way != m_way) place(way);
    }

private:
    QGridLayout* m_grid;
    QList<QLabel*> m_heads;
    QFrame* m_line;
    QList<Row> m_rows;
    Way m_way = Wide;
};

// A box whose words are shortened before it pushes the card wider.
QComboBox* box(const QString& tip)
{
    auto* c = new QComboBox;
    c->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    c->setMinimumContentsLength(9);
    c->setMinimumWidth(96);
    c->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    c->setToolTip(tip);
    return c;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// A row of NOW

HealthRow::HealthRow(QWidget* parent) : QWidget(parent)
{
    m_grid = new QGridLayout(this);
    m_grid->setContentsMargins(0, 11, 0, 11);
    m_grid->setHorizontalSpacing(14);
    m_grid->setVerticalSpacing(8);
    m_grid->setColumnStretch(1, 1);
    m_grid->setSizeConstraint(QLayout::SetNoConstraint);
    m_icon = new QLabel;
    m_icon->setFixedSize(22, 22);
    auto* words = new QVBoxLayout;
    words->setContentsMargins(0, 0, 0, 0);
    words->setSpacing(2);
    const auto line = [] {
        auto* l = new QLabel;
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        l->setMinimumWidth(60);
        return l;
    };
    m_title = line();
    m_text = line();
    m_text->setObjectName(QStringLiteral("muted"));
    words->addWidget(m_title);
    words->addWidget(m_text);
    m_buttons = new QWidget;
    auto* h = new QHBoxLayout(m_buttons);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    m_grid->addWidget(m_icon, 0, 0, Qt::AlignVCenter);
    m_grid->addLayout(words, 0, 1, Qt::AlignVCenter);
    m_grid->addWidget(m_buttons, 0, 2, Qt::AlignVCenter);
}

void HealthRow::paintIcon()
{
    m_icon->setPixmap(icons::pixmap(m_what.icon, dash::tone(palette(), m_what.tone), 22, devicePixelRatioF()));
}

void HealthRow::set(const What& w)
{
    const bool icon = w.icon != m_what.icon || w.tone != m_what.tone;
    const qsizetype before = m_what.does.size();
    m_what = w;
    if (icon) paintIcon();
    m_title->setText(w.title);
    m_text->setText(w.text);
    m_text->setVisible(!w.text.isEmpty());
    // The buttons stay the same ones while their number does: nothing jumps under the pointer.
    if (before != w.does.size() || m_does.size() != w.does.size()) {
        qDeleteAll(m_does);
        m_does.clear();
        for (qsizetype i = 0; i < w.does.size(); ++i) {
            auto* b = new QPushButton;
            m_buttons->layout()->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, i] {
                if (i < m_what.does.size() && m_what.does.at(i).run) {
                    const auto run = m_what.does.at(i).run;          // (what it does can change the row)
                    run();
                }
            });
            m_does << b;
        }
        m_buttons->setVisible(!m_does.isEmpty());
    }
    for (qsizetype i = 0; i < m_does.size(); ++i) {
        QPushButton* b = m_does.at(i);
        const Do& d = w.does.at(i);
        b->setText(d.text);
        b->setProperty("usualTip", d.tip);
        const QString name = d.primary ? QStringLiteral("primary") : QString();
        if (b->objectName() != name) {
            b->setObjectName(name);
            b->style()->unpolish(b);
            b->style()->polish(b);
        }
        menus::setAvailable(b, d.whyNot.isEmpty(), d.whyNot);
    }
    setAccessibleName(w.title);
    place();
    updateGeometry();
}

void HealthRow::setLine(bool on)
{
    if (m_line == on) return;
    m_line = on;
    update();
}

QSize HealthRow::minimumSizeHint() const
{
    const int w = qMax(160, 36 + m_buttons->sizeHint().width() * (m_does.isEmpty() ? 0 : 1));
    return {w, m_grid->heightForWidth(qMax(width(), w))};
}

void HealthRow::place()
{
    const bool under = !m_does.isEmpty() && width() < 36 + 14 + 200 + m_buttons->sizeHint().width();
    if (under == m_under) return;
    m_under = under;
    m_grid->removeWidget(m_buttons);
    if (under) m_grid->addWidget(m_buttons, 1, 1, Qt::AlignLeft);
    else m_grid->addWidget(m_buttons, 0, 2, Qt::AlignVCenter);
    updateGeometry();
}

void HealthRow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    place();
}

void HealthRow::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange && !m_what.icon.isEmpty()) paintIcon();
}

void HealthRow::paintEvent(QPaintEvent*)
{
    if (!m_line) return;
    QPainter p(this);
    const themes::Theme* t = themes::now();
    p.fillRect(QRect(0, 0, width(), 1), t ? QColor(t->c(QStringLiteral("border"))) : dash::thin(palette(), 0.15));
}

// ---------------------------------------------------------------------------------------------------------------
// The tab

HealthView::HealthView(Settings& s, Page* page) : QWidget(page), m_s(s), m_page(page), m_conn(new SshConnection(this)), m_docker(new DockerHost(this))
{
    auto* all = new QVBoxLayout(this);
    all->setContentsMargins(0, 0, 0, 0);
    all->setSpacing(0);

    m_choose = new QWidget;
    auto* ch = new QHBoxLayout(m_choose);
    ch->setContentsMargins(0, 0, 0, 0);
    m_servers = new QToolButton;
    m_servers->setObjectName(QStringLiteral("tool"));
    m_servers->setPopupMode(QToolButton::InstantPopup);
    m_servers->setToolTip(QStringLiteral("Which of your servers are watched. One whose sign-in would ask something isn't, until you choose it here."));
    ch->addWidget(m_servers);
    auto* menu = new menus::StayOpenMenu(m_servers);
    menu->setToolTipsVisible(true);
    m_servers->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        for (const Alerts::Server& one : Alerts::it()->servers()) {
            QAction* a = menu->addAction(QString(one.p.name).replace(QLatin1Char('&'), QLatin1String("&&")));
            a->setCheckable(true);
            a->setChecked(one.watched);
            a->setToolTip(one.reach == Alerts::Reach::NeedsYou ? one.why : one.watched ? QStringLiteral("Watched every 2 minutes while Packrat runs.") : QStringLiteral("Not watched: Packrat doesn't connect to it by itself."));
            connect(a, &QAction::toggled, this, [name = one.p.name](bool on) { Alerts::it()->setWatched(name, on); });
        }
        menu->addSeparator();
        menu->addAction(QStringLiteral("Add a Server…"), this, &HealthView::serversWanted);
    });

    m_board = new CardBoard(s, QStringLiteral("health"));
    m_board->cards()->setEven(true);
    QVBoxLayout* v = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Left, kNow, &v, &title);
    buildNow(v, title);
    m_board->add(CardBoard::Left, kDrives, &v, &title);
    buildDrives(v, title);
    m_board->add(CardBoard::Left, kHistory, &v);
    buildHistory(v);
    m_board->add(CardBoard::Right, kRules, &v);
    buildRules(v);
    m_board->finish({kHistory, kRules});
    connect(m_board, &CardBoard::changed, this, &HealthView::changed);
    auto* body = new QVBoxLayout;
    body->setContentsMargins(12, 12, 12, 12);
    body->addWidget(m_board);
    all->addLayout(body, 1);

    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* bh = new QHBoxLayout(bar);
    bh->setContentsMargins(14, 10, 14, 10);
    bh->setSpacing(10);
    m_last = new ElideLabel;
    m_last->setObjectName(QStringLiteral("muted"));
    m_look = new QPushButton(QStringLiteral("Look Now"));
    m_look->setObjectName(QStringLiteral("primary"));
    m_look->setToolTip(QStringLiteral("Asks the servers now, their drives too. A drive that sleeps isn't woken up for it."));
    connect(m_look, &QPushButton::clicked, this, [] { Alerts::it()->lookNow(); });
    bh->addWidget(m_last, 1);
    bh->addWidget(m_look);
    all->addWidget(bar);

    m_clock.setInterval(20000);
    connect(&m_clock, &QTimer::timeout, this, &HealthView::refresh);           // "1 minute ago", "Today at"
    connect(Alerts::it(), &Alerts::changed, this, &HealthView::refresh);
    connect(Alerts::it(), &Alerts::looked, this, [this](bool all, const QString& text) {
        if (isVisible()) m_page->tell(text, all ? QStringLiteral("ok") : QStringLiteral("warn"));
    });
    connect(Jobs::it(), &Jobs::optionsChanged, this, &HealthView::refresh);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, &HealthView::refresh);
    connect(m_docker, &DockerHost::working, this, &HealthView::fillNow);
    refresh();
}

HealthView::~HealthView()
{
    m_conn->stop();
    m_conn->cut();
}

QWidget* HealthView::chooser() const { return m_choose; }

ElideLabel* HealthView::besideTitle(QLabel* title)
{
    auto* l = new ElideLabel;
    l->setObjectName(QStringLiteral("muted"));
    if (auto* head = qobject_cast<QHBoxLayout*>(title->parentWidget()->layout())) {
        head->setStretch(head->indexOf(title), 0);
        head->insertWidget(head->indexOf(title) + 1, l, 1);
        head->insertSpacing(head->indexOf(title) + 1, 8);
    }
    return l;
}

QString HealthView::namedText(const QString& server, const QString& text) const
{
    return server.isEmpty() || Alerts::it()->watchedServers() < 2 || text.contains(server) ? text : server + QStringLiteral(": ") + text;
}

void HealthView::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    refresh();
    m_clock.start();
}

void HealthView::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
    m_clock.stop();
}

void HealthView::resetView()
{
    m_board->cards()->resetView();
    m_drives->resetColumns();
    m_history->resetColumns();
}

void HealthView::refresh()
{
    fillNow();
    fillDrives();
    fillHistory();
    fillRules();
    fillChooser();
    fillBottom();
}

void HealthView::fillBottom()
{
    const Alerts* a = Alerts::it();
    const QDateTime last = a->lastLook();
    const bool some = a->watchedServers() > 0;
    m_last->setText(!a->isOn() ? QStringLiteral("The watching is off.") : !some ? QStringLiteral("No server is watched.") : a->isLooking() && !last.isValid() ? QStringLiteral("Looking…")
                    : last.isValid() ? QStringLiteral("Last look: ") + hl::agoText(last, a->now()) : QStringLiteral("No look yet"));
    m_look->setText(a->isOn() && a->isLooking() ? QStringLiteral("Looking…") : QStringLiteral("Look Now"));
    m_look->setMinimumWidth(100);
    menus::setAvailable(m_look, a->isOn() && some && !a->isLooking(), !a->isOn() ? QStringLiteral("Turn the watching on first.") : !some ? QStringLiteral("Choose a server at the top right first.") : QStringLiteral("A look is under way."));
}

void HealthView::fillChooser()
{
    const Alerts* a = Alerts::it();
    QStringList names;
    for (const Alerts::Server& one : a->servers())
        if (one.watched) names << one.p.name;
    m_servers->setText(names.isEmpty() ? QStringLiteral("No Server Watched") : names.size() == 1 ? QString(names.first()).replace(QLatin1Char('&'), QLatin1String("&&")) : QStringLiteral("%1 Servers").arg(names.size()));
    m_servers->setVisible(!a->servers().isEmpty());
}

// ---------------------------------------------------------------------------------------------------------------
// NOW

void HealthView::buildNow(QVBoxLayout* v, QLabel* title)
{
    m_nowSub = besideTitle(title);
    m_rows = new QVBoxLayout;
    m_rows->setContentsMargins(0, 0, 0, 0);
    m_rows->setSpacing(0);
    v->addLayout(m_rows);
    v->addStretch(1);
}

HealthRow::What HealthView::rowOf(const hl::Alert& a)
{
    const hl::Finding f = a.f;
    HealthRow::What w;
    w.key = f.key;
    w.icon = iconOf(f.kind);
    w.tone = f.err ? QStringLiteral("err") : QStringLiteral("warn");
    w.title = namedText(f.server, f.title);
    w.text = hl::textOf(a, Alerts::it()->now());
    if (!f.server.isEmpty() && f.kind != hl::Kind::Server) {
        const Alerts::Server* s = Alerts::it()->server(f.server);
        if (s && s->reach == Alerts::Reach::Silent) w.text += (w.text.endsWith(QLatin1Char('.')) ? QStringLiteral(" ") : QStringLiteral(". ")) + QStringLiteral("(As it was at the last look.)");
    }
    const QString locked = ReadOnly::why(f.server);
    switch (f.kind) {
    case hl::Kind::DriveFails:
        w.does << HealthRow::Do{q("Show Details…"), [this, f] { showDetails(f.server, f.thing); }, {}, q("What the drive says about itself."), false};
        break;
    case hl::Kind::DriveFull:
        w.does << HealthRow::Do{q("What Takes Up Space"), [this, f] { emit spaceWanted(f.server, f.thing, sm::driveName(f.thing)); }, {}, q("Opens the page that shows it. A scan starts there with its own button."), false};
        break;
    case hl::Kind::Container: {
        const bool starting = m_starting == f.server + QLatin1Char('|') + f.thing;
        w.does << HealthRow::Do{q("Show Log"), [this, f] { showContainerLog(f.server, f.thing); }, {}, q("What the container wrote before it stopped."), false}
               << HealthRow::Do{starting ? q("Starting…") : q("Start"), [this, f] { startContainer(f.server, f.thing); }, starting ? q("It is being started.") : locked, q("Starts the container again."), false};
        break;
    }
    case hl::Kind::Service:
        w.does << HealthRow::Do{q("Show Log"), [this, f] { showServiceLog(f.server, f.thing); }, {}, q("Why it stopped, as the server has it."), false}
               << HealthRow::Do{q("Start in the Console…"), [this, f] { emit consoleWanted(f.server, QStringLiteral("sudo systemctl restart %1").arg(core::shellQuote(f.thing))); }, locked,
                                q("Types the command that starts it again into the Console. It runs when you press Enter there."), false};
        break;
    case hl::Kind::Server:
        w.does << HealthRow::Do{q("What Helps"), [this] { emit guideWanted(QStringLiteral("server-wont")); }, {}, q("The guide: a server that can't be reached."), false}
               << HealthRow::Do{q("Connect…"), [this, f] { connectTo(f.server); }, {}, q("Tries it now, and says what goes wrong."), false};
        break;
    case hl::Kind::Jellyfin:
        w.does << HealthRow::Do{q("Open in Browser"), [] { QDesktopServices::openUrl(QUrl(Alerts::it()->jellyfinAddress())); }, {}, q("Jellyfin's own page, if it answers there."), false}
               << HealthRow::Do{q("Show Docker"), [this] { emit pageWanted(QStringLiteral("docker")); }, {}, q("The Docker page: whether its container runs."), false};
        break;
    case hl::Kind::Heat:
        w.does << HealthRow::Do{q("Show Dashboard"), [this, f] { emit dashboardWanted(f.server); }, {}, q("Every sensor, and how busy the server is."), false};
        break;
    case hl::Kind::Updates:
        w.does << HealthRow::Do{q("Update in the Console…"), [this, f] { emit consoleWanted(f.server, QStringLiteral("sudo apt update && sudo apt upgrade")); }, locked,
                                q("Types the command that installs them into the Console. It runs when you press Enter there."), false};
        break;
    case hl::Kind::SignIns:
        w.does << HealthRow::Do{q("What Helps"), [this] { emit guideWanted(QStringLiteral("health")); }, {}, q("The guide: what these are, and how to keep them out."), false};
        break;
    case hl::Kind::Backup:
        w.does << HealthRow::Do{q("Open Set-Up Backup"), [this] { emit pageWanted(QStringLiteral("backup")); }, {}, q("The page that makes one, and says when the next one is due."), false};
        break;
    }
    return w;
}

void HealthView::fillNow()
{
    const Alerts* al = Alerts::it();
    const QList<hl::Alert> open = al->isOn() ? al->open() : QList<hl::Alert>();
    QList<HealthRow::What> rows;
    for (const hl::Alert& a : open) rows << rowOf(a);

    // What isn't an alert, but keeps the servers from being looked at.
    if (al->servers().isEmpty()) {
        rows << HealthRow::What{q("none"), q("server"), q("muted"), q("There is no server to watch yet"), q("Add yours, and Packrat looks after it while it runs."),
                                {HealthRow::Do{q("Add a Server…"), [this] { emit serversWanted(); }, {}, {}, true}}};
    } else if (!al->isOn()) {
        rows << HealthRow::What{q("off"), q("activity"), q("muted"), q("The watching is off"), q("No server is asked by itself, and nothing is told."),
                                {HealthRow::Do{q("Turn On"), [] { Alerts::it()->setOn(true); }, {}, {}, true}}};
    } else if (al->watchedServers() == 0) {
        rows << HealthRow::What{q("nobody"), q("server"), q("muted"), q("No server is watched"), q("Tick the ones to look after, at the top right."), {}};
    } else {
        if (!al->hasNetwork())
            rows << HealthRow::What{q("network"), q("network"), q("muted"), q("This PC has no network right now"), q("The servers are looked at again as soon as it is back."), {}};
        for (const Alerts::Server& s : al->servers()) {
            if (!s.watched) continue;
            const bool said = std::any_of(open.cbegin(), open.cend(), [&s](const hl::Alert& a) { return a.f.kind == hl::Kind::Server && a.f.server == s.p.name; });
            if (s.reach == Alerts::Reach::NeedsYou)
                rows << HealthRow::What{q("needs|") + s.p.name, q("key"), q("muted"), QStringLiteral("%1 can't be looked at yet").arg(s.p.name), s.why,
                                        {HealthRow::Do{q("Connect…"), [this, n = s.p.name] { connectTo(n); }, {}, q("Asks what it needs to know. After that the watching goes on by itself."), true}}};
            else if (s.reach == Alerts::Reach::Silent && !said && al->hasNetwork())
                rows << HealthRow::What{q("silent|") + s.p.name, q("server"), q("muted"), QStringLiteral("%1 doesn't answer right now").arg(s.p.name),
                                        al->rules().of(hl::Kind::Server).on ? q("If that lasts, it becomes an alert.") : s.why, {}};
            else if (s.reach == Alerts::Reach::Slow)
                rows << HealthRow::What{q("slow|") + s.p.name, q("clock"), q("muted"), QStringLiteral("%1 is slow to answer").arg(s.p.name), s.why, {}};
        }
        if (rows.isEmpty() && !al->lastLook().isValid())
            rows << HealthRow::What{q("first"), q("clock"), q("muted"), q("The first look is on its way"), q("It takes a few seconds."), {}};
        else if (rows.isEmpty())
            rows << HealthRow::What{q("well"), q("check"), q("ok"), q("Nothing needs attention"), q("What happens from now on is listed here, with what helps."), {}};
    }

    // The same rows stay the same widgets.
    while (m_now.size() > rows.size()) {
        HealthRow* r = m_now.takeLast();
        m_rows->removeWidget(r);
        r->hide();
        r->deleteLater();
    }
    while (m_now.size() < rows.size()) {
        auto* r = new HealthRow;
        r->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(r, &QWidget::customContextMenuRequested, this, [this, r](const QPoint& at) {
            if (!Alerts::it()->book().find(r->what().key)) return;
            QMenu* m = alertMenu(r->what().key);
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->popup(r->mapToGlobal(at));
        });
        m_rows->addWidget(r);
        m_now << r;
    }
    for (qsizetype i = 0; i < rows.size(); ++i) {
        m_now.at(i)->set(rows.at(i));
        m_now.at(i)->setLine(true);
    }
    const int things = al->watchedThings();
    m_nowSub->setText(!al->isOn() || al->watchedServers() == 0 || !al->lastLook().isValid() ? QString()
                      : open.isEmpty() ? QStringLiteral("%1 things are watched").arg(things)
                                       : QStringLiteral("%1 of %2 watched things need attention").arg(open.size()).arg(qMax(things, int(open.size()))));
    if (open.size() == 1) m_nowSub->setText(m_nowSub->text().replace(QStringLiteral("things need"), QStringLiteral("things needs")));
    if (const int n = al->book().hidden(); n > 0 && !m_nowSub->text().isEmpty()) m_nowSub->setText(m_nowSub->text() + QStringLiteral(", %1 hidden").arg(n));
}

QMenu* HealthView::alertMenu(const QString& key)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const hl::Alert* a = Alerts::it()->book().find(key);
    if (!a) return m;
    const HealthRow::What w = rowOf(*a);
    for (const HealthRow::Do& d : w.does) {
        QAction* one = m->addAction(d.text, this, d.run);
        menus::setAvailable(one, d.whyNot.isEmpty(), d.whyNot, d.tip);
    }
    if (!w.does.isEmpty()) m->addSeparator();
    m->addAction(QStringLiteral("Copy"), this, [this, w] {
        QApplication::clipboard()->setText(w.title + QLatin1Char('\n') + w.text);
        m_page->tell(QStringLiteral("Copied."), QStringLiteral("ok"));
    });
    QAction* hide = m->addAction(QStringLiteral("Hide Until It Happens Again"), this, [this, key] {
        if (Alerts::it()->hide(key))
            m_page->tell(QStringLiteral("Hidden until it happens again."), QStringLiteral("ok"), QStringLiteral("Undo"), [key] { Alerts::it()->hide(key, false); });
    });
    hide->setToolTip(QStringLiteral("It isn't counted any more. If it gets worse, or comes back after it was over, it is told again."));
    menus::giveIcons(m);
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// What a click does on a server

void HealthView::with(const QString& server, std::function<void()> then)
{
    if (Alerts::it()->isSample()) return m_page->tell(QStringLiteral("This is a made-up server."), QString());
    const core::SshProfile* p = nullptr;
    for (const core::SshProfile& x : std::as_const(m_s.servers))
        if (x.name == server) p = &x;
    if (!p) return;
    if (m_connectedTo == server && m_conn->isOpen()) return then();
    m_connectedTo.clear();
    m_docker->setServer({});
    const core::SshProfile to = *p;
    connectServer(m_conn, to, this, [this, to, then](bool ok, const QString& error) {
        if (!ok) {
            m_starting.clear();
            if (!wasCancelled(error)) m_page->fail(QStringLiteral("%1 can't be reached: %2").arg(to.name, error));
            fillNow();
            return;
        }
        m_connectedTo = to.name;
        m_docker->setServer(DockerHost::through(m_conn), to, m_conn->secret(), m_conn->route());
        then();
    }, [this](const core::SshProfile& changed) {
        storeServer(m_s.servers, changed);
        emit serverEdited();
    });
}

void HealthView::connectTo(const QString& server)
{
    m_connectedTo.clear();                                    // (it is about whether it works now)
    with(server, [this, server] {
        m_page->tell(QStringLiteral("Connected to %1.").arg(server), QStringLiteral("ok"));
        Alerts::it()->lookAgain(server);
    });
}

void HealthView::withContainer(const QString& server, const QString& name, std::function<void(const core::docker::Container&)> then)
{
    with(server, [this, name, then] {
        m_docker->lookAgain([this, name, then] {
            if (const core::docker::Container* c = m_docker->host().container(name)) return then(*c);
            m_starting.clear();
            m_page->fail(m_docker->problem().isEmpty() ? QStringLiteral("There is no container “%1” any more.").arg(name) : m_docker->problem());
            fillNow();
        });
    });
}

void HealthView::startContainer(const QString& server, const QString& name)
{
    if (const QString no = ReadOnly::why(server); !no.isEmpty()) return m_page->fail(no);
    if (!m_starting.isEmpty()) return m_page->tell(QStringLiteral("Another container is being started."), QStringLiteral("warn"));
    if (!Alerts::it()->isSample()) m_starting = server + QLatin1Char('|') + name;
    fillNow();
    withContainer(server, name, [this, server, name](const core::docker::Container& c) {
        const auto told = [this, server, name](bool ok, const QString& why) {
            m_starting.clear();
            if (ok) {
                m_page->tell(QStringLiteral("“%1” was started.").arg(name), QStringLiteral("ok"));
                QTimer::singleShot(4000, this, [this, server, name] { stayedOn(server, name); });
            } else m_page->fail(QStringLiteral("“%1” didn't start: %2").arg(name, why));
            fillNow();
            Alerts::it()->lookAgain(server);
        };
        if (c.running()) return told(true, {});               // somebody was faster
        m_docker->container(c, core::docker::Do::Start, told);
    });
}

// A moment later: one that stopped by itself at once didn't start, whatever Docker said.
void HealthView::stayedOn(const QString& server, const QString& name)
{
    if (!m_starting.isEmpty() || !m_docker) return;
    withContainer(server, name, [this, server, name](const core::docker::Container& c) {
        const bool again = c.state == QLatin1String("restarting");
        if (!again && c.running()) return;
        m_page->tell(again ? QStringLiteral("“%1” started, but keeps stopping and starting again.").arg(name) : QStringLiteral("“%1” started, but stopped again right away.").arg(name),
                     QStringLiteral("err"), QStringLiteral("Show Log"), [this, server, name] { showContainerLog(server, name); });
        Alerts::it()->lookAgain(server);
    });
}

void HealthView::showContainerLog(const QString& server, const QString& name)
{
    withContainer(server, name, [this](const core::docker::Container& c) {
        (new DockerLog(*m_docker, c.name, [this, id = c.id](int lines, bool times) { return core::docker::logCommand(m_docker->host().cli, id, lines, times); }, this))->QWidget::show();
    });
}

void HealthView::showServiceLog(const QString& server, const QString& name)
{
    with(server, [this, name] {
        // `systemctl status` says how it ended also to those who may not read the log. (It ends with 3 for one that is off.)
        (new DockerLog(*m_docker, name, [name](int lines, bool) { return QStringLiteral("LC_ALL=C systemctl status --no-pager --full --lines=%1 %2 2>&1; true").arg(lines).arg(core::shellQuote(name)); }, this, false))->QWidget::show();
    });
}

// ---------------------------------------------------------------------------------------------------------------
// DRIVES

void HealthView::buildDrives(QVBoxLayout* v, QLabel* title)
{
    m_drivesSub = besideTitle(title);
    m_drives = table(this, {q("Drive"), q("In Use For"), q("Temperature"), q("Health")}, &m_driveModel);
    for (const int c : {1, 2}) m_driveModel->setHeaderData(c, Qt::Horizontal, int(Qt::AlignRight | Qt::AlignVCenter), Qt::TextAlignmentRole);
    m_drives->setObjectName(QStringLiteral("healthDrives"));
    m_drives->setItemDelegate(new HealthCells(m_drives, m_s, {RowDelegate::TwoLines, RowDelegate::Text, RowDelegate::Text, RowDelegate::Text}));
    m_drives->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight - 3);
    m_drives->setColumns({.key = QStringLiteral("health_drives"), .widths = {200, 100, 110, 170}, .fill = 0, .fillMin = 130, .least = {0, 0, 0, 90}, .goFirst = {2, 1}, .longest = {{3, QStringLiteral("8 Unreadable Sectors")}}},
                         &m_s.listStates[QStringLiteral("health_drives")], &m_s.tablesKeepWidths);
    connect(m_drives, &ListTable::columnsChanged, this, &HealthView::changed);
    m_noDrives = new EmptyText(m_drives);
    v->addWidget(m_drives);
    m_drivesHelp = new QWidget;
    auto* h = new QVBoxLayout(m_drivesHelp);
    h->setContentsMargins(0, 8, 0, 0);
    h->setSpacing(8);
    v->addWidget(m_drivesHelp);
    m_drivesHelp->hide();
    v->addStretch(0);

    const auto of = [](const QModelIndex& i) { return i.siblingAtColumn(0).data(kIdRole).toString(); };
    connect(m_drives, &QTableView::doubleClicked, this, [this, of](const QModelIndex& i) { showDetails(of(i).section(QLatin1Char('|'), 0, 0), of(i).section(QLatin1Char('|'), 1)); });
    m_drives->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_drives, &QWidget::customContextMenuRequested, this, [this, of](const QPoint& at) {
        const QModelIndex i = m_drives->indexAt(at);
        if (!i.isValid()) return;
        QMenu* m = driveMenu(of(i).section(QLatin1Char('|'), 0, 0), of(i).section(QLatin1Char('|'), 1));
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(m_drives->viewport()->mapToGlobal(at));
    });
}

void HealthView::fillDrives()
{
    const Alerts* al = Alerts::it();
    const bool several = al->watchedServers() > 1;
    QList<QList<QStandardItem*>> rows;
    QDateTime read;
    bool different = false, any = false, onlyVirtual = false;
    QString help, helpText, helpCommand, helpServer;
    int at = 0;
    for (const Alerts::Server& s : al->servers()) {
        if (!s.watched || !s.drives.ok) continue;
        any = true;
        if (s.drives.way == sm::Way::None) onlyVirtual = true;
        const bool works = std::any_of(s.drives.disks.cbegin(), s.drives.disks.cend(), [](const sm::Disk& d) { return d.known(); });
        if (works) {
            if (read.isValid() && read.date() != s.drivesAt.date()) different = true;
            if (!read.isValid() || s.drivesAt < read) read = s.drivesAt;
        }
        for (const sm::Disk& d : s.drives.disks) {
            if (d.kind == QLatin1String("Virtual Disk") && !d.known()) continue;
            const sm::Verdict v = sm::judge(d);
            QStandardItem* name = cell(d.name, at++);
            name->setData(s.p.name + QLatin1Char('|') + d.id(), kIdRole);
            name->setData(QStringList{several ? s.p.name : QString(), d.about()}.join(several ? QStringLiteral(": ") : QString()), kMoreRole);
            name->setToolTip(QStringList{d.model, d.mounts.join(QStringLiteral(", "))}.join(d.model.isEmpty() || d.mounts.isEmpty() ? QString() : QStringLiteral("\n")));
            const bool asked = d.known() || (s.drives.way == sm::Way::Works || (s.drives.way == sm::Way::Denied && !s.drives.refused.contains(d.dev) && d.state != sm::State::Silent));
            QStandardItem* health = toned(asked ? v.word : QStringLiteral("Not Read Yet"), -int(v.level), "muted");
            health->setData(toneOf(v.level), kToneRole);
            health->setData(v.level != sm::Level::Unknown, kStateRole);
            health->setToolTip(v.level != sm::Level::Unknown ? v.text + (d.state == sm::State::Asleep ? QStringLiteral(" It sleeps now: this is what it said %1.").arg(hl::atText(d.read, al->now()).toLower()) : QString())
                               : d.state == sm::State::Asleep ? QStringLiteral("It isn't woken up for this. It is asked again tomorrow.")
                               : !asked ? QStringLiteral("What to do is said below.")
                               : QStringLiteral("It can't be asked this way.") + (d.why.isEmpty() ? QString() : QStringLiteral(" It says: ") + d.why));
            rows << QList<QStandardItem*>{name, toned(d.hours >= 0 ? sm::ageText(d.hours) : QString(), d.hours, "text", true),
                                          toned(d.celsius >= 0 ? QStringLiteral("%1 °C").arg(d.celsius) : QString(), d.celsius, "text", true), health};
        }
        if (help.isEmpty() && (s.drives.way == sm::Way::Missing || s.drives.way == sm::Way::Denied)) {
            helpServer = s.p.name;
            helpCommand = s.drives.command();
            const QString on = several ? s.p.name : QStringLiteral("the server");
            if (s.drives.way == sm::Way::Missing)
                helpText = QStringLiteral("What drives say about themselves is read by a small program, smartctl, and %1 doesn't have it. This installs it. Type it in the server's console, then click Look Now:").arg(on);
            else if (!helpCommand.isEmpty())
                helpText = QStringLiteral("On %1 only the administrator may ask the drives. This allows Packrat this one question for each of them, and nothing else. Type it once in the server's console, then click Look Now:").arg(on);
            else
                helpText = QStringLiteral("On %1 only the administrator may ask the drives. Sign in as an administrator, or let this user name run smartctl with sudo without a password.").arg(on);
            help = helpText + helpCommand;
        }
    }
    refill(m_drives, m_driveModel, rows);
    const QString empty = !al->isOn() || al->watchedServers() == 0 ? QStringLiteral("No drives are looked at.")
                          : onlyVirtual ? QStringLiteral("This server has virtual disks. Their health can't be read here.")
                          : any ? QStringLiteral("The server didn't name any drive.") : QStringLiteral("Read once a day. The first time comes with the next look.");
    m_noDrives->show(empty, rows.isEmpty());
    const int lines = qBound(1, int(rows.size()), 6);
    m_drives->setFixedHeight(m_drives->horizontalHeader()->sizeHint().height() + lines * m_drives->verticalHeader()->defaultSectionSize() + 2 * m_drives->frameWidth() + (rows.isEmpty() ? 20 : 2));
    QString when = hl::atText(read, al->now());                          // "today at 3:00 AM", but "December 28 at"
    for (const char* day : {"Today", "Yesterday"})
        if (when.startsWith(QLatin1String(day))) when[0] = when.at(0).toLower();
    m_drivesSub->setText(!read.isValid() ? QString() : different ? QStringLiteral("Read once a day") : QStringLiteral("Read from the drives ") + when);

    if (help == m_helpFor) return;
    m_helpFor = help;
    qDeleteAll(m_drivesHelp->findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    if (!help.isEmpty()) {
        m_drivesHelp->layout()->addWidget(note(helpText));
        if (!helpCommand.isEmpty()) {
            auto* b = new CommandBox(helpCommand, true);
            connect(b, &CommandBox::consoleWanted, this, [this, helpServer](const QString& c) { emit consoleWanted(helpServer, c); });
            m_drivesHelp->layout()->addWidget(b);
        }
    }
    m_drivesHelp->setVisible(!help.isEmpty());
}

QMenu* HealthView::driveMenu(const QString& server, const QString& id)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const Alerts::Server* s = Alerts::it()->server(server);
    if (!s) return m;
    for (const sm::Disk& d : s->drives.disks) {
        if (d.id() != id) continue;
        menus::setAvailable(m->addAction(QStringLiteral("Show Details…"), this, [this, server, id] { showDetails(server, id); }), d.known(), QStringLiteral("The drive hasn't said anything yet."), QStringLiteral("What it says about itself, each value explained."));
        if (!d.mounts.isEmpty())
            m->addAction(QStringLiteral("What Takes Up Space"), this, [this, server, d] { emit spaceWanted(server, d.mounts.first(), sm::driveName(d.mounts.first())); });
        m->addSeparator();
        m->addAction(QStringLiteral("Copy"), this, [this, d] {
            QApplication::clipboard()->setText(sm::asText(d, sm::judge(d)));
            m_page->tell(QStringLiteral("Copied."), QStringLiteral("ok"));
        });
        break;
    }
    menus::giveIcons(m);
    return m;
}

void HealthView::showDetails(const QString& server, const QString& id)
{
    const Alerts::Server* s = Alerts::it()->server(server);
    if (!s) return;
    for (const sm::Disk& d : s->drives.disks)
        if (d.id() == id) {
            if (!d.known()) return m_page->tell(QStringLiteral("%1 hasn't said anything about itself yet.").arg(d.name), QStringLiteral("warn"));
            auto* w = new DriveDetails(server, d, sm::judge(d), this);
            w->setAttribute(Qt::WA_DeleteOnClose);
            w->open();
            return;
        }
}

DriveDetails::DriveDetails(const QString& server, const sm::Disk& d, const sm::Verdict& verdict, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(d.name);
    auto* v = new QVBoxLayout(this);
    v->setSpacing(12);

    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    auto* icon = new QLabel;
    icon->setPixmap(icons::pixmap(verdict.level == sm::Level::Good ? QStringLiteral("check") : QStringLiteral("alert"), dash::tone(palette(), toneOf(verdict.level)), 26, devicePixelRatioF()));
    top->addWidget(icon, 0, Qt::AlignTop);
    auto* words = new QVBoxLayout;
    words->setSpacing(3);
    auto* head = new QLabel(d.name + (verdict.says.isEmpty() ? QStringLiteral(" is good") : QLatin1Char(' ') + verdict.says));
    head->setObjectName(QStringLiteral("value"));
    head->setTextFormat(Qt::PlainText);
    head->setWordWrap(true);
    auto* sentence = new QLabel(verdict.text);
    sentence->setTextFormat(Qt::PlainText);
    sentence->setWordWrap(true);
    QStringList about{d.about()};
    if (!d.model.isEmpty()) about << d.model;
    if (!d.mounts.isEmpty()) about << d.mounts.join(QStringLiteral(", "));
    if (d.state == sm::State::Asleep) about << QStringLiteral("it sleeps now, these are its values of %1").arg(core::fmt::moment(d.read));
    auto* what = note(about.join(QStringLiteral(", ")) + QStringLiteral(" on ") + server);
    what->setTextFormat(Qt::PlainText);
    words->addWidget(head);
    words->addWidget(sentence);
    words->addWidget(what);
    top->addLayout(words, 1);
    v->addLayout(top);

    auto* in = new QWidget;
    auto* g = new QGridLayout(in);
    g->setContentsMargins(0, 0, 8, 0);
    g->setHorizontalSpacing(18);
    g->setVerticalSpacing(9);
    int row = 0;
    for (const sm::Value& x : sm::values(d)) {
        auto* name = new QLabel(x.name);
        auto* value = new QLabel(x.value);
        value->setTextFormat(Qt::PlainText);
        value->setWordWrap(true);
        value->setMaximumWidth(190);
        value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        if (x.level != sm::Level::Good) value->setProperty("tone", toneOf(x.level));
        QFont bold = value->font();
        bold.setWeight(QFont::DemiBold);
        value->setFont(bold);
        g->addWidget(name, row, 0, Qt::AlignTop);
        g->addWidget(value, row, 1, Qt::AlignTop);
        g->addWidget(note(x.meaning), row, 2, Qt::AlignTop);
        ++row;
    }
    g->setColumnStretch(2, 1);
    g->setRowStretch(row, 1);
    v->addWidget(dash::scrolled(in), 1);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto* copied = note(QString());
    copied->setWordWrap(false);
    auto* copy = new QPushButton(QStringLiteral("Copy as Text"));
    copy->setToolTip(QStringLiteral("All of it with the drive's serial number, for a warranty or a question in a forum."));
    connect(copy, &QPushButton::clicked, this, [copied, d, verdict] {
        QApplication::clipboard()->setText(sm::asText(d, verdict));
        copied->setText(QStringLiteral("Copied."));
    });
    auto* close = new QPushButton(QStringLiteral("Close"));
    close->setObjectName(QStringLiteral("primary"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(copied, 1);
    buttons->addWidget(copy);
    buttons->addWidget(close);
    v->addLayout(buttons);
    const int high = in->heightForWidth(560) > 0 ? in->heightForWidth(560) : in->sizeHint().height();
    resize(640, qBound(320, high + 190, 620));
}

// ---------------------------------------------------------------------------------------------------------------
// HISTORY

void HealthView::buildHistory(QVBoxLayout* v)
{
    m_history = table(this, {q("When"), q("What"), q("Ended")}, &m_historyModel);
    m_history->setObjectName(QStringLiteral("healthHistory"));
    m_history->setItemDelegate(new HealthCells(m_history, m_s, {RowDelegate::Text, RowDelegate::Text, RowDelegate::Text}));
    m_history->verticalHeader()->setDefaultSectionSize(30);
    m_history->setColumns({.key = QStringLiteral("health_history"), .widths = {140, 260, 120}, .fill = 1, .fillMin = 150, .sortColumn = 0, .sortOrder = Qt::DescendingOrder, .least = {90, 0, 70}, .goFirst = {}, .longest = {{0, QStringLiteral("Yesterday, 12:00 AM")}}},
                          &m_s.listStates[QStringLiteral("health_history")], &m_s.tablesKeepWidths);
    connect(m_history, &ListTable::columnsChanged, this, &HealthView::changed);
    m_history->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_history->setMinimumHeight(150);
    m_noHistory = new EmptyText(m_history);
    v->addWidget(m_history, 1);
    m_history->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_history, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        const QModelIndex i = m_history->indexAt(at);
        if (i.isValid() && !m_history->selectionModel()->isRowSelected(i.row(), {})) selectId(m_history, i.siblingAtColumn(0).data(kIdRole).toString());
        QList<qint64> n;
        if (i.isValid())
            for (const QString& id : selectedIds(m_history)) n << id.toLongLong();
        QMenu* m = historyMenu(n);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(m_history->viewport()->mapToGlobal(at));
    });
}

void HealthView::fillHistory()
{
    const Alerts* al = Alerts::it();
    QList<QList<QStandardItem*>> rows;
    for (const hl::Entry& e : al->book().history()) {
        QStandardItem* when = toned(hl::whenText(e.began, al->now()), e.began.toSecsSinceEpoch(), "muted");
        when->setData(QString::number(e.number), kIdRole);
        when->setToolTip(core::fmt::moment(e.began, al->now()));
        QStandardItem* what = toned(namedText(e.server, e.title), e.title.toLower(), "text");
        what->setToolTip(namedText(e.server, e.title) + QLatin1Char('\n') + hl::wordsOf(e.text, e.began, al->now()));
        QStandardItem* end = toned(hl::endText(e), e.end == hl::End::Open ? 0 : qMax(1LL, e.began.secsTo(e.ended)), e.end == hl::End::Open ? (e.err ? "err" : "warn") : "muted");
        end->setToolTip(e.end == hl::End::Open       ? QStringLiteral("It is still so.")
                        : e.end == hl::End::Away      ? QStringLiteral("It was over when Packrat could look again. When it ended isn't known.")
                        : e.end == hl::End::Rule      ? QStringLiteral("Its rule was changed, so it doesn't count any more.")
                        : e.end == hl::End::Unwatched ? QStringLiteral("Its server isn't watched any more.")
                                                      : QStringLiteral("Over since ") + core::fmt::moment(e.ended, al->now()));
        rows << QList<QStandardItem*>{when, what, end};
    }
    const int at = m_history->verticalScrollBar()->value();
    refill(m_history, m_historyModel, rows);
    m_history->verticalScrollBar()->setValue(at);
    m_noHistory->show(QStringLiteral("Nothing has happened yet."), rows.isEmpty());
}

QMenu* HealthView::historyMenu(const QList<qint64>& numbers)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    QStringList lines;
    bool over = false, anyOver = false;
    QStringList hidden;                                       // the chosen ones that were hidden
    for (const hl::Entry& e : Alerts::it()->book().history()) {
        anyOver = anyOver || e.end != hl::End::Open;
        if (!numbers.contains(e.number)) continue;
        if (const hl::Alert* a = e.end == hl::End::Open ? Alerts::it()->book().find(e.key) : nullptr; a && a->hidden) hidden << e.key;
        over = over || e.end != hl::End::Open;
        lines << QStringList{hl::whenText(e.began, Alerts::it()->now()), namedText(e.server, e.title), hl::endText(e)}.join(QLatin1Char('\t'));
    }
    const QString none = QStringLiteral("Choose a line first.");
    menus::setAvailable(m->addAction(QStringLiteral("Copy"), this, [this, lines] {
        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
        m_page->tell(QStringLiteral("Copied."), QStringLiteral("ok"));
    }), !lines.isEmpty(), none);
    if (!hidden.isEmpty())
        m->addAction(QStringLiteral("Show Again Above"), this, [hidden] {
            for (const QString& k : hidden) Alerts::it()->hide(k, false);
        })->setToolTip(QStringLiteral("It was hidden until it happens again. It is counted again, and stands in the list of what needs attention."));
    menus::setAvailable(m->addAction(QStringLiteral("Remove from List"), this, [numbers] {
        for (const qint64 n : numbers) Alerts::it()->removeFromHistory(n);
    }), over, lines.isEmpty() ? none : QStringLiteral("It is still so: it stays until it's over."));
    m->addSeparator();
    menus::setAvailable(m->addAction(QStringLiteral("Clear History…"), this, [this] {
        if (!asks::sure(this, {QStringLiteral("Clear the history?"), QStringLiteral("What is over is taken out of the list. What still needs attention stays."), QStringLiteral("Clear"), true, QStringLiteral("Health and Alerts")})) return;
        Alerts::it()->clearHistory();
    }), anyOver, QStringLiteral("There is nothing in it that is over."));
    menus::giveIcons(m);
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// RULES

void HealthView::buildRules(QVBoxLayout* v)
{
    auto* list = new RuleList;
    for (const hl::RuleInfo& i : hl::rules()) {
        RuleRow r;
        auto* head = new QWidget;
        auto* h = new QVBoxLayout(head);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(1);
        r.on = new QCheckBox(i.name);
        r.on->setObjectName(QStringLiteral("rule_") + i.id);
        r.why = note(QString());
        r.why->setIndent(27);
        r.why->setTextFormat(Qt::RichText);
        r.why->setTextInteractionFlags(Qt::TextBrowserInteraction);
        connect(r.why, &QLabel::linkActivated, this, &HealthView::guideWanted);
        r.why->hide();
        h->addWidget(r.on);
        h->addWidget(r.why);
        r.when = box(QString());
        r.when->setAccessibleName(i.name + QStringLiteral(": When"));
        r.when->setObjectName(QStringLiteral("when_") + i.id);
        for (const hl::Step& s : i.steps) r.when->addItem(s.text, s.value);
        r.tell = box(QStringLiteral("In the window: the state at the top right, and the number beside Overview."));
        r.tell->setAccessibleName(i.name + QStringLiteral(": Tell"));
        r.tell->setObjectName(QStringLiteral("tell_") + i.id);
        r.tell->addItem(QLatin1String(kBoth[0]), true);
        r.tell->addItem(QLatin1String(kBoth[1]), false);
        const auto save = [this, k = i.kind] {
            if (m_filling) return;
            const RuleRow& row = m_rules[int(k)];
            Alerts::it()->setRule(k, {row.on->isChecked(), row.when->currentData().toInt(), row.tell->currentData().toBool()});
            fillRules();
        };
        connect(r.on, &QCheckBox::toggled, this, save);
        connect(r.when, &QComboBox::activated, this, save);
        connect(r.tell, &QComboBox::activated, this, save);
        m_rules.insert(int(i.kind), r);
        list->add({head, r.when, r.tell});
    }
    list->place(RuleList::Wide);
    v->addWidget(list);

    v->addSpacing(12);
    v->addWidget(heading(QStringLiteral("WHERE IT IS TOLD")));
    auto* g = new QGridLayout;
    g->setContentsMargins(0, 2, 0, 0);
    g->setHorizontalSpacing(18);
    g->setVerticalSpacing(9);
    g->setColumnStretch(1, 1);
    const auto place = [g](int row, const QString& name) {
        auto* l = new QLabel(name);
        g->addWidget(l, row, 0, Qt::AlignTop);
        return l;
    };
    place(0, QStringLiteral("In the Window"));
    g->addWidget(note(QStringLiteral("The state at the top right and a number beside Overview")), 0, 1);
#ifdef Q_OS_WIN
    QLabel* notes = place(1, QStringLiteral("Windows Notification"));
#else
    QLabel* notes = place(1, QStringLiteral("Notification"));
#endif
    notes->setContentsMargins(0, 6, 0, 0);
    auto* quiet = new QWidget;
    auto* row = new WrapRow(7);
    quiet->setLayout(row);
    row->setContentsMargins(0, 0, 0, 0);
    const auto word = [](const char* t) {
        auto* l = new QLabel(QString::fromLatin1(t));
        l->setObjectName(QStringLiteral("muted"));
        return l;
    };
    QLabel *from = word("Not from"), *to = word("to"), *but = word("except a drive about to fail");
    m_quietFrom = new QComboBox;
    m_quietFrom->setObjectName(QStringLiteral("quietFrom"));
    m_quietTo = new QComboBox;
    m_quietTo->setObjectName(QStringLiteral("quietTo"));
    for (QComboBox* c : {m_quietFrom, m_quietTo}) c->setToolTip(QStringLiteral("The quiet hours, for the jobs too (Settings > Notifications). What is still so afterwards is told then."));
    m_quietRest = {from, to, m_quietTo, but};
    for (QWidget* w : std::initializer_list<QWidget*>{from, m_quietFrom, to, m_quietTo, but}) row->addWidget(w);
    connect(m_quietFrom, &QComboBox::activated, this, &HealthView::quietChanged);
    connect(m_quietTo, &QComboBox::activated, this, &HealthView::quietChanged);
    g->addWidget(quiet, 1, 1);
    QLabel* phone = place(2, QStringLiteral("Phone App"));
    QLabel* later = note(QStringLiteral("Comes later: the phone app can't get messages yet."));
    phone->setEnabled(false);
    later->setEnabled(false);
    g->addWidget(later, 2, 1);
    v->addLayout(g);
    v->addStretch(1);
    v->addSpacing(8);
    v->addWidget(note(QStringLiteral("Watched while Packrat runs, every 2 minutes.")));
}

void HealthView::fillRules()
{
    const QScopedValueRollback<bool> quiet(m_filling, true);
    const Alerts* al = Alerts::it();
    const hl::Rules rs = al->rules();
    for (const hl::RuleInfo& i : hl::rules()) {
        const RuleRow& r = m_rules[int(i.kind)];
        const hl::Rule& now = rs.of(i.kind);
        const QString why = al->ruleWhy(i.kind);
        r.on->setChecked(now.on);
        r.when->setCurrentIndex(qMax(0, r.when->findData(now.value)));
        r.tell->setCurrentIndex(r.tell->findData(now.notify));
        r.on->setEnabled(why.isEmpty());
        const QString shown = why.toHtmlEscaped() + (i.kind == hl::Kind::SignIns && !why.isEmpty() ? QStringLiteral(" <a href=\"health\" style=\"color:%1; text-decoration:none\">Show&nbsp;Me&nbsp;How</a>").arg(dash::tone(QApplication::palette(), QStringLiteral("accent")).name()) : QString());
        if (r.why->text() != shown) {
            r.why->setText(shown);
            r.why->setVisible(!why.isEmpty());
        }
        const QString off = !why.isEmpty() ? why : QStringLiteral("Tick the rule first.");
        menus::setAvailable(r.when, why.isEmpty() && now.on, off);
        menus::setAvailable(r.tell, why.isEmpty() && now.on, off);
        r.on->setToolTip(!why.isEmpty() ? why : i.kind == hl::Kind::Container ? QStringLiteral("One that ended by itself. A container that was told to stop, on the Docker page or in the Console, isn't an alert.") : QString());
    }
    // Quiet hours
    const QString hours = m_s.quietHours;
    const int from = hours.section(QLatin1Char('-'), 0, 0).toInt(), to = hours.section(QLatin1Char('-'), 1).toInt();
    const auto fill = [](QComboBox* c, QList<int> usual, int now, bool none) {
        if (now >= 0 && !usual.contains(now)) usual << now;
        std::sort(usual.begin(), usual.end(), [](int a, int b) { return (a + 12) % 24 < (b + 12) % 24; });      // from noon to noon
        QList<int> want = usual;
        if (none) want << -1;
        QList<int> have;
        for (int i = 0; i < c->count(); ++i) have << c->itemData(i).toInt();
        if (have != want) {
            c->clear();
            for (const int h : std::as_const(want)) c->addItem(h < 0 ? QStringLiteral("At Any Time") : core::jobs::hourText(h), h);
        }
        c->setCurrentIndex(c->findData(now));
    };
    fill(m_quietFrom, {18, 19, 20, 21, 22, 23, 0, 1}, hours.isEmpty() ? -1 : from, true);
    fill(m_quietTo, {5, 6, 7, 8, 9, 10}, hours.isEmpty() ? 7 : to, false);
    for (QWidget* w : std::as_const(m_quietRest)) w->setVisible(!hours.isEmpty());
}

void HealthView::quietChanged()
{
    const int from = m_quietFrom->currentData().toInt(), to = m_quietTo->currentData().toInt();
    m_s.quietHours = from < 0 || from == to ? QString() : QStringLiteral("%1-%2").arg(from).arg(to);
    emit changed();
    emit Jobs::it()->optionsChanged();
    fillRules();
}
