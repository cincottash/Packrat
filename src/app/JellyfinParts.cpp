#include "JellyfinParts.h"

#include "Cards.h"
#include "DashParts.h"
#include "FileIcons.h"
#include "MenuHelp.h"
#include "TailscaleDialogs.h"
#include "VpnParts.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QShortcut>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using namespace core::jelly;
using namespace pagetable;

namespace jellyparts {

QPushButton* button(QLayout* into, const QString& text, std::function<void()> run, const char* look, const QString& tip)
{
    auto* b = new QPushButton(text);
    b->setObjectName(QLatin1String(look));
    b->setToolTip(tip);
    into->addWidget(b);
    if (run) QObject::connect(b, &QPushButton::clicked, b, std::move(run));
    return b;
}

void roomFor(QPushButton* b, const QStringList& texts)
{
    const QString now = b->text();
    b->ensurePolished();
    int w = 0;
    for (const QString& t : texts) {
        b->setText(t);
        w = qMax(w, b->sizeHint().width());
    }
    b->setText(now);
    b->setMinimumWidth(w);
}

void tint(QLabel* l, const QString& tone)
{
    const QString look = tone.isEmpty() ? QStringLiteral("muted") : QString();
    if (l->objectName() == look && l->property("tone").toString() == tone) return;
    l->setObjectName(look);
    l->setProperty("tone", tone);
    l->style()->unpolish(l);
    l->style()->polish(l);
}

void may(QWidget* w, const QString& whyNot, const QString& usual)
{
    w->setEnabled(whyNot.isEmpty());
    w->setToolTip(whyNot.isEmpty() ? usual : whyNot);
}

QAction* add(QMenu* m, const QString& text, const QString& whyNot, std::function<void()> run, const QString& tip)
{
    QAction* a = m->addAction(text, m, std::move(run));
    menus::setAvailable(a, whyNot.isEmpty(), whyNot, tip);
    return a;
}

QLabel* text(const QString& t, const char* look)
{
    auto* l = new QLabel(t);
    l->setObjectName(QLatin1String(look));
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    return l;
}

// ---------------------------------------------------------------------------------------------------------------
// The list

List::List(Settings& s, const Shape& shape, QWidget* parent) : QWidget(parent), m_s(s)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    if (!shape.search.isEmpty() || !shape.shows.isEmpty()) {
        m_top = new QHBoxLayout;
        m_top->setSpacing(8);
        if (!shape.search.isEmpty()) {
            m_search = new QLineEdit;
            m_search->setPlaceholderText(shape.search);
            m_search->setClearButtonEnabled(true);
            m_search->setMinimumWidth(120);
            m_search->setMaximumWidth(420);
            m_top->addWidget(m_search, 10);
        }
        if (!shape.shows.isEmpty()) {
            m_show = new QComboBox;
            for (const auto& one : shape.shows) m_show->addItem(one.first, one.second);
            m_top->addWidget(m_show);
        }
        m_top->addStretch(1);
        v->addLayout(m_top);
    }
    m_filter = new RowFilter(this);
    m_table = pagetable::table(this, shape.headers, &m_model, m_filter);
    m_table->setItemDelegate(new RowDelegate(m_table, m_s, shape.kinds));
    m_table->setProperty("sentence", shape.sentence);
    m_table->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    ListColumns columns = shape.columns;
    columns.key = shape.key;
    if (columns.fill < 0) columns.fill = 0;
    m_table->setColumns(columns, &m_s.listStates[shape.key], &m_s.tablesKeepWidths);
    m_table->setMinimumHeight(80);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_empty = new EmptyText(m_table);
    v->addWidget(m_table, 1);
    if (!shape.kinds.isEmpty() && shape.kinds.last() == RowDelegate::Menu) m_dots = int(shape.kinds.size()) - 1;

    const auto look = [this] {
        m_filter->look(m_search ? m_search->text().trimmed() : QString(), m_show ? m_show->currentData().toString() : QStringLiteral("all"));
        m_empty->show(m_model->rowCount() ? QStringLiteral("Nothing matches.") : m_none, m_filter->rowCount() == 0);
    };
    if (m_search) connect(m_search, &QLineEdit::textChanged, this, look);
    if (m_show) connect(m_show, &QComboBox::currentIndexChanged, this, look);
    connect(m_table, &ListTable::columnsChanged, this, &List::settingsChanged);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& p) { popup(m_table->rowAt(p.y()), m_table->viewport()->mapToGlobal(p)); });
    connect(m_table, &QAbstractItemView::clicked, this, [this](const QModelIndex& i) {
        emit clicked(i.siblingAtColumn(0).data(kIdRole).toString(), i.column());
        if (i.column() != m_dots) return;
        const QRect r = m_table->visualRect(i);
        popup(i.row(), m_table->viewport()->mapToGlobal(QPoint(r.left(), r.bottom())));
    });
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& i) {
        if (i.column() != m_dots) emit opened(i.siblingAtColumn(0).data(kIdRole).toString());
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling || chosen() == m_last) return;
        m_last = chosen();
        emit chosenChanged();
    });
    for (const Qt::Key key : {Qt::Key_F2, Qt::Key_Delete}) {
        auto* s = new QShortcut(QKeySequence(key), m_table);
        s->setContext(Qt::WidgetShortcut);
        connect(s, &QShortcut::activated, this, [this, key] {
            const auto& run = key == Qt::Key_F2 ? rename : remove;
            if (run && !chosen().isEmpty()) run(chosen());
        });
    }
}

void List::popup(int row, const QPoint& at)
{
    if (row < 0 || !menuFor) return;
    m_table->selectRow(row);
    QMenu* m = menuFor(m_table->model()->index(row, 0).data(kIdRole).toString());
    if (!m) return;
    m->setToolTipsVisible(true);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->popup(at);
}

QList<QStandardItem*> List::row(const QString& id, const QString& name, const QStringList& chips, const QString& under, const QStringList& states, const QString& found)
{
    QStandardItem* it = pagetable::cell(name);
    it->setData(id, kIdRole);
    it->setData(states, kStateRole);
    it->setData(chips, kMoreRole);
    it->setData(under, kUnderRole);
    it->setData(QStringList{name, under, found}.join(QLatin1Char(' ')), kTextRole);
    if (!under.isEmpty()) it->setToolTip(name + QLatin1Char('\n') + under);
    return {it};
}

QStandardItem* List::cell(const QString& text, const QVariant& sort, const QString& more)
{
    QStandardItem* it = pagetable::cell(text, sort);
    it->setData(more, kMoreRole);
    return it;
}

QStandardItem* List::dots()
{
    auto* it = new QStandardItem;
    it->setToolTip(QStringLiteral("What can be done with it"));
    return it;
}

void List::put(const QList<QList<QStandardItem*>>& rows, const QString& none)
{
    m_filling = true;
    refill(m_table, m_model, rows);
    m_none = none;
    m_empty->show(m_model->rowCount() ? QStringLiteral("Nothing matches.") : none, m_filter->rowCount() == 0);
    m_filling = false;
    if (chosen() == m_last) return;
    m_last = chosen();
    emit chosenChanged();
}

QString List::chosen() const
{
    const QStringList ids = selectedIds(m_table);
    return ids.size() == 1 ? ids.first() : QString();
}

void List::choose(const QString& id)
{
    selectId(m_table, id);
    if (chosen() == id && m_table->currentIndex().isValid()) m_table->scrollTo(m_table->currentIndex());
}

void List::chooseFirst()
{
    if (m_table->model()->rowCount() > 0) choose(m_table->model()->index(0, 0).data(kIdRole).toString());
}

void List::focusSearch()
{
    if (!m_search) return m_table->setFocus();
    m_search->setFocus();
    m_search->selectAll();
}

void List::searchFor(const QString& text)
{
    if (m_show) m_show->setCurrentIndex(0);
    if (m_search) m_search->setText(text);
}

// ---------------------------------------------------------------------------------------------------------------
// The form

QJsonValue at(const QJsonObject& o, const QString& path)
{
    const qsizetype dot = path.indexOf(QLatin1Char('.'));
    return dot < 0 ? o.value(path) : at(o.value(path.left(dot)).toObject(), path.mid(dot + 1));
}

void setAt(QJsonObject& o, const QString& path, const QJsonValue& v)
{
    const qsizetype dot = path.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        o[path] = v;
        return;
    }
    QJsonObject inner = o.value(path.left(dot)).toObject();
    setAt(inner, path.mid(dot + 1), v);
    o[path.left(dot)] = inner;
}

vpnparts::SwitchLine* switchLine(const QString& title, const QString& note)
{
    auto* s = new vpnparts::SwitchLine(title, note);
    s->layout()->setContentsMargins(0, 0, 0, 0);
    return s;
}

Form::Form(const QList<Field>& fields, QWidget* parent) : QWidget(parent), m_fields(fields)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    auto* in = new QWidget;
    auto* g = new QVBoxLayout(in);
    g->setContentsMargins(0, 2, 8, 4);
    g->setSpacing(13);
    for (const Field& f : fields) {
        if (f.type == Field::Switch) {
            auto* s = switchLine(f.title, f.note);
            g->addWidget(s);
            m_editors.insert(f.key, s);
            connect(s, &vpnparts::SwitchLine::switched, this, &Form::edited);
            continue;
        }
        QWidget* w = nullptr;
        if (f.type == Field::Text || f.type == Field::Secret || f.type == Field::Number) {
            auto* e = new QLineEdit;
            e->setPlaceholderText(f.hint);
            if (f.type == Field::Secret) e->setEchoMode(QLineEdit::Password);
            if (f.type == Field::Number) e->setValidator(new QIntValidator(f.least, f.most, e));
            connect(e, &QLineEdit::textEdited, this, &Form::edited);
            w = e;
        } else if (f.type == Field::Choice) {
            auto* c = new QComboBox;
            for (const auto& one : f.choices) c->addItem(one.first, one.second);
            connect(c, &QComboBox::activated, this, &Form::edited);
            w = c;
        } else if (f.type == Field::Ticks) {
            w = new QWidget;
            auto* grid = new QGridLayout(w);
            grid->setContentsMargins(0, 2, 0, 0);
            grid->setHorizontalSpacing(18);
            grid->setVerticalSpacing(6);
            int widest = 0;
            for (int i = 0; i < f.choices.size(); ++i) {
                auto* c = new QCheckBox(f.choices.at(i).first);
                c->setProperty("value", f.choices.at(i).second);
                connect(c, &QCheckBox::clicked, this, &Form::edited);
                grid->addWidget(c, i / 3, i % 3);
                c->ensurePolished();
                widest = qMax(widest, c->sizeHint().width());
            }
            for (int i = 0; i < 3; ++i) grid->setColumnMinimumWidth(i, widest);
            grid->setColumnStretch(3, 1);
        } else {
            auto* t = new QPlainTextEdit;
            t->setPlaceholderText(f.hint);
            t->setFixedHeight(t->fontMetrics().height() * 3 + 22);
            t->setTabChangesFocus(true);
            if (f.type == Field::Words) t->setProperty("words", true);   // (a list of addresses is easier to read in the log's font)
            connect(t, &QPlainTextEdit::textChanged, this, &Form::edited);
            w = t;
        }
        w->setAccessibleName(f.title);
        auto* words = new QVBoxLayout;
        words->setSpacing(1);
        words->addWidget(text(f.title));
        if (!f.note.isEmpty()) words->addWidget(text(f.note, "muted"));
        if (f.type == Field::Lines || f.type == Field::Words || f.type == Field::Code || f.type == Field::Ticks) {
            words->setSpacing(4);
            words->addWidget(w);
            g->addLayout(words);
        } else {
            auto* h = new QHBoxLayout;
            h->setSpacing(16);
            h->addLayout(words, 5);
            w->setMinimumWidth(150);
            w->setMaximumWidth(380);
            h->addWidget(w, 4, Qt::AlignVCenter);
            g->addLayout(h);
        }
        m_editors.insert(f.key, w);
    }
    g->addStretch(1);
    v->addWidget(dash::scrolled(in), 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_save = button(row, QStringLiteral("Save"), [this] { emit saveWanted(); }, "primary");
    m_undo = button(row, QStringLiteral("Undo"), [this] { undo(); });
    // (a click leaves the keys in the field: the button is greyed right after it, and they would jump to the next card)
    m_save->setFocusPolicy(Qt::TabFocus);
    m_undo->setFocusPolicy(Qt::TabFocus);
    m_said = text(QString(), "muted");
    row->addWidget(m_said, 1);
    v->addLayout(row);
    edited();
}

QList<QCheckBox*> Form::ticksOf(QWidget* w) { return w->findChildren<QCheckBox*>(QString(), Qt::FindDirectChildrenOnly); }

void Form::fill(const Field& f, const QJsonObject& from)
{
    QWidget* w = m_editors.value(f.key);
    if (!w) return;
    const QJsonValue v = at(from, f.key);
    if (f.type == Field::Ticks) {
        const QJsonArray on = v.toArray();
        for (QCheckBox* c : ticksOf(w)) c->setChecked(on.contains(c->property("value").toString()));
        return;
    }
    const QSignalBlocker quiet(w);
    if (auto* s = qobject_cast<vpnparts::SwitchLine*>(w)) s->setOn(v.toBool(), m_known && !v.isUndefined());
    else if (auto* e = qobject_cast<QLineEdit*>(w)) e->setText(v.isDouble() ? QString::number(v.toDouble()) : v.toString());
    else if (auto* c = qobject_cast<QComboBox*>(w)) {
        QString now = v.isDouble() ? QString::number(v.toInt()) : v.toString();
        if (now.isEmpty() && !f.usual.isEmpty()) now = f.usual;
        int i = c->findData(now, Qt::UserRole, Qt::MatchFixedString);
        if (i < 0) {                                              // set elsewhere, or a newer server's: shown as it is
            c->addItem(f.say && v.isDouble() ? f.say(v.toDouble()) : now.isEmpty() ? QStringLiteral("None") : now, now);
            i = c->count() - 1;
        }
        c->setCurrentIndex(i);
    } else if (auto* t = qobject_cast<QPlainTextEdit*>(w)) {
        QStringList l;
        if (v.isString()) l = v.toString().split(QLatin1Char('\n'));
        for (const QJsonValue& x : v.toArray()) l << (x.isDouble() ? QString::number(x.toDouble()) : x.toString());
        t->setPlainText(l.join(QLatin1Char('\n')));
    }
}

QJsonValue Form::valueOf(const Field& f) const
{
    QWidget* w = m_editors.value(f.key);
    const QJsonValue was = at(m_now, f.key);
    if (f.type == Field::Ticks) {
        // In the order they came, and what this app doesn't know stays.
        QJsonArray l;
        const QList<QCheckBox*> all = ticksOf(w);
        const auto tick = [&all](const QString& value) -> QCheckBox* {
            for (QCheckBox* c : all)
                if (c->property("value").toString() == value) return c;
            return nullptr;
        };
        for (const QJsonValue& x : was.toArray())
            if (const QCheckBox* c = tick(x.toString()); !c || c->isChecked()) l << x;
        for (const QCheckBox* c : all)
            if (c->isChecked() && !l.contains(c->property("value").toString())) l << c->property("value").toString();
        return l;
    }
    if (auto* s = qobject_cast<vpnparts::SwitchLine*>(w)) return s->isOn();
    if (auto* e = qobject_cast<QLineEdit*>(w)) return was.isDouble() || f.type == Field::Number ? QJsonValue(e->text().toDouble()) : QJsonValue(f.type == Field::Secret ? e->text() : e->text().trimmed());
    if (auto* c = qobject_cast<QComboBox*>(w); c && f.say) return c->currentData().toString().isEmpty() ? QJsonValue() : QJsonValue(c->currentData().toString().toDouble());
    if (auto* c = qobject_cast<QComboBox*>(w)) return was.isDouble() ? QJsonValue(c->currentData().toString().toDouble()) : QJsonValue(c->currentData().toString());
    if (auto* t = qobject_cast<QPlainTextEdit*>(w)) {
        if (was.isString() || f.type == Field::Words || f.type == Field::Code) return t->toPlainText();   // (left out by the server while it is empty)
        const bool numbers = !was.toArray().isEmpty() && was.toArray().first().isDouble();
        QJsonArray l;
        for (const QString& line : t->toPlainText().split(QLatin1Char('\n')))
            for (const QString& one : line.split(QLatin1Char(','))) {
                if (one.trimmed().isEmpty()) continue;
                if (numbers) l << one.trimmed().toDouble();
                else l << one.trimmed();
            }
        return l;
    }
    return was;
}

bool Form::isChanged(const Field& f) const
{
    if (!m_editors.contains(f.key)) return false;
    const QJsonValue was = at(m_now, f.key), is = valueOf(f);
    if (is == was) return false;
    if (!f.usual.isEmpty() && is.toString() == f.usual && (was.isNull() || was.isUndefined() || (was.isString() && was.toString().isEmpty()))) return false;
    if (!was.isNull() && !was.isUndefined()) return true;
    // Nothing instead of nothing: an empty box for a value that the server leaves out, a switch it doesn't know.
    return !(is.isNull() || is.isUndefined() || (is.isString() && is.toString().isEmpty()) || (is.isArray() && is.toArray().isEmpty()) || (is.isBool() && !is.toBool()));
}

bool Form::isChanged() const
{
    return m_known && std::any_of(m_fields.begin(), m_fields.end(), [this](const Field& f) { return isChanged(f); });
}

QStringList Form::changedKeys() const
{
    QStringList l;
    for (const Field& f : m_fields)
        if (m_known && isChanged(f)) l << f.key;
    return l;
}

void Form::put(QJsonObject& into) const
{
    for (const Field& f : m_fields)
        if (isChanged(f)) setAt(into, f.key, valueOf(f));
}

void Form::setValues(const QJsonObject& now)
{
    if (isChanged() && m_known) return;                           // being worked on
    m_known = !now.isEmpty();
    m_now = now;
    m_filling = true;
    for (const Field& f : m_fields) fill(f, m_now);
    m_filling = false;
    edited();
}

void Form::change(const QJsonObject& draft)
{
    if (draft.isEmpty()) return;
    m_filling = true;
    for (const Field& f : m_fields)
        if (!at(draft, f.key).isUndefined()) fill(f, draft);
    m_filling = false;
    edited();
}

void Form::setChoices(const QString& key, const QList<QPair<QString, QString>>& choices)
{
    auto* c = qobject_cast<QComboBox*>(m_editors.value(key));
    if (!c || choices.isEmpty()) return;
    const QString now = c->currentData().toString();
    const QSignalBlocker quiet(c);
    c->clear();
    for (const auto& one : choices) c->addItem(one.first, one.second);
    int i = c->findData(now, Qt::UserRole, Qt::MatchFixedString);
    if (i < 0) {
        c->insertItem(0, now.isEmpty() ? QStringLiteral("None") : now, now);
        i = 0;
    }
    c->setCurrentIndex(i);
}

void Form::undo()
{
    m_filling = true;
    for (const Field& f : m_fields) fill(f, m_now);
    m_filling = false;
    edited();
}

void Form::saved()
{
    QJsonObject now = m_now;
    put(now);
    m_now = now;
    edited();
}

QString Form::problem() const { return wrong().second; }

QPair<QString, QString> Form::wrong() const
{
    for (const Field& f : m_fields) {
        if (f.type != Field::Number || !isChanged(f)) continue;
        if (const double n = valueOf(f).toDouble(); n < f.least || n > f.most) return {f.key, QStringLiteral("%1: a number from %2 to %3.").arg(f.title).arg(f.least).arg(f.most)};
    }
    if (!check) return {};
    QJsonObject now = m_now;
    put(now);
    return check(now);
}

void Form::setBusy(bool on)
{
    m_busy = on;
    edited();
}

void Form::edited()
{
    if (m_filling) return;
    if (auto* from = qobject_cast<QWidget*>(sender()); from && from != this && isAncestorOf(from)) m_last = from;
    QJsonObject now = m_now;
    put(now);
    for (const Field& f : std::as_const(m_fields)) {
        if (!f.off) continue;
        const QString why = m_known ? f.off(now) : QString();
        QWidget* w = m_editors.value(f.key);
        may(w, why, {});
    }
    const bool is = isChanged();
    const QPair<QString, QString> bad = is ? wrong() : QPair<QString, QString>();
    for (auto it = m_editors.cbegin(); it != m_editors.cend(); ++it) {
        const bool red = !bad.first.isEmpty() && it.key() == bad.first;
        if (it.value()->property("wrong").toBool() == red) continue;
        it.value()->setProperty("wrong", red);
        it.value()->style()->unpolish(it.value());
        it.value()->style()->polish(it.value());
    }
    // (greyed with the keys on it, the button would hand them to the next card)
    const bool leaves = (m_save->hasFocus() || m_undo->hasFocus()) && (!is || m_busy);
    if (leaves && m_last) {
        auto* s = qobject_cast<vpnparts::SwitchLine*>(m_last.data());
        (s ? static_cast<QWidget*>(s->button()) : m_last.data())->setFocus();
    }
    may(m_save, !m_known ? QStringLiteral("Not read from the server yet.") : m_busy ? QStringLiteral("Being saved.") : !is ? QStringLiteral("Nothing was changed.") : bad.second);
    may(m_undo, m_busy ? QStringLiteral("Being saved.") : !is ? QStringLiteral("Nothing was changed.") : QString());
    m_said->setText(m_busy ? QStringLiteral("Saving…") : bad.second);
    tint(m_said, bad.second.isEmpty() || m_busy ? QString() : QStringLiteral("err"));
    emit changed();
}

// ---------------------------------------------------------------------------------------------------------------
// Who is watching

namespace {

// A picture that fills its place, and a bar.
class Shot : public QWidget {
public:
    Shot(JellyfinClient& c, QWidget* parent) : QWidget(parent), m_c(c)
    {
        setFixedSize(92, 52);
        connect(&c, &JellyfinClient::pictureReady, this, qOverload<>(&QWidget::update));
    }
    void set(const Item& i)
    {
        m_picture = i.wide;
        m_sound = i.type == QLatin1String("Audio");
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath shape;
        shape.addRoundedRect(rect(), 6, 6);
        p.fillPath(shape, dash::thin(palette(), 0.09));
        const QPixmap pm = m_c.picture(m_picture, (QSizeF(size()) * devicePixelRatioF()).toSize());
        if (pm.isNull()) return icons::paint(&p, m_sound ? QStringLiteral("music") : QStringLiteral("video"), QRectF(width() / 2.0 - 11, height() / 2.0 - 11, 22, 22), dash::tone(palette(), QStringLiteral("muted")));
        const double s = qMax(double(width()) / pm.width(), double(height()) / pm.height());
        QBrush b(pm);
        b.setTransform(QTransform::fromTranslate((width() - pm.width() * s) / 2, (height() - pm.height() * s) / 2).scale(s, s));
        p.fillPath(shape, b);
    }

private:
    JellyfinClient& m_c;
    Picture m_picture;
    bool m_sound = false;
};

class Bar : public QWidget {
public:
    explicit Bar(QWidget* parent) : QWidget(parent) { setFixedHeight(6); }
    void set(double share, double ready)
    {
        if (share == m_share && ready == m_ready) return;
        m_share = share;
        m_ready = ready;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(dash::thin(palette(), 0.13));
        p.drawRoundedRect(rect(), 3, 3);
        if (m_ready > m_share) {                                  // converted ahead of what is watched
            p.setBrush(dash::thin(palette(), 0.26));
            p.drawRoundedRect(QRectF(0, 0, width() * qMin(1.0, m_ready), height()), 3, 3);
        }
        if (m_share <= 0) return;
        p.setBrush(palette().color(QPalette::Highlight));
        p.drawRoundedRect(QRectF(0, 0, qMax(6.0, width() * qMin(1.0, m_share)), height()), 3, 3);
    }

private:
    double m_share = 0, m_ready = -1;
};

}  // namespace

class Watching::Line : public QWidget {
public:
    Line(Watching* owner, JellyfinClient& c, bool quiet) : QWidget(owner), m_owner(owner), m_c(c), m_quiet(quiet)
    {
        auto* h = new QHBoxLayout(this);
        h->setContentsMargins(0, quiet ? 1 : 6, 0, 6);
        h->setSpacing(12);
        m_shot = new Shot(c, this);
        if (quiet) m_shot->setFixedSize(82, 47);
        h->addWidget(m_shot, 0, Qt::AlignVCenter);
        auto* v = new QVBoxLayout;
        v->setSpacing(quiet ? 3 : 5);
        auto* one = new QHBoxLayout;
        one->setSpacing(10);
        auto* title = new CardTitle;
        title->cut = Qt::ElideRight;
        m_title = title;
        m_title->setObjectName(QStringLiteral("value"));
        m_title->setTextFormat(Qt::PlainText);
        m_who = new QLabel;
        m_who->setObjectName(QStringLiteral("muted"));
        m_who->setContentsMargins(0, 2, 0, 0);            // on the line of the larger title before it
        m_who->setTextFormat(Qt::PlainText);
        one->addWidget(m_title, 0);
        one->addWidget(m_who, 0);
        one->addStretch(1);
        v->addLayout(one);
        auto* two = new QHBoxLayout;
        two->setSpacing(10);
        m_bar = new Bar(this);
        two->addWidget(m_bar, 1, Qt::AlignVCenter);
        m_time = new QLabel;
        m_time->setObjectName(QStringLiteral("muted"));
        (quiet ? one : two)->addWidget(m_time);
        v->addLayout(two);
        auto* three = new QHBoxLayout;
        three->setSpacing(8);
        m_pill = new QLabel;
        m_pill->setObjectName(QStringLiteral("smallPill"));
        three->addWidget(m_pill);
        m_pill->setVisible(!quiet);
        auto* why = new CardTitle;                                 // shortened with "…" where there's no room, whole in its tip
        why->cut = Qt::ElideRight;
        m_why = why;
        m_why->setObjectName(QStringLiteral("muted"));
        m_why->setTextFormat(Qt::PlainText);
        m_why->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        three->addWidget(m_why, 1);
        v->addLayout(three);
        h->addLayout(v, 1);
        if (quiet) return;
        m_pause = tool(h, "pause", QStringLiteral("Pause"));
        m_stop = tool(h, "stop", QStringLiteral("Stop"));
        m_message = tool(h, "message", QStringLiteral("Send a message to this device"));
        connect(m_pause, &QToolButton::clicked, this, [this] { m_c.command(m_now.id, m_now.paused ? QStringLiteral("Unpause") : QStringLiteral("Pause"), told()); });
        connect(m_stop, &QToolButton::clicked, this, [this] { m_c.command(m_now.id, QStringLiteral("Stop"), told()); });
        connect(m_message, &QToolButton::clicked, this, [this] {
            const QString id = m_now.id;
            AskDialog* d = tsdialogs::line(QStringLiteral("Send a Message"), QStringLiteral("To %1").arg(m_now.device), QStringLiteral("Dinner is ready"), QStringLiteral("Send"),
                                           [](const QString& t) { return t.trimmed().isEmpty() ? QStringLiteral("Type something first.") : QString(); },
                                           [owner = QPointer<Watching>(m_owner), id](const QString& t, JellyfinClient::Done done) { if (owner) owner->m_c.say(id, t, done); }, window());
            d->setBusyText(QStringLiteral("Asking Jellyfin…"));
            d->open();
        });
    }
    JellyfinClient::Done told()
    {
        return [owner = QPointer<Watching>(m_owner)](bool ok, const QString& why) { if (owner && !ok) emit owner->said(why, true); };
    }
    void set(const Session& s)
    {
        m_now = s;
        m_shot->set(s.item);
        m_title->setText(fullName(s.item));
        m_title->setToolTip(fullName(s.item));
        m_who->setText(QStringList{s.user, s.device}.join(s.user.isEmpty() || s.device.isEmpty() ? QString() : m_quiet ? QStringLiteral(", ") : QStringLiteral(" on ")));
        m_who->setToolTip(QStringLiteral("%1 %2%3").arg(s.client, s.version, s.address.isEmpty() ? QString() : QStringLiteral(", from %1").arg(s.address)));
        m_time->setText(s.item.ticks > 0 ? QStringLiteral("%1 of %2").arg(clock(s.at), clock(s.item.ticks)) : clock(s.at));
        m_bar->set(s.item.ticks > 0 ? double(s.at) / double(s.item.ticks) : 0, s.converted);
        const bool converts = s.method == QLatin1String("Transcode");
        const QString tone = s.paused ? QStringLiteral("idle") : converts ? QStringLiteral("warn") : QStringLiteral("ok");
        m_pill->setText(s.paused ? QStringLiteral("Paused") : how(s));
        if (m_pill->property("tone").toString() != tone) {
            m_pill->setProperty("tone", tone);
            m_pill->style()->unpolish(m_pill);
            m_pill->style()->polish(m_pill);
        }
        m_why->setText(m_quiet && s.paused ? QStringLiteral("Paused") : m_quiet ? QStringLiteral("%1: %2").arg(how(s), why(s)) : why(s));
        QString tip = m_why->text();
        if (m_quiet) m_why->setProperty("tone", converts && !s.paused ? QVariant(QStringLiteral("warn")) : QVariant());
        if (converts) {
            const QString to = QStringList{s.videoAsIs ? QString() : codecName(s.toVideo), s.soundAsIs ? QString() : codecName(s.toSound)}.filter(QRegularExpression(QStringLiteral("."))).join(QStringLiteral(" and "));
            if (!to.isEmpty()) tip += QStringLiteral("\nConverted to %1%2, on %3.").arg(to, s.bitRate > 0 ? QStringLiteral(" at %1").arg(rate(s.bitRate)) : QString(), s.card.isEmpty() ? QStringLiteral("the processor") : QStringLiteral("the graphics card (%1)").arg(s.card));
        }
        m_why->setToolTip(tip);
        if (m_quiet) return shade();
        const QString deaf = s.control ? QString() : QStringLiteral("This device can't be controlled from here.");
        const QString icon = s.paused ? QStringLiteral("play") : QStringLiteral("pause");
        if (m_pause->property("drawing").toString() != icon) {
            m_pause->setProperty("drawing", icon);
            m_ink.clear();
        }
        may(m_pause, deaf, s.paused ? QStringLiteral("Play") : QStringLiteral("Pause"));
        may(m_stop, deaf, QStringLiteral("Stop"));
        may(m_message, s.message ? QString() : QStringLiteral("This device shows no messages."), QStringLiteral("Send a message to this device"));
        tint();
    }
    QString words() const { return QStringList{m_title->text(), m_who->text(), m_time->text(), m_pill->text(), m_why->text()}.join(QStringLiteral(" | ")); }
    const Session& now() const { return m_now; }
    QToolButton* find(const QString& what) const { return what == QLatin1String("pause") ? m_pause : what == QLatin1String("stop") ? m_stop : m_message; }

protected:
    void changeEvent(QEvent* e) override
    {
        QWidget::changeEvent(e);
        if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) m_quiet ? shade() : tint();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        // (the press went to the card, which is dragged by it: this only comes when it wasn't)
        QWidget::mouseReleaseEvent(e);
    }
    void mouseDoubleClickEvent(QMouseEvent*) override { emit m_owner->opened(m_now.item); }

private:
    QToolButton* tool(QHBoxLayout* row, const char* icon, const QString& name)
    {
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("fileTool"));
        b->setProperty("drawing", QString::fromLatin1(icon));     // ("icon" is the button's own)
        b->setAccessibleName(name);
        b->setIconSize(QSize(16, 16));
        row->addWidget(b, 0, Qt::AlignVCenter);
        return b;
    }
    void shade()                                                  // quiet: what is converted stands out by its color
    {
        jellyparts::tint(m_why, m_why->property("tone").toString());
    }
    void tint()
    {
        const QString ink = palette().color(QPalette::WindowText).name();
        if (ink == m_ink) return;
        m_ink = ink;
        for (QToolButton* b : {m_pause, m_stop, m_message}) b->setIcon(icons::icon(b->property("drawing").toString(), palette().color(QPalette::WindowText), 16));
    }
    Watching* m_owner;
    JellyfinClient& m_c;
    Session m_now;
    Shot* m_shot;
    Bar* m_bar;
    QLabel *m_title, *m_who, *m_time, *m_pill, *m_why;
    QToolButton *m_pause = nullptr, *m_stop = nullptr, *m_message = nullptr;
    QString m_ink;
    bool m_quiet;
};

Watching::Watching(JellyfinClient& c, QWidget* parent, bool quiet) : QWidget(parent), m_c(c), m_quiet(quiet)
{
    m_v = new QVBoxLayout(this);
    m_v->setContentsMargins(0, 0, 6, 0);
    m_v->setSpacing(0);
    m_none = text(QStringLiteral("Nobody is watching right now."), "muted");
    m_v->addWidget(m_none);
    m_v->addStretch(1);
}

void Watching::refresh()
{
    QList<Session> on;
    for (const Session& s : m_c.sessions())
        if (s.on) on << s;
    while (m_lines.size() > on.size()) {
        Line* l = m_lines.takeLast();
        m_v->removeWidget(l);
        l->setParent(nullptr);
        l->deleteLater();
    }
    while (m_lines.size() < on.size()) {
        auto* l = new Line(this, m_c, m_quiet);
        m_v->insertWidget(int(m_lines.size()), l);
        m_lines << l;
    }
    for (int i = 0; i < on.size(); ++i) m_lines.at(i)->set(on.at(i));
    m_none->setVisible(on.isEmpty());
    m_none->setText(m_c.has(JellyfinClient::Sessions) ? QStringLiteral("Nobody is watching right now.") : m_c.problemOf(JellyfinClient::Sessions).isEmpty() ? QStringLiteral("Asking Jellyfin…") : m_c.problemOf(JellyfinClient::Sessions));
}

QStringList Watching::texts() const
{
    QStringList l;
    for (const Line* one : m_lines) l << one->words();
    return l;
}

QToolButton* Watching::button(const QString& session, const QString& what) const
{
    for (const Line* one : m_lines)
        if (one->now().id == session) return one->find(what);
    return nullptr;
}

}  // namespace jellyparts
