#include "LibraryCheckConvert.h"

#include "DashParts.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "ListTable.h"
#include "PageTable.h"
#include "ReadOnly.h"
#include "core/Format.h"
#include "core/Jellyfin.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QModelIndex>
#include <QPainter>
#include <QPaintEvent>
#include <QPalette>
#include <QPen>
#include <QProgressBar>
#include <QPushButton>
#include <QRect>
#include <QResizeEvent>
#include <QSize>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QVBoxLayout>

#include <algorithm>

using namespace core::convert;
using core::check::Finding;

namespace librarycheck {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

// A cell's text in its color, and a tick behind what plays afterwards.
class FactCells : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        return {o.fontMetrics.horizontalAdvance(i.data().toString()) + 24 + (i.data(pagetable::kStateRole).toString().isEmpty() ? 0 : 26), o.fontMetrics.height() + 14};
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const QString text = i.data().toString(), color = i.data(pagetable::kToneRole).toString();
        const bool tick = !i.data(pagetable::kStateRole).toString().isEmpty();
        const QRect r = o.rect.adjusted(10, 0, -8, 0);
        const int room = r.width() - (tick ? 24 : 0);
        const QString shown = o.fontMetrics.elidedText(text, Qt::ElideMiddle, room);
        p->save();
        p->setPen(color.isEmpty() ? o.palette.color(QPalette::Text) : dash::tone(o.palette, color));
        p->drawText(QRect(r.left(), r.top(), room, r.height()), (opt.displayAlignment & Qt::AlignRight ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter, shown);
        if (tick) icons::paint(p, q("check"), QRectF(r.left() + o.fontMetrics.horizontalAdvance(shown) + 8, r.center().y() - 7, 15, 15), dash::tone(o.palette, q("ok")));
        p->restore();
    }
};

ListTable* cells(QObject* owner, const QStringList& heads, QStandardItemModel** m)
{
    ListTable* t = pagetable::table(owner, heads, m);
    t->setItemDelegate(new FactCells(t));
    t->setSelectionMode(QAbstractItemView::NoSelection);
    t->verticalHeader()->setDefaultSectionSize(t->fontMetrics().height() + 14);
    return t;
}

QString failTitle(const QList<State>& l) { return l.size() == 1 ? QStringLiteral("%1 wasn't converted").arg(l.first().job.title) : QStringLiteral("%1 weren't converted").arg(core::fmt::countOf(l.size(), q("file"), q("files"))); }

}  // namespace

QString filmTitle(const QString& path)
{
    const QString name = path.section(QLatin1Char('/'), -1);
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    return dot > 0 && name.size() - dot <= 6 ? name.left(dot) : name;
}

// ---------------------------------------------------------------------------------------------------------------

NoteBox::NoteBox()
{
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(12);
    m_sign = new QLabel;
    m_text = new QLabel;
    m_text->setWordWrap(true);
    m_text->setTextFormat(Qt::PlainText);
    m_text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    h->addWidget(m_sign, 0, Qt::AlignTop);
    h->addWidget(m_text, 1);
}

QString NoteBox::text() const { return m_text->text(); }

void NoteBox::say(const QString& text, const QString& tone, const QString& sign)
{
    m_tone = tone;
    m_text->setText(text);
    m_sign->setPixmap(icons::pixmap(sign, dash::tone(QApplication::palette(), tone), 18, devicePixelRatioF()));
    update();
}

void NoteBox::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QColor line = dash::tone(palette(), m_tone), ground = line;
    line.setAlphaF(0.45f);
    ground.setAlphaF(0.10f);
    p.setPen(QPen(line, 1));
    p.setBrush(ground);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
}

// ---------------------------------------------------------------------------------------------------------------
// The window

ConvertDialog::ConvertDialog(ConvertJobs& jobs, JellyfinClient* jelly, Settings& s, const QList<Finding>& l, QWidget* parent)
    : AskDialog(l.size() == 1 ? QStringLiteral("Convert %1?").arg(filmTitle(l.first().path)) : QStringLiteral("Convert %1 Files?").arg(core::fmt::count(l.size())),
                l.size() == 1 ? q("Convert") : QStringLiteral("Convert %1").arg(core::fmt::count(l.size())), parent),
      m_jobs(jobs), m_jelly(jelly), m_s(s)
{
    for (const Finding& f : l) m_all << One{f, {}, {}};
    m_main = new QWidget;
    auto* v = new QVBoxLayout(m_main);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(12);
    const bool one = m_all.size() == 1;
    const int width = qMin(one ? 720 : 860, parent ? int(parent->window()->width() * 0.92) : 860);
    if (one) {
        m_table = cells(this, {QString(), q("Now"), q("After")}, &m_model);
        m_table->setAccessibleName(q("The File Now and After"));
        for (const char* name : {"File", "Video", "Sound", "Plays on Most Devices", "Size"}) {
            QList<QStandardItem*> row{pagetable::cell(q(name)), pagetable::cell({}), pagetable::cell({})};
            row.first()->setData(q("muted"), pagetable::kToneRole);
            m_model->appendRow(row);
        }
        m_model->item(0, 1)->setText(l.first().path.section(QLatin1Char('/'), -1));
        m_model->item(0, 1)->setToolTip(l.first().path);
    } else {
        m_table = cells(this, {q("File"), q("Now"), q("After"), q("Size")}, &m_model);
        m_table->setAccessibleName(q("Files That Will Be Converted"));
        const auto nameOf = [](const One& o) { return o.of.path.section(QLatin1Char('/'), -1); };
        for (const One& o : std::as_const(m_all)) {
            // Two of one name: the folders tell them apart.
            const bool twice = std::count_if(m_all.cbegin(), m_all.cend(), [&](const One& x) { return nameOf(x) == nameOf(o); }) > 1;
            QList<QStandardItem*> row{pagetable::cell(twice ? QStringLiteral("%1/%2").arg(o.of.path.section(QLatin1Char('/'), -2, -2), nameOf(o)) : nameOf(o)), pagetable::cell({}), pagetable::cell({}), pagetable::cell({})};
            for (QStandardItem* i : std::as_const(row)) i->setToolTip(o.of.path);
            m_model->appendRow(row);
        }
    }
    ListColumns c;
    c.key = one ? q("library_check_convert") : q("library_check_convert_all");
    c.widths = one ? QList<int>{170, 250, 260} : QList<int>{330, 170, 150, 160};
    c.least = one ? QList<int>{0, 150, 150} : QList<int>{160, 110, 110, 0};
    c.fill = one ? 2 : 0;
    c.fillMin = 150;
    c.sortColumn = -1;
    m_table->setColumns(c, &m_s.listStates[c.key], &m_s.tablesKeepWidths);
    m_table->setSortingEnabled(false);
    if (one) m_table->setFocusPolicy(Qt::NoFocus);
    v->addWidget(m_table, 1);
    m_notes = new QLabel;
    m_notes->setObjectName(q("muted"));
    m_notes->setWordWrap(true);
    m_notes->hide();
    v->addWidget(m_notes);

    auto* row = new QHBoxLayout;
    row->setSpacing(12);
    auto* label = new QLabel(q("Server Load"));
    m_load = new QComboBox;
    m_load->setAccessibleName(label->text());
    m_load->setToolTip(q("How hard the server may work on it. Everything else there goes first."));
    for (const Load x : {Load::Quarter, Load::Half, Load::Whole}) m_load->addItem(loadText(x), int(x));
    m_load->setCurrentIndex(qBound(0, m_s.checkLoad, 2));
    label->setBuddy(m_load);
    m_time = new QLabel;
    m_time->setObjectName(q("muted"));
    m_time->setWordWrap(true);
    row->addWidget(label);
    row->addWidget(m_load);
    row->addWidget(m_time, 1);
    v->addLayout(row);
    m_note = new NoteBox;
    v->addWidget(m_note);
    body()->addWidget(m_main, 1);
    m_foot = new QLabel;
    m_foot->setObjectName(q("muted"));
    m_foot->setWordWrap(true);
    foot()->insertWidget(0, m_foot, 100);

    const int high = m_table->verticalHeader()->defaultSectionSize(), room = parent ? parent->window()->height() - 330 : 600;
    const int rows = one ? int(m_model->rowCount()) : qBound(2, qMin(int(m_all.size()), room / high), 12);
    m_table->setMinimumHeight(rows * high + m_table->horizontalHeader()->sizeHint().height() + 8);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    resize(width, minimumSizeHint().height());

    connect(m_load, &QComboBox::currentIndexChanged, this, [this] {
        m_s.checkLoad = m_load->currentIndex();
        showState();
        m_soon.start(400);
    });
    m_soon.setSingleShot(true);
    connect(&m_soon, &QTimer::timeout, this, &ConvertDialog::measure);
    connect(&m_jobs, &ConvertJobs::changed, this, &ConvertDialog::showState);
    showState();
    QTimer::singleShot(0, this, [this] { if (!m_sample) askHost(); });
}

Load ConvertDialog::load() const { return Load(qBound(0, m_load->currentIndex(), 2)); }
QString ConvertDialog::timeLine() const { return m_time->text(); }

QString ConvertDialog::value(const QString& fact, bool after) const
{
    for (int r = 0; r < m_model->rowCount(); ++r)
        if (m_model->item(r, 0)->text() == fact) return m_model->item(r, after ? 2 : 1)->text();
    return {};
}

void ConvertDialog::askHost()
{
    m_jobs.askHost([self = QPointer<ConvertDialog>(this)](const Host& h, const QString& problem) {
        if (!self) return;
        self->m_problem = problem;
        self->m_host = h;
        if (!problem.isEmpty()) return self->showState();
        if (!h.problem.isEmpty()) return self->needTool();
        self->askNext();
        self->lookWhoWatches();
    });
}

// Nothing is installed from here: what is missing, the command for it, and a look whether it is there now.
void ConvertDialog::needTool()
{
    m_main->hide();
    m_foot->hide();
    setWindowTitle(q("Something Is Missing on the Server"));
    say(m_host.problem);
    if (!m_host.advice.isEmpty()) {
        say(q("This installs it. Type it in the Terminal of the Files page:"), true);
        command(m_host.advice);
    }
    okButton()->hide();
    if (auto* box = findChild<QDialogButtonBox*>()) box->button(QDialogButtonBox::Cancel)->setText(q("Close"));
    adjustSize();
}

void ConvertDialog::askNext()
{
    for (int i = 0; i < m_all.size(); ++i) {
        if (m_all.at(i).asked) continue;
        showState();
        return m_jobs.probe(m_host, m_all.at(i).of.path, [self = QPointer<ConvertDialog>(this), i](const Probe& p, const QString& problem) {
            if (!self) return;
            self->took(i, p, problem);
            if (problem.isEmpty()) self->askNext();
        });
    }
    allAsked();
}

void ConvertDialog::took(int i, const Probe& p, const QString& problem)
{
    if (!problem.isEmpty()) {
        m_problem = problem;
        return showState();
    }
    One& o = m_all[i];
    o.asked = true;
    o.probe = p;
    o.plan = plan(p, o.of.path, m_host, m_jobs.nextId());
    if (o.plan.problem.isEmpty() && m_jobs.isTaken(o.of.path)) o.plan.problem = q("It is being converted already.");
    if (m_all.size() == 1) showFacts();
    else showRow(i);
}

void ConvertDialog::allAsked()
{
    m_ready = true;
    showState();
    measure();
}

QList<ConvertJobs::Order> ConvertDialog::orders() const
{
    QList<ConvertJobs::Order> l;
    for (const One& o : m_all) {
        if (!o.asked || !o.plan.problem.isEmpty()) continue;
        Job j;
        j.id = o.plan.half.section(QLatin1Char('.'), -2, -2);
        j.title = filmTitle(o.of.path);
        j.path = o.plan.path;
        j.half = o.plan.half;
        j.next = o.plan.next;
        j.item = o.of.item;
        for (const core::check::Version& v : o.of.versions)
            if (v.paths.contains(o.of.path)) j.version = v.item;
        j.jellyfin = m_jelly ? m_jelly->info().id : QString();
        j.seconds = o.plan.seconds;
        j.size = o.probe.size;
        j.most = o.plan.most;
        j.added = QDateTime::currentDateTime();
        j.finding = o.of.toJson();
        l << ConvertJobs::Order{o.plan, j};
    }
    return l;
}

void ConvertDialog::showFacts()
{
    const Plan& p = m_all.first().plan;
    QStringList notes;
    if (!p.facts.isEmpty()) {
        m_model->removeRows(0, m_model->rowCount());
        for (const Fact& f : p.facts) {
            QList<QStandardItem*> row{pagetable::cell(f.name), pagetable::cell(f.now), pagetable::cell(f.after)};
            row[0]->setData(q("muted"), pagetable::kToneRole);
            row[1]->setToolTip(f.now);
            row[2]->setToolTip(f.after);
            if (f.good) row[2]->setData(q("ok"), pagetable::kStateRole);
            m_model->appendRow(row);
            if (!f.note.isEmpty()) notes << f.note;
        }
    }
    m_notes->setText(notes.join(QLatin1Char(' ')));
    m_notes->setVisible(!notes.isEmpty());
    const int need = int(m_model->rowCount()) * m_table->verticalHeader()->defaultSectionSize() + m_table->horizontalHeader()->sizeHint().height() + 8;
    if (need > m_table->minimumHeight()) m_table->setMinimumHeight(need);
}

void ConvertDialog::showRow(int i)
{
    const Plan& p = m_all.at(i).plan;
    const auto of = [&p](const char* name, bool after) {
        for (const Fact& f : p.facts)
            if (f.name == QLatin1String(name)) return after ? f.after : f.now;
        return QString();
    };
    QStringList now, after;
    for (const char* name : {"Video", "Sound"}) {
        const QString a = of(name, false), b = of(name, true);
        if (a.isEmpty()) continue;
        now << a.section(q(", "), 0, 0);
        if (b != q("As it is")) after << b.section(q(", "), 0, 0);
    }
    if (after.isEmpty()) after << p.next.section(QLatin1Char('.'), -1).toUpper();
    QStandardItem *b = m_model->item(i, 1), *c = m_model->item(i, 2), *d = m_model->item(i, 3);
    b->setText(now.isEmpty() ? codecsText(m_all.at(i).probe) : now.join(q(", ")));
    if (p.problem.isEmpty()) {
        c->setText(after.join(q(", ")));
        c->setData(q("ok"), pagetable::kStateRole);
        d->setText(core::fmt::size(m_all.at(i).probe.size) + q(" → ") + core::fmt::size(p.about));
        QStringList tip;
        for (const Fact& f : p.facts) tip << QStringLiteral("%1: %2 → %3").arg(f.name, f.now, f.after) + (f.note.isEmpty() ? QString() : q("  ") + f.note);
        c->setToolTip(tip.join(QLatin1Char('\n')));
    } else {
        c->setText(q("Stays as It Is"));
        c->setData(q("muted"), pagetable::kToneRole);
        c->setToolTip(p.problem);
        d->setText(core::fmt::size(m_all.at(i).of.size));
    }
    // Why some stay as they are, under the list: the first ones by name.
    QStringList why;
    int more = 0;
    for (const One& o : std::as_const(m_all)) {
        if (!o.asked || o.plan.problem.isEmpty()) continue;
        if (why.size() < 3) why << QStringLiteral("%1: %2").arg(filmTitle(o.of.path), o.plan.problem);
        else ++more;
    }
    if (more > 0) why << QStringLiteral("%1 more stay as they are. The tip in the list says why.").arg(core::fmt::count(more));
    m_notes->setText(why.join(QLatin1Char('\n')));
    m_notes->setVisible(!why.isEmpty());
}

// How long: a few seconds of the first film whose picture is made anew are tried; the others by their size on the screen.
void ConvertDialog::measure()
{
    const int at = m_load->currentIndex();
    if (!m_ready || m_measuring || m_speeds.contains(at)) return;
    const One* tried = nullptr;
    for (const One& o : std::as_const(m_all))
        if (o.asked && o.plan.problem.isEmpty() && (!tried || (o.plan.video && !tried->plan.video))) tried = &o;
    if (!tried) return;
    if (m_sample) {
        m_speeds.insert(at, m_sampleSpeed * (at + 1));
        return showState();
    }
    m_measuring = true;
    showState();
    m_jobs.tryOut(m_host, tried->plan, load(), [self = QPointer<ConvertDialog>(this), at](double speed) {
        if (!self) return;
        self->m_measuring = false;
        self->m_speeds.insert(at, speed);
        self->showState();
        self->measure();                                              // (another load was chosen meanwhile)
    });
}

void ConvertDialog::lookWhoWatches()
{
    if (!m_jelly || m_jelly->state() != JellyfinClient::Ready || !m_jelly->isAdmin()) return;
    m_jelly->get(q("/Sessions"), {{q("ActiveWithinSeconds"), q("960")}}, [self = QPointer<ConvertDialog>(this)](const JellyfinClient::Answer& a) {
        if (!self || !a.ok()) return;
        for (const core::jelly::Session& s : core::jelly::parseSessions(a.json()))
            for (const One& o : std::as_const(self->m_all)) self->m_watched = self->m_watched || (s.on && s.item.id == o.of.item && !o.of.item.isEmpty());
        self->showState();
    }, 8000);
}

void ConvertDialog::showState()
{
    const bool one = m_all.size() == 1;
    int asked = 0, can = 0;
    qint64 about = 0, free = -1;
    double seconds = 0;                                               // of the film that was tried, for all of them
    const One* tried = nullptr;
    const auto area = [](const One& o) {
        double a = 0;
        for (const Stream& s : o.probe.streams)
            if (s.type == QLatin1String("video") && !s.cover) a = qMax(a, double(s.width) * s.height);
        return qMax(1.0, a);
    };
    QHash<QString, QPair<qint64, qint64>> drives;                     // what is needed and what is free, by the drive
    for (const One& o : std::as_const(m_all)) {
        asked += o.asked;
        if (!o.asked || !o.plan.problem.isEmpty()) continue;
        ++can;
        about += o.plan.about;
        free = o.probe.free;
        auto& d = drives[o.plan.was.section(QLatin1Char(' '), -1).section(QLatin1Char(':'), 0, 0)];
        d.first += o.plan.about;
        d.second = o.probe.free;
        if (!tried || (o.plan.video && !tried->plan.video)) tried = &o;
    }
    if (tried)
        for (const One& o : std::as_const(m_all))
            if (o.asked && o.plan.problem.isEmpty()) seconds += o.plan.seconds * (o.plan.video == tried->plan.video ? area(o) / area(*tried) : o.plan.video ? 10 : 0.1);

    // Why it can't be started
    QString why = m_problem, tone = q("err");
    if (why.isEmpty() && m_ready && can == 0) {
        why = one ? m_all.first().plan.problem : q("None of them can be converted. The list says why.");
        tone = q("warn");
    }
    if (why.isEmpty() && m_ready)
        for (const auto& [need, room] : std::as_const(drives))
            if (!one && room >= 0 && need > room) {
                why = QStringLiteral("There isn't enough room for all of them: about %1 are needed, as the old files stay in the Trash, and %2 are free. Choose fewer.").arg(core::fmt::size(need), core::fmt::size(room));
                tone = q("warn");
            }
    const QString locked = m_sample ? QString() : ReadOnly::why(m_jobs.server());
    if (!locked.isEmpty()) {
        why = locked;
        tone = q("warn");
    }
    if (!why.isEmpty()) m_note->say(why, tone, q("info"));
    else m_note->say((one ? q("The old file goes to the Trash only after the new one was checked.") : q("Each old file goes to the Trash only after the new one was checked."))
                     + (m_watched ? (one ? q(" Somebody is watching it right now: that comes first.") : q(" Somebody is watching one of them right now: that comes first.")) : QString()));

    // The time and the room
    QString text;
    const auto roomText = [&] { return free >= 0 && drives.size() == 1 ? QStringLiteral("%1 are free").arg(core::fmt::size(free)) : QString(); };
    if (!m_ready && m_problem.isEmpty()) {
        text = one ? QStringLiteral("Looking at the file…") : QStringLiteral("Looking at file %1 of %2…").arg(asked + 1 > m_all.size() ? int(m_all.size()) : asked + 1).arg(m_all.size());
    } else if (can > 0 && why.isEmpty()) {
        const double speed = m_speeds.value(m_load->currentIndex(), -1);
        const QString took = speed > 0 ? timeText(seconds / speed) + (one ? QString() : q(" for all of them")) : QString();
        text = QStringList{m_measuring || speed < 0 ? q("Finding out how long it takes…") : took, roomText()}.join(m_measuring || speed < 0 ? q("  ") : took.isEmpty() || roomText().isEmpty() ? QString() : q(", "));
    }
    m_time->setText(text.trimmed());
    const int before = m_jobs.active();
    m_foot->setText(before > 0 ? QStringLiteral("%1 before it. Keeps running when Packrat is closed.").arg(before == 1 ? q("One is") : QStringLiteral("%1 are").arg(before)) : q("Keeps running when Packrat is closed."));
    m_load->setEnabled(m_problem.isEmpty() && (can > 0 || !m_ready));
    if (!one) okButton()->setText(m_ready && can > 0 && can < m_all.size() ? QStringLiteral("Convert %1 of Them").arg(can) : QStringLiteral("Convert %1").arg(core::fmt::count(m_all.size())));
    setReady(m_ready && can > 0 && why.isEmpty(), !why.isEmpty() ? why : one ? q("The file is still being looked at.") : q("The files are still being looked at."));
}

void ConvertDialog::showSample(const Host& h, const QList<Probe>& l, double speed)
{
    m_sample = true;
    m_sampleSpeed = speed;
    m_host = h;
    for (int i = 0; i < m_all.size(); ++i) took(i, l.value(i), {});
    allAsked();
}

// ---------------------------------------------------------------------------------------------------------------
// The strip

ConvertStrip::ConvertStrip(ConvertJobs& jobs, QWidget* parent) : QWidget(parent), m_jobs(jobs)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    const auto frame = [v] {
        auto* f = new QFrame;
        f->setObjectName(q("card"));
        auto* h = new QHBoxLayout(f);
        h->setContentsMargins(14, 9, 10, 9);
        h->setSpacing(10);
        v->addWidget(f);
        return f;
    };
    m_now = frame();
    auto* h = static_cast<QHBoxLayout*>(m_now->layout());
    auto* two = new QVBoxLayout;
    two->setSpacing(1);
    m_title = new ElideLabel;
    m_title->setObjectName(q("value"));
    m_about = new ElideLabel;
    m_about->setObjectName(q("muted"));
    two->addWidget(m_title);
    two->addWidget(m_about);
    m_bar = new QProgressBar;
    m_bar->setTextVisible(false);
    m_bar->setFixedWidth(180);
    m_bar->setAccessibleName(q("How Far the Conversion Is"));
    m_waiting = new QPushButton;
    m_pause = new QPushButton(q("Pause"));
    m_stop = new QPushButton(q("Stop…"));
    m_stop->setAccessibleName(q("Stop Converting"));
    h->addLayout(two, 1);
    h->addWidget(m_bar);
    h->addWidget(m_waiting);
    h->addWidget(m_pause);
    h->addWidget(m_stop);
    m_bad = frame();
    auto* b = static_cast<QHBoxLayout*>(m_bad->layout());
    auto* words = new QVBoxLayout;
    words->setSpacing(1);
    m_badTitle = new QLabel;
    m_badTitle->setProperty("tone", q("err"));
    m_badTitle->setTextFormat(Qt::PlainText);
    m_badTitle->setWordWrap(true);
    m_badWhy = new QLabel;
    m_badWhy->setObjectName(q("muted"));
    m_badWhy->setTextFormat(Qt::PlainText);
    m_badWhy->setWordWrap(true);
    m_badWhy->setTextInteractionFlags(Qt::TextSelectableByMouse);
    words->addWidget(m_badTitle);
    words->addWidget(m_badWhy);
    m_why = new QPushButton(q("Show Why…"));
    m_close = new QPushButton(q("Close"));
    m_close->setAccessibleName(q("Close the Message"));
    b->addLayout(words, 1);
    b->addWidget(m_why);
    b->addWidget(m_close);
    connect(m_pause, &QPushButton::clicked, this, &ConvertStrip::press);
    connect(m_stop, &QPushButton::clicked, this, [this] { if (const State* s = m_jobs.current()) emit stopWanted(*s); });
    connect(m_waiting, &QPushButton::clicked, this, &ConvertStrip::showWaiting);
    connect(m_why, &QPushButton::clicked, this, [this] { emit whyWanted(failed()); });
    connect(m_close, &QPushButton::clicked, this, &ConvertStrip::dismissFailed);
    connect(&m_jobs, &ConvertJobs::changed, this, &ConvertStrip::refresh);
    refresh();
}

QString ConvertStrip::title() const { return m_now->isHidden() ? QString() : m_title->text(); }
QString ConvertStrip::about() const { return m_now->isHidden() ? QString() : m_about->text(); }
QString ConvertStrip::failedText() const { return m_bad->isHidden() ? QString() : m_badTitle->text() + QLatin1Char('\n') + m_badWhy->text(); }

QList<State> ConvertStrip::failed() const
{
    QList<State> l;
    for (const State& s : m_jobs.jobs())
        if (s.step == Step::Failed && !m_closed.contains(s.job.id)) l << s;
    return l;
}

void ConvertStrip::dismissFailed()
{
    QStringList ids;
    for (const State& s : failed()) {
        ids << s.job.id;
        m_closed.insert(s.job.id);
    }
    m_jobs.forget(ids);
    refresh();
}

void ConvertStrip::press()
{
    const State* s = m_jobs.current();
    if (!s || m_asking) return;
    m_asking = true;
    const auto then = [self = QPointer<ConvertStrip>(this)](const QString& problem) {
        if (!self) return;
        self->m_asking = false;
        self->refresh();
        if (!problem.isEmpty()) emit self->problem(problem);
    };
    if (s->step == Step::Ready) m_jobs.exchange(s->job.id, then);
    else m_jobs.pause(s->job.id, !s->paused, then);
    refresh();
}

void ConvertStrip::showWaiting()
{
    auto* m = new PopMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    for (const State& s : m_jobs.waiting()) {
        const QString name = PopMenu::plain(s.job.title);
        m->add(q("minus"), s.step == Step::Waiting ? QStringLiteral("Don't Convert %1").arg(name) : QStringLiteral("Stop %1…").arg(name), [this, s] { emit stopWanted(s); });
    }
    m->popup(m_waiting->mapToGlobal(QPoint(0, m_waiting->height() + 2)));
}

void ConvertStrip::refresh()
{
    const bool was = !isHidden();
    const State* s = m_jobs.current();
    const QList<State> bad = failed();
    m_now->setVisible(s);
    m_bad->setVisible(!bad.isEmpty());
    if (s) {
        const int waiting = int(m_jobs.waiting().size());
        const double share = s->share();
        QStringList about;
        if (m_jobs.isLost()) {
            about << QStringLiteral("%1 doesn't answer at the moment. It goes on there.").arg(m_jobs.server());
        } else if (s->step == Step::Converting) {
            if (share >= 0) about << core::fmt::percent(qMin(99, int(share * 100)));
            if (s->paused) about << q("paused");
            else if (s->left() >= 0) about << QStringLiteral("%1 left").arg(timeText(double(s->left())).replace(q("About"), q("about")));
            else about << q("just started");
        } else {
            about << stepText(*s);
        }
        m_title->setText(QStringLiteral("%1 %2").arg(s->step == Step::Waiting ? q("Waiting to Convert") : s->paused ? q("Paused:") : s->step == Step::Ready ? q("Converted") : q("Converting"), s->job.title));
        m_title->setToolTip(s->job.path);
        m_about->setText(about.join(q("  ·  ")));
        m_about->setToolTip(m_about->text());
        m_bar->setRange(0, share < 0 ? 0 : 1000);
        if (share >= 0) m_bar->setValue(int(share * 1000));
        m_waiting->setVisible(waiting > 0);
        m_waiting->setText(QStringLiteral("%1 Waiting").arg(waiting));
        m_waiting->setToolTip(q("They have their turn one after the other. A click takes one of them out."));
        const QString locked = ReadOnly::why(m_jobs.server());
        const bool ready = s->step == Step::Ready;
        const QString off = !locked.isEmpty() ? locked : m_jobs.isLost() ? q("The server doesn't answer at the moment.") : m_asking ? q("Something is still being done.") : QString();
        m_pause->setText(ready ? q("Exchange Now") : s->paused ? q("Resume") : q("Pause"));
        m_pause->setVisible(s->step == Step::Converting || (ready && (s->blind || s->watched)));
        m_pause->setEnabled(off.isEmpty());
        m_pause->setToolTip(!off.isEmpty() ? off : ready ? q("The new file takes the old one's place now. Whoever is watching the film may have to start it again.") : s->paused ? QString() : q("The server rests until it goes on. What is done so far stays."));
        const bool last = s->step == Step::Exchanging;
        m_stop->setEnabled(off.isEmpty() && !last);
        m_stop->setToolTip(!off.isEmpty() ? off : last ? q("It ends automatically in a moment.") : q("The film stays as it is, and the half new file is taken away."));
    }
    if (!bad.isEmpty()) {
        m_badTitle->setText(failTitle(bad));
        m_badWhy->setText(bad.size() == 1 ? failText(bad.first()) : q("The old files are as they were."));
        m_why->setVisible(bad.size() > 1);
    }
    setVisible(m_shown && (s || !bad.isEmpty()));
    if (was != !isHidden()) emit wentAway();
}

void ConvertStrip::setShown(bool on)
{
    m_shown = on;
    refresh();
}

void ConvertStrip::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    m_bar->setVisible(width() > 720);                                 // (the percentage says it too)
}

}  // namespace librarycheck
