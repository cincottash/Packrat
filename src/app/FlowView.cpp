#include "FlowView.h"

#include "FileDialogs.h"
#include "Jobs.h"
#include "MenuHelp.h"
#include "ScrollArea.h"
#include "ShowInFolder.h"
#include "SyncFoldersDialogs.h"
#include "Themes.h"
#include "core/Folders.h"
#include "core/Format.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QVBoxLayout>

using core::links::Links;
namespace links = core::links;

namespace {
constexpr int kGap = 12, kHead = 27, kAddGap = 12;

QColor ink(const char* key)
{
    const themes::Theme* t = themes::now();
    return t ? QColor(t->c(QLatin1String(key))) : qApp->palette().color(QPalette::Text);
}
QString native(const QString& p) { return QDir::toNativeSeparators(p); }
QString lastOf(const QString& path)
{
    const QString name = QDir::cleanPath(path).section(QLatin1Char('/'), -1);
    return name.isEmpty() ? native(path) : name;
}
QString takesText(const QString& takes)
{
    return takes == QLatin1String("movies") ? QStringLiteral("movies") : takes == QLatin1String("tv") ? QStringLiteral("TV shows") : QStringLiteral("movies and TV shows");
}
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// A box

FlowBox::FlowBox(Column column, int at, FlowView* view, QWidget* parent) : QAbstractButton(parent), m_column(column), m_at(at), m_view(view)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(true);
}

void FlowBox::show(const QString& name, const QString& path, const QString& fact, const QString& problem, const QString& tip)
{
    m_name = name;
    m_path = path;
    m_fact = fact;
    m_problem = problem;
    setToolTip(tip);
    static const char* const what[] = {"Staging folder", "Source folder", "Target folder"};
    setAccessibleName(QStringLiteral("%1 %2").arg(QLatin1String(what[m_column]), name));
    setAccessibleDescription(QStringList{path, problem.isEmpty() ? fact : problem}.join(QStringLiteral(", ")));
    update();
    QWidget::show();
}

void FlowBox::setAimed(bool on)
{
    if (m_aimed == on) return;
    m_aimed = on;
    update();
}

void FlowBox::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool hot = underMouse() || hasFocus() || m_aimed;
    p.setPen(QPen(m_aimed || hasFocus() ? ink("accent") : !m_problem.isEmpty() ? ink("err") : hot ? ink("muted") : ink("border"), m_aimed ? 2 : 1));
    p.setBrush(ink("bg"));
    p.drawRoundedRect(QRectF(rect()).adjusted(4.5, 0.5, -4.5, -0.5), 6, 6);
    // The dots a line is pulled from, and where one ends.
    if (hot) {
        p.setPen(Qt::NoPen);
        p.setBrush(ink("accent"));
        if (m_column != Target) p.drawEllipse(QPointF(width() - 5, height() / 2.0), 4, 4);
        if (m_column != Staging) p.drawEllipse(QPointF(5, height() / 2.0), 4, 4);
    }
    const QRect in = rect().adjusted(17, 9, -17, -9);
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    const QFontMetrics fact(font()), name(bold);
    const int line = in.height() / 2;
    int room = in.width();
    if (!m_fact.isEmpty()) {
        const QString text = fact.elidedText(m_fact, Qt::ElideRight, in.width() * 3 / 5);
        p.setPen(ink("muted"));
        p.drawText(QRect(in.left(), in.top(), in.width(), line), Qt::AlignRight | Qt::AlignVCenter, text);
        room -= fact.horizontalAdvance(text) + 10;
    }
    p.setFont(bold);
    p.setPen(ink("text"));
    p.drawText(QRect(in.left(), in.top(), room, line), Qt::AlignLeft | Qt::AlignVCenter, name.elidedText(m_name, Qt::ElideRight, room));
    p.setFont(font());
    p.setPen(m_problem.isEmpty() ? ink("muted") : ink("err"));
    p.drawText(QRect(in.left(), in.top() + line, in.width(), in.height() - line), Qt::AlignLeft | Qt::AlignVCenter,
               fact.elidedText(m_problem.isEmpty() ? m_path : m_problem, m_problem.isEmpty() ? Qt::ElideMiddle : Qt::ElideRight, in.width()));
}

void FlowBox::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return e->ignore();
    setFocus(Qt::MouseFocusReason);
    m_view->chooseLine(-1);
    m_pressed = e->pos();
    m_drags = false;
}

void FlowBox::mouseMoveEvent(QMouseEvent* e)
{
    if (!(e->buttons() & Qt::LeftButton)) return;
    if (!m_drags && (e->pos() - m_pressed).manhattanLength() < QApplication::startDragDistance()) return;
    m_drags = true;
    m_view->drawFrom(this, e->globalPosition().toPoint());
}

void FlowBox::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return;
    if (std::exchange(m_drags, false)) m_view->drawn(e->globalPosition().toPoint());
    else if (rect().contains(e->pos()) && !m_problem.isEmpty()) m_view->chooseFolder(this);   // a click puts right what is wrong
}

void FlowBox::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) {
        QContextMenuEvent menu(QContextMenuEvent::Keyboard, rect().center(), mapToGlobal(rect().center()));
        contextMenuEvent(&menu);
    } else if (e->key() == Qt::Key_Delete) {
        m_view->remove(this);
    } else {
        e->ignore();
    }
}

void FlowBox::contextMenuEvent(QContextMenuEvent* e)
{
    setFocus(Qt::OtherFocusReason);
    QMenu* m = m_view->menuFor(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->popup(e->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(QPoint(20, height())) : e->globalPos());
}

void FlowBox::enterEvent(QEnterEvent*) { update(); }
void FlowBox::leaveEvent(QEvent*) { update(); }
void FlowBox::focusInEvent(QFocusEvent* e)
{
    QAbstractButton::focusInEvent(e);
    if (e->reason() != Qt::MouseFocusReason) m_view->bringIntoView(this);   // (one that is clicked stays under the mouse)
}

// ---------------------------------------------------------------------------------------------------------------
// The card

FlowView::FlowView(Settings& s, QWidget* page) : QWidget(page), m_s(s), m_page(page)
{
    ask = [this](const QString& title, const QString& start) {
        return QFileDialog::getExistingDirectory(this, title, start, filedialogs::options(QFileDialog::ShowDirsOnly));
    };
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_scroll = new ScrollArea;
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_canvas = new QWidget;
    m_canvas->setMouseTracking(true);
    m_canvas->installEventFilter(this);
    m_scroll->setWidget(m_canvas);
    v->addWidget(m_scroll);
    static const char* const add[] = {"Add Staging Folder…", "Add Source Folder…", "Add Target Folder…"};
    static const char* const tip[] = {"A folder your downloads are in. New videos in it are listed on the Staging page.",
                                      "A folder on this PC where files get their Jellyfin names and wait to be sent.",
                                      "A folder on your server, or on a drive, that files are sent to."};
    for (int i = 0; i < 3; ++i) {
        m_heads[i] = new QLabel(m_canvas);
        m_heads[i]->setObjectName(QStringLiteral("muted"));
        m_add[i] = new QPushButton(QString::fromUtf8(add[i]), m_canvas);
        m_add[i]->setToolTip(QString::fromUtf8(tip[i]));
    }
    connect(m_add[0], &QPushButton::clicked, this, [this] {
        if (const QString f = ask(QStringLiteral("Add a Staging Folder"), m_links.staging.value(0)); !f.isEmpty()) addFolder(FlowBox::Staging, f);
    });
    connect(m_add[1], &QPushButton::clicked, this, [this] {
        if (const QString f = ask(QStringLiteral("Add a Source Folder"), m_links.sources.value(0).path); !f.isEmpty()) addFolder(FlowBox::Source, f);
    });
    connect(m_add[2], &QPushButton::clicked, this, [this] {
        QMenu* m = targetMenu();
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->popup(m_add[2]->mapToGlobal(QPoint(0, m_add[2]->height())));
    });
    m_look.setSingleShot(true);
    m_look.setInterval(300);
    connect(&m_look, &QTimer::timeout, this, [this] {
        if (isVisible()) FolderFlow::it().look(m_s);
    });
    FolderFlow* flow = &FolderFlow::it();
    connect(flow, &FolderFlow::changed, this, [this] {
        rebuild();
        m_look.start();
    });
    connect(flow, &FolderFlow::looked, this, &FlowView::fill);
    connect(flow, &FolderFlow::roomsChanged, this, &FlowView::fill);
    connect(flow, &FolderFlow::lookWanted, this, [this] { m_look.start(); });
    page->installEventFilter(this);
    rebuild();
}

void FlowView::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    rebuild();                                                 // (a server may have another media folder by now)
    m_look.start();
}

QWidget* FlowView::placeFor(FlowBox::Column column) const
{
    const QList<FlowBox*> l = boxes(column);
    for (FlowBox* b : l)
        if (!b->problem().isEmpty()) return b;
    return l.isEmpty() ? static_cast<QWidget*>(m_add[int(column)]) : l.first();
}

QList<FlowBox*> FlowView::boxes(FlowBox::Column column) const
{
    QList<FlowBox*> l;
    for (FlowBox* b : m_boxes)
        if (b->column() == column) l << b;
    return l;
}

void FlowView::rebuild()
{
    m_links = FolderFlow::of(m_s);
    m_chosen = m_hot = -1;
    m_drawing = nullptr;
    int focus = -1;                                            // the box at the same place keeps the keyboard
    for (int i = 0; i < m_boxes.size(); ++i)
        if (m_boxes.at(i)->hasFocus()) focus = i;
    const int want[] = {int(m_links.staging.size()), int(m_links.sources.size()), int(m_links.targets.size())};
    const bool same = boxes(FlowBox::Staging).size() == want[0] && boxes(FlowBox::Source).size() == want[1] && boxes(FlowBox::Target).size() == want[2];
    if (!same) {
        for (FlowBox* b : std::as_const(m_boxes)) {
            b->hide();
            b->deleteLater();
        }
        m_boxes.clear();
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < want[c]; ++i) m_boxes << new FlowBox(FlowBox::Column(c), i, this, m_canvas);
        QWidget* before = nullptr;                             // Tab: down each column, its button last
        for (int c = 0; c < 3; ++c) {
            for (FlowBox* b : boxes(FlowBox::Column(c))) {
                if (before) setTabOrder(before, b);
                before = b;
            }
            if (before) setTabOrder(before, m_add[c]);
            before = m_add[c];
        }
        if (focus >= 0 && !m_boxes.isEmpty()) m_boxes.at(qMin(focus, int(m_boxes.size()) - 1))->setFocus();
    }
    m_lines.clear();
    const QList<FlowBox*> staging = boxes(FlowBox::Staging), sources = boxes(FlowBox::Source), targets = boxes(FlowBox::Target);
    for (int i = 0; i < staging.size(); ++i)
        for (int k = 0; k < sources.size(); ++k)
            if (m_links.feeds(i, k)) m_lines << Line{staging.at(i), sources.at(k)};
    for (int i = 0; i < sources.size(); ++i)
        for (int k = 0; k < targets.size(); ++k)
            if (m_links.sources.at(i).targets.contains(m_links.targets.at(k))) m_lines << Line{sources.at(i), targets.at(k)};
    fill();
    place();
}

void FlowView::fill()
{
    const FolderFlow& flow = FolderFlow::it();
    for (FlowBox* b : std::as_const(m_boxes)) {
        QString path, name, fact, problem, tip;
        if (b->column() == FlowBox::Staging) {
            path = m_links.staging.value(b->at());
            const FolderFlow::Fact f = flow.fact(path);
            problem = f.problem;
            if (f.known && problem.isEmpty()) fact = f.videos ? core::fmt::countOf(f.videos, QStringLiteral("file"), QStringLiteral("files")) : QStringLiteral("No files");
            tip = QStringLiteral("%1\nVideos in it are listed on the Staging page. They are never renamed or changed.").arg(native(path));
        } else if (b->column() == FlowBox::Source) {
            const links::Source s = m_links.sources.value(b->at());
            path = s.path;
            const FolderFlow::Fact f = flow.fact(path);
            problem = path.isEmpty() ? QStringLiteral("No folder is chosen.") : f.problem;
            for (const QString& st : std::as_const(m_links.staging))
                if (!path.isEmpty() && core::sameFolder(st, path)) problem = QStringLiteral("That is the staging folder itself.");
            QStringList has;
            if (f.films) has << core::fmt::countOf(f.films, QStringLiteral("film"), QStringLiteral("films"));
            if (f.episodes) has << core::fmt::countOf(f.episodes, QStringLiteral("episode"), QStringLiteral("episodes"));
            if (const int others = f.videos - f.films - f.episodes; others > 0) has << core::fmt::countOf(others, QStringLiteral("other file"), QStringLiteral("other files"));
            fact = !f.known ? QString() : !has.isEmpty() ? has.join(QStringLiteral(", ")) : s.takes == QLatin1String("movies") ? QStringLiteral("No films") : s.takes == QLatin1String("tv") ? QStringLiteral("No episodes") : QStringLiteral("Movies and TV");
            tip = QStringLiteral("%1\nTakes %2. Files get their Jellyfin names here and wait to be sent.").arg(native(path), takesText(s.takes));
        } else {
            const links::Target t = m_links.targets.value(b->at());
            path = t.path;
            problem = FolderFlow::problem(m_s, t);
            if (problem.isEmpty() && t.server.isEmpty()) problem = flow.fact(t.path).problem;
            const FolderFlow::Room r = flow.room(m_s, t);
            if (r.free >= 0) fact = QStringLiteral("%1 free").arg(core::fmt::size(r.free));
            tip = FolderFlow::longName(t);
            if (r.free >= 0 && r.when.isValid()) tip += QStringLiteral("\n%1 when it was last seen, %2.").arg(fact, core::fmt::moment(r.when));
            else if (!t.server.isEmpty()) tip += QStringLiteral("\nThe free space is shown once %1 has been connected to.").arg(t.server);
        }
        name = path.isEmpty() ? QStringLiteral("No Folder Yet") : lastOf(path);
        QString line = native(path);
        if (b->column() == FlowBox::Target) {
            const links::Target t = m_links.targets.value(b->at());
            const bool one = std::all_of(m_links.targets.cbegin(), m_links.targets.cend(), [&t](const links::Target& o) { return o.server == t.server; });
            line = one || t.server.isEmpty() ? FolderFlow::shown(t) : QStringLiteral("%1: %2").arg(t.server, t.path);
        }
        if (!problem.isEmpty()) tip = QStringLiteral("%1\n%2 Click to choose another folder.").arg(native(path), problem);
        b->show(name, line, fact, problem, tip);
    }
    QString server = m_links.targets.isEmpty() ? QString() : m_links.targets.first().server;
    for (const links::Target& t : std::as_const(m_links.targets))
        if (t.server != server) server.clear();
    const bool here = !m_links.targets.isEmpty() && std::all_of(m_links.targets.cbegin(), m_links.targets.cend(), [](const links::Target& t) { return t.server.isEmpty(); });
    m_heads[0]->setText(QStringLiteral("Staging Folders (This PC)"));
    m_heads[1]->setText(QStringLiteral("Source Folders (This PC)"));
    m_heads[2]->setText(here ? QStringLiteral("Target Folders (This PC)") : server.isEmpty() ? QStringLiteral("Target Folders") : QStringLiteral("Target Folders (%1)").arg(server));
}

void FlowView::place()
{
    const int w = m_scroll->viewport()->width();
    if (w < 60) return;
    m_wide = w;
    const int gap = qBound(28, w / 9, 150), room = w - 2 * gap;
    const int widths[] = {room * 30 / 100, room * 34 / 100, room - room * 30 / 100 - room * 34 / 100};
    const auto high = [](qsizetype n) { return n > 0 ? int(n) * FlowBox::kHeight + int(n - 1) * kGap : 0; };
    int bottom = 0;
    for (int c = 0, x = 0; c < 3; x += widths[c] + gap, ++c) {
        const QList<FlowBox*> own = boxes(FlowBox::Column(c));
        // A staging folder stands beside the middle of the source folders that it feeds.
        int y = kHead + (c == 0 ? qMax(0, (high(m_links.sources.size()) - high(own.size()) - (own.isEmpty() ? 0 : 20)) / 2) : 0);
        m_heads[c]->setGeometry(x + 5, 0, widths[c] - 5, 19);
        for (FlowBox* b : own) {
            b->setGeometry(x, y, widths[c], FlowBox::kHeight);
            y += FlowBox::kHeight + kGap;
        }
        const QSize hint = m_add[c]->sizeHint();
        m_add[c]->setGeometry(x + 5, own.isEmpty() ? y : y - kGap + kAddGap, qMin(hint.width(), widths[c] - 10), hint.height());
        m_add[c]->show();
        m_columns[c] = QRect(x, 0, widths[c], 0);
        bottom = qMax(bottom, m_add[c]->geometry().bottom() + 2);
    }
    for (QRect& r : m_columns) r.setHeight(bottom);
    if (m_canvas->minimumHeight() != bottom) m_canvas->setMinimumHeight(bottom);
    fit();
    m_canvas->update();
}

// The card leaves the page's list its room: with many folders it scrolls.
void FlowView::fit()
{
    const int most = qMax(kHead + FlowBox::kHeight + 46, m_page->height() * 2 / 5), high = qMin(m_canvas->minimumHeight(), most);
    if (m_scroll->height() != high || m_scroll->minimumHeight() != high) m_scroll->setFixedHeight(high);
}

void FlowView::bringIntoView(FlowBox* box) { m_scroll->ensureWidgetVisible(box, 0, 12); }

// ---------------------------------------------------------------------------------------------------------------
// The lines

QPainterPath FlowView::pathOf(const Line& l) const
{
    const QPointF a(l.from->geometry().right() - 3, l.from->geometry().center().y()), b(l.to->geometry().left() + 4, l.to->geometry().center().y());
    QPainterPath p(a);
    const double mid = (a.x() + b.x()) / 2;
    p.cubicTo(QPointF(mid, a.y()), QPointF(mid, b.y()), b);
    return p;
}

int FlowView::lineAt(const QPoint& at) const
{
    QPainterPathStroker wide;
    wide.setWidth(12);
    for (int i = int(m_lines.size()) - 1; i >= 0; --i)
        if (wide.createStroke(pathOf(m_lines.at(i))).contains(at)) return i;
    return -1;
}

void FlowView::paintLines(QPainter& p) const
{
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    for (int i = 0; i < m_lines.size(); ++i) {
        const bool chosen = i == m_chosen;
        p.setPen(QPen(chosen ? ink("text") : ink("accent"), chosen ? 3 : i == m_hot ? 3 : 2, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(pathOf(m_lines.at(i)));
    }
    if (!m_drawing) return;
    const QRect g = m_drawing->geometry();
    const bool right = m_drawing->column() == FlowBox::Staging || (m_drawing->column() == FlowBox::Source && m_drawnTo.x() > g.center().x());
    const QPointF a(right ? g.right() - 3 : g.left() + 4, g.center().y()), b(m_drawnTo);
    QPainterPath path(a);
    path.cubicTo(QPointF((a.x() + b.x()) / 2, a.y()), QPointF((a.x() + b.x()) / 2, b.y()), b);
    p.setPen(QPen(ink("accent"), 2, Qt::DashLine, Qt::RoundCap));
    p.drawPath(path);
}

void FlowView::chooseLine(int i)
{
    if (m_chosen == i) return;
    m_chosen = i;
    m_canvas->update();
}

void FlowView::unlinkChosen()
{
    if (m_chosen < 0 || m_chosen >= m_lines.size()) return;
    const Line l = m_lines.at(m_chosen);
    unlink(l.from, l.to);
}

void FlowView::lineMenu(int line, const QPoint& global)
{
    chooseLine(line);
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QAction* a = m->addAction(QStringLiteral("Unlink"), this, &FlowView::unlinkChosen);
    a->setShortcut(QKeySequence(Qt::Key_Delete));
    m->popup(global);
}

FlowBox* FlowView::boxAt(const QPoint& global) const
{
    for (FlowBox* b : m_boxes)
        if (b->rect().contains(b->mapFromGlobal(global))) return b;
    return nullptr;
}

void FlowView::drawFrom(FlowBox* box, const QPoint& global)
{
    m_drawing = box;
    m_drawnTo = m_canvas->mapFromGlobal(global);
    FlowBox* over = boxAt(global);
    for (FlowBox* b : std::as_const(m_boxes)) b->setAimed(b == over && canLink(box, b));
    m_canvas->update();
}

void FlowView::drawn(const QPoint& global)
{
    FlowBox* from = std::exchange(m_drawing, nullptr);
    FlowBox* to = boxAt(global);
    for (FlowBox* b : std::as_const(m_boxes)) b->setAimed(false);
    m_canvas->update();
    if (!from || !to || from == to) return;
    if (canLink(from, to)) link(from, to);
    else if (from->column() != to->column()) emit refused(QStringLiteral("Files go from a staging folder to a source folder, and from there to a target folder."));
}

// ---------------------------------------------------------------------------------------------------------------
// Changes

void FlowView::change(int parts, const QString& text, const std::function<void(Links&)>& how)
{
    const Links before = m_s.links;
    FolderFlow::it().change(m_s, parts, how);
    if (m_s.links == before || text.isEmpty()) return;
    emit said(text, QStringLiteral("Undo"), [this, before] { FolderFlow::it().change(m_s, 0, [before](Links& l) { l = before; }); });
}

bool FlowView::canLink(const FlowBox* a, const FlowBox* b) const { return a && b && qAbs(int(a->column()) - int(b->column())) == 1; }

void FlowView::link(FlowBox* a, FlowBox* b)
{
    if (!canLink(a, b)) return;
    if (a->column() > b->column()) std::swap(a, b);
    const int from = a->at(), to = b->at();
    if (a->column() == FlowBox::Staging) {
        if (m_links.feeds(from, to)) return;
        const QString source = b->name();
        change(FolderFlow::Staging | FolderFlow::Sources, QStringLiteral("Files of %1 go to %2 now.").arg(a->name(), source), [from, to](Links& l) { l.feed(from, to); });
    } else {
        const links::Target t = m_links.targets.value(to);
        change(FolderFlow::Sources | FolderFlow::Targets, QStringLiteral("%1 is linked to %2.").arg(a->name(), FolderFlow::longName(t)), [from, t](Links& l) { l.link(from, t); });
    }
}

void FlowView::unlink(FlowBox* a, FlowBox* b)
{
    if (!canLink(a, b)) return;
    if (a->column() > b->column()) std::swap(a, b);
    const int from = a->at(), to = b->at();
    if (a->column() == FlowBox::Staging) {
        change(FolderFlow::Staging | FolderFlow::Sources, QStringLiteral("Files of %1 don't go to %2 any more.").arg(a->name(), b->name()), [from, to](Links& l) { l.starve(from, to); });
    } else {
        const links::Target t = m_links.targets.value(to);
        change(FolderFlow::Sources | FolderFlow::Targets, QStringLiteral("%1 isn't linked to %2 any more.").arg(a->name(), FolderFlow::longName(t)), [from, t](Links& l) { l.unlink(from, t); });
    }
}

void FlowView::setTakes(int source, const QString& takes)
{
    change(FolderFlow::Sources | FolderFlow::Targets, QStringLiteral("%1 takes %2 now.").arg(lastOf(m_links.sources.value(source).path), takesText(takes)),
           [this, source, takes](Links& l) { l.setTakes(source, takes, [this](const links::Target& t) { return FolderFlow::holds(m_s, t); }); });
}

void FlowView::remove(FlowBox* box)
{
    const int at = box->at();
    const QString text = QStringLiteral("%1 was removed from Packrat. No file was touched.").arg(box->name());
    if (box->column() == FlowBox::Staging) change(FolderFlow::Staging, text, [at](Links& l) { l.removeStaging(at); });
    else if (box->column() == FlowBox::Source) change(FolderFlow::Sources | FolderFlow::Targets, text, [at](Links& l) { l.removeSource(at); });
    else change(FolderFlow::Sources | FolderFlow::Targets, text, [t = m_links.targets.value(at)](Links& l) { l.removeTarget(t); });
}

void FlowView::chooseFolder(FlowBox* box)
{
    const int at = box->at();
    if (box->column() == FlowBox::Target) {
        const links::Target was = m_links.targets.value(at);
        const core::SshProfile* p = FolderFlow::server(m_s, was.server);
        if (!was.server.isEmpty() && !p) return m_add[2]->click();   // its server is gone: one of those there are
        links::Target now{was.server, {}};
        if (p) {
            ServerFolderDialog d(*p, was.path, this);
            if (d.exec() == QDialog::Accepted) now.path = d.folder();
        } else {
            now.path = QDir::cleanPath(ask(QStringLiteral("Choose the Target Folder"), was.path));
        }
        if (now.path.isEmpty() || now.path == QLatin1String(".") || now == was) return;
        return change(FolderFlow::Sources | FolderFlow::Targets, QStringLiteral("The target folder is %1 now.").arg(FolderFlow::longName(now)), [was, now](Links& l) { l.setTarget(was, now); });
    }
    const bool staging = box->column() == FlowBox::Staging;
    const QString was = staging ? m_links.staging.value(at) : m_links.sources.value(at).path;
    const QString got = ask(staging ? QStringLiteral("Choose the Staging Folder") : QStringLiteral("Choose the Source Folder"), was);
    if (got.isEmpty()) return;
    const QString now = QDir::cleanPath(got);
    bool free = true;
    change(staging ? FolderFlow::Staging : FolderFlow::Sources, (staging ? QStringLiteral("The staging folder is %1 now.") : QStringLiteral("The source folder is %1 now.")).arg(core::fmt::breakable(native(now))),
           [&](Links& l) { free = staging ? l.setStaging(at, now) : l.setSource(at, now); });
    if (!free) emit refused(QStringLiteral("%1 is there already.").arg(native(now)));
}

void FlowView::addFolder(FlowBox::Column column, const QString& path)
{
    const QString f = QDir::cleanPath(path);
    bool added = false;
    const QString shown = core::fmt::breakable(native(f));
    if (column == FlowBox::Staging) {
        change(FolderFlow::Staging, QStringLiteral("%1 is a staging folder now.").arg(shown), [&](Links& l) { added = l.addStaging(f); });
    } else if (column == FlowBox::Source) {
        const QString name = lastOf(f).toLower();
        const bool tv = name == QLatin1String("tv") || name.contains(QLatin1String("shows")) || name.contains(QLatin1String("series")) || name.startsWith(QLatin1String("tv "));
        const bool films = name.contains(QLatin1String("movie")) || name.contains(QLatin1String("film"));
        const QString takes = tv == films ? QString() : tv ? QStringLiteral("tv") : QStringLiteral("movies");
        change(FolderFlow::Sources, QStringLiteral("%1 is a source folder now and takes %2. Its right-click menu changes that.").arg(shown, takesText(takes)), [&](Links& l) { added = l.addSource(f, takes); });
    } else {
        change(FolderFlow::Sources | FolderFlow::Targets, QStringLiteral("%1 is a target folder now. Drag a line to it from a source folder.").arg(shown), [&](Links& l) { added = l.addTarget({{}, f}); });
    }
    if (!added) emit refused(QStringLiteral("%1 is there already.").arg(shown));
}

QMenu* FlowView::targetMenu()
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const auto add = [this](const links::Target& t) {
        // A folder for films is linked to the source folders for films right away, when nothing else says where they go.
        const QString holds = FolderFlow::holds(m_s, t);
        QList<int> to;
        for (int i = 0; i < m_links.sources.size(); ++i) {
            const links::Source& s = m_links.sources.at(i);
            if (holds.isEmpty() ? s.targets.isEmpty() : s.takes == holds || (s.takes.isEmpty() && m_links.sourceFor(holds) == i)) to << i;
        }
        change(FolderFlow::Sources | FolderFlow::Targets, to.isEmpty() ? QStringLiteral("%1 is a target folder now. Drag a line to it from a source folder.").arg(FolderFlow::longName(t))
                                                                       : QStringLiteral("%1 is a target folder now.").arg(FolderFlow::longName(t)), [t, to](Links& l) {
            l.addTarget(t);
            for (const int i : to) l.link(i, t);
        });
    };
    for (const core::SshProfile& p : std::as_const(m_s.servers)) {
        m->addSection(p.name);
        for (const core::MediaFolder& f : p.media()) {
            const links::Target t{p.name, f.path};
            if (!m_links.targets.contains(t)) m->addAction(f.path, this, [add, t] { add(t); });
        }
        m->addAction(QStringLiteral("Choose on %1…").arg(p.name), this, [this, add, p] {
            ServerFolderDialog d(p, p.mediaFolder, this);
            if (d.exec() == QDialog::Accepted && !d.folder().isEmpty()) add({p.name, d.folder()});
        });
    }
    if (m_s.servers.isEmpty()) m->addAction(QStringLiteral("Add a Server…"), this, &FlowView::serversWanted);
    m->addSeparator();
    QAction* here = m->addAction(QStringLiteral("Choose a Folder on This PC…"), this, [this] {
        if (const QString f = ask(QStringLiteral("Add a Target Folder"), {}); !f.isEmpty()) addFolder(FlowBox::Target, f);
    });
    here->setToolTip(QStringLiteral("For a drive of this PC, or a shared folder of the server that is mounted here."));
    menus::giveIcons(m);
    return m;
}

QMenu* FlowView::menuFor(FlowBox* box)
{
    auto* m = new QMenu(this);
    m->setToolTipsVisible(true);
    const auto its = [this](FlowBox* b) { return b->column() == FlowBox::Target ? FolderFlow::longName(m_links.targets.value(b->at())) : b->path(); };
    const auto linksTo = [&](const QString& title, FlowBox::Column column) {
        QMenu* sub = m->addMenu(title);
        sub->setToolTipsVisible(true);
        for (FlowBox* other : boxes(column)) {
            const bool on = std::any_of(m_lines.cbegin(), m_lines.cend(), [&](const Line& l) { return (l.from == box && l.to == other) || (l.from == other && l.to == box); });
            QAction* a = sub->addAction(QStringLiteral("%1").arg(its(other).replace(QLatin1Char('&'), QStringLiteral("&&"))));
            a->setCheckable(true);
            a->setChecked(on);
            QPointer<FlowBox> mine(box), its(other);
            connect(a, &QAction::triggered, this, [this, mine, its, on] {
                if (mine && its) on ? unlink(mine, its) : link(mine, its);
            });
        }
        if (sub->isEmpty()) menus::setAvailable(sub->menuAction(), false, QStringLiteral("There is no folder to link it to yet."));
    };
    if (box->column() != FlowBox::Target) linksTo(QStringLiteral("Link To"), FlowBox::Column(box->column() + 1));
    if (box->column() != FlowBox::Staging) linksTo(box->column() == FlowBox::Target ? QStringLiteral("Link To") : QStringLiteral("Fed By"), FlowBox::Column(box->column() - 1));
    if (box->column() == FlowBox::Source) {
        QMenu* takes = m->addMenu(QStringLiteral("Takes"));
        const QString now = m_links.sources.value(box->at()).takes;
        for (const auto& [key, text] : {std::pair{"movies", "Movies"}, std::pair{"tv", "TV Shows"}, std::pair{"", "Both"}}) {
            QAction* a = takes->addAction(QLatin1String(text));
            a->setCheckable(true);
            a->setChecked(now == QLatin1String(key));
            connect(a, &QAction::triggered, this, [this, at = box->at(), key = QString::fromLatin1(key)] { setTakes(at, key); });
        }
    }
    m->addSeparator();
    QPointer<FlowBox> mine(box);
    m->addAction(QStringLiteral("Choose Folder…"), this, [this, mine] { if (mine) chooseFolder(mine); });
    const links::Target t = box->column() == FlowBox::Target ? m_links.targets.value(box->at()) : links::Target{};
    if (!t.server.isEmpty()) {
        QAction* show = m->addAction(QStringLiteral("Show in Files"), this, [t] { emit Jobs::it()->wanted(QStringLiteral("server"), t.server, t.path); });
        menus::setAvailable(show, FolderFlow::server(m_s, t.server), QStringLiteral("There is no server %1 any more.").arg(t.server));
    } else {
        const QString path = box->column() == FlowBox::Staging ? m_links.staging.value(box->at()) : box->column() == FlowBox::Source ? m_links.sources.value(box->at()).path : t.path;
#ifdef Q_OS_WIN
        QAction* show = m->addAction(QStringLiteral("Show in Explorer"), this, [path] { showInFolder(path); });
#else
        QAction* show = m->addAction(QStringLiteral("Show in Files"), this, [path] { showInFolder(path); });
#endif
        menus::setAvailable(show, QFileInfo(path).isDir(), QStringLiteral("This folder isn't there now."));
    }
    m->addSeparator();
    QAction* gone = m->addAction(QStringLiteral("Remove from Packrat"), this, [this, mine] { if (mine) remove(mine); });
    gone->setShortcut(QKeySequence(Qt::Key_Delete));
    gone->setToolTip(QStringLiteral("Only its box goes. The folder and its files stay as they are."));
    menus::giveIcons(m);
    return m;
}

// ---------------------------------------------------------------------------------------------------------------
// Folders let go over it, the mouse and the keys

int FlowView::columnAt(const QPoint& canvas) const
{
    for (int c = 0; c < 3; ++c) {
        const int left = c == 0 ? 0 : (m_columns[c - 1].right() + m_columns[c].left()) / 2, right = c == 2 ? m_wide : (m_columns[c].right() + m_columns[c + 1].left()) / 2;
        if (canvas.x() >= left && canvas.x() <= right) return c;
    }
    return -1;
}

QRect FlowView::takes(const QPoint& global) const
{
    if (!isVisible()) return {};
    const int c = columnAt(m_canvas->mapFromGlobal(global));
    if (c < 0) return {};
    const QRect r = m_columns[c].adjusted(0, -4, 0, 0).intersected(QRect(m_canvas->mapFrom(m_scroll->viewport(), QPoint(0, 0)), m_scroll->viewport()->size()).adjusted(0, -4, 0, 0));
    return QRect(m_canvas->mapToGlobal(r.topLeft()), r.size());
}

void FlowView::take(const QPoint& global, const QString& folder)
{
    if (const int c = columnAt(m_canvas->mapFromGlobal(global)); c >= 0) addFolder(FlowBox::Column(c), folder);
}

void FlowView::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Delete && m_chosen >= 0) return unlinkChosen();
    if (e->key() == Qt::Key_Escape && m_chosen >= 0) return chooseLine(-1);
    QWidget::keyPressEvent(e);
}

bool FlowView::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_page) {
        if (e->type() == QEvent::Resize) fit();
        return QWidget::eventFilter(o, e);
    }
    if (o != m_canvas) return QWidget::eventFilter(o, e);
    switch (e->type()) {
    case QEvent::Paint: {
        QPainter p(m_canvas);
        paintLines(p);
        return true;
    }
    case QEvent::Resize:
        if (m_scroll->viewport()->width() != m_wide) place();
        break;
    case QEvent::MouseMove: {
        const int at = lineAt(static_cast<QMouseEvent*>(e)->pos());
        if (at == m_hot) break;
        m_hot = at;
        m_canvas->setCursor(at >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        m_canvas->setToolTip(at < 0 ? QString() : QStringLiteral("From %1 to %2. Click the line and press Del to unlink them.").arg(m_lines.at(at).from->name(), m_lines.at(at).to->name()));
        m_canvas->update();
        break;
    }
    case QEvent::Leave:
        m_hot = -1;
        m_canvas->update();
        break;
    case QEvent::MouseButtonPress: {
        const auto* me = static_cast<QMouseEvent*>(e);
        const int at = lineAt(me->pos());
        chooseLine(at);
        if (at >= 0) setFocus(Qt::MouseFocusReason);
        return at >= 0;
    }
    case QEvent::ContextMenu: {
        const auto* ce = static_cast<QContextMenuEvent*>(e);
        const int at = lineAt(ce->pos());
        if (at < 0) break;
        lineMenu(at, ce->globalPos());
        return true;
    }
    default: break;
    }
    return QWidget::eventFilter(o, e);
}
