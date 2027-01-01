#include "WayView.h"

#include "Asks.h"
#include "CardBoard.h"
#include "Cards.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "ListTable.h"
#include "MenuHelp.h"
#include "PageTable.h"
#include "ServerDialog.h"
#include "Settings.h"
#include "SshConnection.h"
#include "StagingPage.h"
#include "Themes.h"
#include "TransferPage.h"
#include "WayRunner.h"
#include "WrapRow.h"
#include "core/Format.h"
#include "core/JobBook.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace way = core::way;
using way::Shown;
using way::Trouble;
using core::fmt::count;
using core::fmt::countOf;

namespace {

const QString kSteps = QStringLiteral("STEPS");
const QString kFiles = QStringLiteral("FILES");
const QString kDetails = QStringLiteral("DETAILS");
constexpr int kGap = 32, kRowGap = 10;               // between the steps: an arrow has room; and between two rows of them

const themes::Theme& look() { return themes::now() ? *themes::now() : themes::forChoice(QStringLiteral("dark")); }
QColor tint(const char* key) { return QColor(look().c(QLatin1String(key))); }

QFont strong(QFont f)
{
    f.setWeight(QFont::DemiBold);
    return f;
}
QFont smaller(QFont f)
{
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.9 : 9);
    return f;
}

QString files(qint64 n) { return countOf(n, QStringLiteral("file"), QStringLiteral("files")); }
QString native(const QString& folder) { return QDir::toNativeSeparators(folder); }
QString lowered(const QString& s) { return s.left(1).toLower() + s.mid(1); }

// The four circles of a file and the lines between them, and its two-line name.
class WayCell : public HoverDelegate {
public:
    using HoverDelegate::HoverDelegate;

    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QSize z = HoverDelegate::sizeHint(o, i);
        const QFontMetrics fm(o.font), small(smaller(o.font));
        const int c = i.column();
        if (c == WayRows::File) z.setWidth(qMax(fm.horizontalAdvance(i.data().toString()), small.horizontalAdvance(i.data(WayRows::UnderRole).toString())) + 24);
        else if (c < WayRows::Now) z.setWidth(60);
        else z.setWidth(fm.horizontalAdvance(i.data().toString()) + 24);
        return z;
    }

protected:
    void paintCell(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        QStyleOptionViewItem opt(o);
        initStyleOption(&opt, i);
        opt.text.clear();
        o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, o.widget);
        const QString text = i.data().toString();
        const QRect r = o.rect.adjusted(10, 0, -10, 0);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (i.column() == WayRows::File) {
            const QFont small = smaller(o.font);
            const QFontMetrics fm(o.font), sm(small);
            const QString under = i.data(WayRows::UnderRole).toString();
            const int top = r.top() + (r.height() - fm.height() - sm.height() - 1) / 2;
            p->setPen(tint("text"));
            p->drawText(QRect(r.left(), top, r.width(), fm.height()), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(text, Qt::ElideMiddle, r.width()));
            p->setFont(small);
            p->setPen(onChosen(tint("muted"), o.state & QStyle::State_Selected));
            p->drawText(QRect(r.left(), top + fm.height() + 1, r.width(), sm.height()), Qt::AlignVCenter | Qt::AlignLeft, sm.elidedText(under, Qt::ElideMiddle, r.width()));
        } else if (i.column() < WayRows::Now) {
            circle(p, o, i);
        } else {
            const QString tone = i.data(WayRows::ToneRole).toString();
            p->setPen(tone.isEmpty() ? tint("text") : tint(tone.toLatin1().constData()));
            const bool right = i.column() == WayRows::Since;
            p->drawText(r, Qt::AlignVCenter | (right ? Qt::AlignRight : Qt::AlignLeft), o.fontMetrics.elidedText(text, Qt::ElideRight, r.width()));
        }
        p->restore();
    }

private:
    void circle(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const
    {
        const int step = i.column() - WayRows::Downloaded;
        const auto shown = Shown(i.data(WayRows::ShownRole).toInt());
        const QPointF c(o.rect.left() + o.rect.width() / 2.0, o.rect.top() + o.rect.height() / 2.0);
        constexpr double radius = 10.5, apart = radius + 6;
        // To its neighbours, as long as they stand beside it.
        const QHeaderView* h = m_table->horizontalHeader();
        const auto beside = [&](int other) { return !h->isSectionHidden(other) && h->visualIndex(other) - h->visualIndex(i.column()) == other - i.column(); };
        QColor empty = tint("muted");                         // also seen on a chosen row
        empty.setAlphaF(0.4);
        const auto line = [&](double from, double to, bool done) {
            if (to - from < 1) return;
            p->setPen(QPen(done ? tint("ok") : empty, 1.5, Qt::SolidLine, Qt::FlatCap));
            p->setOpacity(done ? 0.75 : 1);
            p->drawLine(QPointF(from, c.y()), QPointF(to, c.y()));
            p->setOpacity(1);
        };
        if (step > 0 && beside(i.column() - 1))
            line(o.rect.left(), c.x() - apart, Shown(i.sibling(i.row(), i.column() - 1).data(WayRows::ShownRole).toInt()) == Shown::Done);
        if (step < way::StepCount - 1 && beside(i.column() + 1)) line(c.x() + apart, o.rect.right() + 1, shown == Shown::Done);

        QColor ring = empty, in = Qt::transparent;
        switch (shown) {
        case Shown::Done: ring = tint("ok"), in = tint("ok_bg"); break;
        case Shown::Look: ring = tint("warn"), in = tint("warn_bg"); break;
        case Shown::Busy:
        case Shown::Click:
            ring = in = tint("accent");
            in.setAlphaF(0.18);
            break;
        case Shown::Waits: ring = tint("muted"); break;
        case Shown::Empty: break;
        }
        p->setPen(QPen(ring, 1.6));
        p->setBrush(in);
        p->drawEllipse(c, radius, radius);
        p->setBrush(ring);
        switch (shown) {
        case Shown::Done:
            p->setPen(QPen(ring, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            p->drawPolyline(QPolygonF{{c.x() - 4, c.y() + 0.3}, {c.x() - 1.2, c.y() + 3.2}, {c.x() + 4.2, c.y() - 3}});
            break;
        case Shown::Look:
            p->setPen(QPen(ring, 2, Qt::SolidLine, Qt::RoundCap));
            p->drawLine(QPointF(c.x(), c.y() - 4.6), QPointF(c.x(), c.y() + 1));
            p->setPen(Qt::NoPen);
            p->drawEllipse(QPointF(c.x(), c.y() + 4.6), 1.25, 1.25);
            break;
        case Shown::Busy:
            p->setPen(Qt::NoPen);
            p->drawEllipse(c, 3.6, 3.6);
            break;
        case Shown::Click:
            p->setPen(QPen(ring, 1.9, Qt::SolidLine, Qt::RoundCap));
            for (const double x : {-2.4, 2.4}) p->drawLine(QPointF(c.x() + x, c.y() - 3.4), QPointF(c.x() + x, c.y() + 3.4));
            break;
        case Shown::Waits:
            p->setPen(Qt::NoPen);
            p->drawEllipse(c, 2, 2);
            break;
        case Shown::Empty: break;
        }
    }
};

QString stepWords(Shown s)
{
    switch (s) {
    case Shown::Done: return QStringLiteral("done");
    case Shown::Busy: return QStringLiteral("going on now");
    case Shown::Look: return QStringLiteral("needs a look");
    case Shown::Click: return QStringLiteral("waits for a click");
    case Shown::Waits: return QStringLiteral("waits for its turn");
    case Shown::Empty: break;
    }
    return QStringLiteral("not yet");
}

// A card's title row: a muted line beside the title, and what stands before Hide.
ElideLabel* beside(QLabel* title, const QList<QWidget*>& right = {})
{
    auto* row = qobject_cast<QHBoxLayout*>(title->parentWidget()->layout());
    auto* note = new ElideLabel;
    note->setObjectName(QStringLiteral("muted"));
    note->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    note->setAttribute(Qt::WA_TransparentForMouseEvents);          // the card is dragged there too
    row->setStretchFactor(title, 0);
    int at = row->indexOf(title) + 1;
    row->insertSpacing(at++, 6);
    row->insertWidget(at++, note, 1);
    for (QWidget* w : right) row->insertWidget(at++, w);
    return note;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The list

void WayRows::setRows(const QList<Row>& rows)
{
    const bool same = rows.size() == m_rows.size() &&
                      std::equal(rows.cbegin(), rows.cend(), m_rows.cbegin(), [](const Row& a, const Row& b) { return a.key == b.key; });
    if (!same) {
        beginResetModel();
        m_rows = rows;
        endResetModel();
        return;
    }
    int first = -1, last = -1;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i) == m_rows.at(i)) continue;
        m_rows[i] = rows.at(i);
        if (first < 0) first = i;
        last = i;
    }
    if (first >= 0) emit dataChanged(index(first, 0), index(last, ColumnCount - 1));
}

QVariant WayRows::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size()) return {};
    const Row& r = m_rows.at(index.row());
    const int c = index.column();
    const bool circle = c >= Downloaded && c <= Seen;
    switch (role) {
    case Qt::DisplayRole: return c == File ? r.title : c == Now ? r.now : c == Since ? r.since : QString();
    case Qt::ToolTipRole:
        if (circle) return QStringLiteral("%1: %2").arg(way::stepName(c - Downloaded), stepWords(Shown(r.shown[c - Downloaded])));
        return c == File ? r.title + QLatin1Char('\n') + r.under : c == Now ? r.now : r.sinceTip;
    case Qt::AccessibleTextRole: return circle ? QStringLiteral("%1: %2").arg(way::stepName(c - Downloaded), stepWords(Shown(r.shown[c - Downloaded]))) : data(index, Qt::DisplayRole);
    case SortRole: return c == File ? QVariant(r.title.toLower()) : circle ? QVariant(r.shown[c - Downloaded]) : c == Now ? QVariant(r.rank) : QVariant(r.at);
    case KeyRole: return r.key;
    case UnderRole: return r.under;
    case ToneRole: return c == Since ? QStringLiteral("muted") : c == Now ? r.tone : QString();
    case ShownRole: return circle ? r.shown[c - Downloaded] : 0;
    default: return {};
    }
}

QVariant WayRows::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || section < 0 || section >= ColumnCount) return {};
    if (role == Qt::DisplayRole) return QStringList{QStringLiteral("File"), QStringLiteral("Downloaded"), QStringLiteral("Named"), QStringLiteral("Sent"), QStringLiteral("Seen"), QStringLiteral("Now"), QStringLiteral("Since")}.at(section);
    if (role == Qt::TextAlignmentRole) return int(Qt::AlignVCenter | (section == Since ? Qt::AlignRight : section >= Downloaded && section <= Seen ? Qt::AlignHCenter : Qt::AlignLeft));
    return {};
}

// ---------------------------------------------------------------------------------------------------------------
// The steps

WayStep::WayStep(int step, const QString& icon, const QString& name, const QString& shortName, QWidget* parent)
    : QFrame(parent), m_step(step), m_icon(icon), m_name(name), m_short(shortName)
{
    setObjectName(QStringLiteral("wayStep"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(14, 10, 12, 10);
    v->setSpacing(6);
    auto* h = new QHBoxLayout;
    h->setSpacing(8);
    m_picture = new QLabel;
    m_picture->setFixedSize(20, 20);
    m_title = new QLabel(name);
    m_title->setFont(strong(m_title->font()));
    m_box = new QComboBox;
    m_box->addItems({QStringLiteral("Manually"), QStringLiteral("Automatically")});
    m_box->setAccessibleName(name);
    h->addWidget(m_picture);
    h->addWidget(m_title, 1);
    h->addWidget(m_box);
    v->addLayout(h);
    m_line = new QLabel;
    m_line->setObjectName(QStringLiteral("muted"));
    m_line->setWordWrap(true);
    m_line->setTextFormat(Qt::RichText);
    m_line->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_line->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    v->addWidget(m_line, 1);
    connect(m_line, &QLabel::linkActivated, this, &WayStep::linkClicked);
    connect(m_box, &QComboBox::activated, this, [this](int i) {
        if ((i == 1) != m_self) emit chosen(m_step, i == 1);
    });
}

void WayStep::show(bool byItself, const QString& line, const QString& tip, const QString& whyNot)
{
    m_self = byItself;
    if (!m_box->view()->isVisible()) {
        const QSignalBlocker quiet(m_box);
        m_box->setCurrentIndex(byItself);
    }
    if (auto* m = qobject_cast<QStandardItemModel*>(m_box->model())) {
        QStandardItem* self = m->item(1);
        const bool can = whyNot.isEmpty() || byItself;
        if (self->isEnabled() != can) self->setEnabled(can);
        self->setToolTip(can ? QString() : whyNot);
    }
    m_box->setToolTip(!whyNot.isEmpty() && !byItself ? whyNot : QString());
    if (m_line->text() != line) m_line->setText(line);
    m_line->setToolTip(tip);
    applyLook();
}

void WayStep::applyLook()
{
    m_picture->setPixmap(icons::pixmap(m_icon, tint(m_self ? "accent" : "muted"), 20, devicePixelRatioF()));
    // (The style sheet of the app sets these up for its cards; a step is a smaller frame in one.)
    QColor edge = tint(m_self ? "accent" : "border");
    if (m_self) edge.setAlphaF(0.75);
    const QString css = QStringLiteral("QFrame#wayStep { background: %1; border: 1px solid %2; border-radius: 7px; }")
                            .arg(tint("input").name(), QStringLiteral("rgba(%1, %2, %3, %4)").arg(edge.red()).arg(edge.green()).arg(edge.blue()).arg(edge.alpha()));
    if (styleSheet() != css) setStyleSheet(css);
}

int WayStep::nameRoom(int width) const { return width - 14 - 12 - 20 - 8 - 8 - m_box->sizeHint().width(); }

int WayStep::leastWidth() const
{
    const QFontMetrics fm(strong(font()));
    return 14 + 12 + 20 + 8 + 8 + m_box->sizeHint().width() + fm.horizontalAdvance(m_short) + 6;
}

int WayStep::heightFor(int width) const
{
    // (28: the margins and the frame's own line at both sides. Two too few, and with some folder names the last line is cut.)
    return 24 + qMax(20, m_box->sizeHint().height()) + 6 + qMax(m_line->heightForWidth(qMax(40, width - 28)), m_line->fontMetrics().height());
}

void WayStep::resizeEvent(QResizeEvent* e)
{
    QFrame::resizeEvent(e);
    const QString name = QFontMetrics(strong(font())).horizontalAdvance(m_name) + 4 <= nameRoom(width()) ? m_name : m_short;
    if (m_title->text() != name) m_title->setText(name);
    m_title->setToolTip(name == m_name ? QString() : m_name);
}

WaySteps::WaySteps(const QList<WayStep*>& steps, QWidget* parent) : QWidget(parent), m_steps(steps)
{
    for (WayStep* s : steps) s->setParent(this);
    QSizePolicy p(QSizePolicy::Preferred, QSizePolicy::Preferred);
    p.setHeightForWidth(true);
    setSizePolicy(p);
}

int WaySteps::columns(int width) const
{
    int least = 0;
    for (const WayStep* s : m_steps) least = qMax(least, s->leastWidth());
    const int fits = (width + kGap) / (least + kGap);
    return fits >= 4 ? 4 : fits >= 2 ? 2 : 1;
}

int WaySteps::rowHeight(int width) const
{
    const int n = columns(width), each = (width - (n - 1) * kGap) / n;
    int high = 0;
    for (const WayStep* s : m_steps) high = qMax(high, s->heightFor(each));
    return high;
}

int WaySteps::heightForWidth(int w) const
{
    const int rows = (int(m_steps.size()) + columns(w) - 1) / columns(w);
    return rows * rowHeight(w) + (rows - 1) * kRowGap;
}

QSize WaySteps::sizeHint() const
{
    int least = 0;
    for (const WayStep* s : m_steps) least = qMax(least, s->leastWidth());
    const int w = 4 * least + 3 * kGap;
    return {w, heightForWidth(w)};
}

QSize WaySteps::minimumSizeHint() const
{
    int least = 0;
    for (const WayStep* s : m_steps) least = qMax(least, s->leastWidth());
    return {least, rowHeight(least)};
}

void WaySteps::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    place();
}

void WaySteps::again()
{
    if (rowHeight(width()) == m_high) return;
    updateGeometry();
    place();
}

void WaySteps::place()
{
    m_high = rowHeight(width());
    const int n = columns(width()), each = (width() - (n - 1) * kGap) / n, high = m_high;
    for (int i = 0; i < m_steps.size(); ++i) m_steps.at(i)->setGeometry((i % n) * (each + kGap), (i / n) * (high + kRowGap), each, high);
}

void WaySteps::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    const int n = columns(width());
    for (int i = 0; i + 1 < m_steps.size(); ++i) {
        if (i % n == n - 1) continue;                          // the next one is in the next row
        const QRect r = m_steps.at(i)->geometry();
        icons::paint(&p, QStringLiteral("forward"), QRectF(r.right() + 1 + (kGap - 18) / 2.0, r.center().y() - 8.5, 18, 18), tint("muted"));
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The tab

WayView::WayView(Settings& s, StagingPage* page, WayRunner* runner) : m_s(s), m_page(page), m_way(runner)
{
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* holder = new QWidget;
    auto* h = new QHBoxLayout(holder);
    gaps::page(h);
    m_board = new CardBoard(s, QStringLiteral("staging_way"));
    h->addWidget(m_board);
    v->addWidget(holder, 1);
    buildSteps();
    buildFiles();
    buildDetails();
    m_board->cards()->setMain(kFiles);
    m_board->finish({kFiles});
    v->addWidget(buildBottom());
    connect(m_board, &CardBoard::changed, this, &WayView::settingsChanged);
    connect(m_way, &WayRunner::changed, this, [this] {
        if (isVisible()) fill();
        else m_stale = true;
    });
    applyLook();
}

void WayView::buildSteps()
{
    QVBoxLayout* b = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Right, kSteps, &b, &title);
    m_stepsNote = beside(title);
    m_steps = {new WayStep(way::Downloaded, QStringLiteral("download"), QStringLiteral("Downloaded"), QStringLiteral("Downloaded")),
               new WayStep(way::Named, QStringLiteral("rename"), QStringLiteral("Named"), QStringLiteral("Named")),
               new WayStep(way::Sent, QStringLiteral("up"), QStringLiteral("Sent"), QStringLiteral("Sent")),
               new WayStep(way::Seen, QStringLiteral("jellyfin"), QStringLiteral("Seen by Jellyfin"), QStringLiteral("Seen"))};
    for (WayStep* s : std::as_const(m_steps)) connect(s, &WayStep::chosen, this, &WayView::stepChosen);
    connect(m_steps.at(way::Sent), &WayStep::linkClicked, this, &WayView::hoursMenu);
    b->addWidget(m_row = new WaySteps(m_steps));
}

void WayView::buildFiles()
{
    QVBoxLayout* b = nullptr;
    QLabel* title = nullptr;
    m_board->add(CardBoard::Right, kFiles, &b, &title);
    m_showName = new QLabel(QStringLiteral("Show"));
    m_showName->setObjectName(QStringLiteral("muted"));
    m_show = new QComboBox;
    m_showName->setBuddy(m_show);
    m_show->addItem(QStringLiteral("All of Today"), QStringLiteral("today"));
    m_show->addItem(QStringLiteral("Need a Look"), QStringLiteral("look"));
    m_show->addItem(QStringLiteral("On Their Way"), QStringLiteral("way"));
    m_show->addItem(QStringLiteral("Arrived"), QStringLiteral("arrived"));
    m_show->addItem(QStringLiteral("Left Out"), QStringLiteral("out"));
    m_show->addItem(QStringLiteral("Here Before"), QStringLiteral("before"));
    m_show->setItemData(0, QStringLiteral("What needs a look, what is on its way, and what arrived today."), Qt::ToolTipRole);
    m_show->setItemData(5, QStringLiteral("What lay in the staging folder before this was used. None of it moves automatically."), Qt::ToolTipRole);
    m_show->setCurrentIndex(qMax(0, m_show->findData(m_s.wayShow)));
    m_filesNote = beside(title, {m_showName, m_show});
    connect(m_board->cards(), &Cards::toggled, this, [this](const QString& card, bool open) {
        if (card == kFiles) {
            m_show->setVisible(open);
            m_showName->setVisible(open);
        } else if (card == kDetails) {
            m_fold->setVisible(!open);                       // (its menu folds it; then there has to be a way back)
        }
    });
    if (!m_board->cards()->isOpen(kFiles)) {
        m_show->hide();
        m_showName->hide();
    }
    connect(m_show, &QComboBox::currentIndexChanged, this, [this] {
        m_s.wayShow = m_show->currentData().toString();
        m_table->selectionModel()->clearSelection();
        m_opened = false;                                    // the first one of the new list is chosen
        fill();
        emit settingsChanged();
    });

    // What was in the folder before: said, and left to the person.
    m_before = new QFrame;
    auto* row = new WrapRow(12);
    row->setContentsMargins(0, 0, 0, 0);
    m_before->setLayout(row);
    m_beforeText = new QLabel;
    m_beforeText->setObjectName(QStringLiteral("muted"));
    row->addWidget(m_beforeText);
    const auto link = [row](const QString& text, const QString& tip) {
        auto* t = new QToolButton;
        t->setObjectName(QStringLiteral("link"));
        t->setText(text);
        t->setToolTip(tip);
        t->setCursor(Qt::PointingHandCursor);
        row->addWidget(t);
        return t;
    };
    m_beforeShow = link(QStringLiteral("Show Them"), QStringLiteral("Lists them, so you can choose which ones go on their way."));
    m_beforeAll = link(QStringLiteral("Put Them on Their Way…"), QStringLiteral("All of them go through the four steps, as new files do."));
    m_beforeHide = link(QStringLiteral("Hide This Line"), QStringLiteral("They stay where they are. Show: Here Before lists them at any time."));
    connect(m_beforeShow, &QToolButton::clicked, this, [this] {
        show(QStringLiteral("before"));
        m_table->setFocus();                         // (the line with this button is gone now)
    });
    connect(m_beforeAll, &QToolButton::clicked, this, &WayView::putAllOnTheirWay);
    connect(m_beforeHide, &QToolButton::clicked, this, [this] {
        m_s.wayBeforeHidden = m_way->book().folder();
        fillFiles();
        emit settingsChanged();
    });
    b->addWidget(m_before);

    m_rows = new WayRows(this);
    m_sort = new QSortFilterProxyModel(this);
    m_sort->setSourceModel(m_rows);
    m_sort->setSortRole(WayRows::SortRole);
    m_table = new ListTable;
    m_table->setModel(m_sort);
    m_table->setItemDelegate(new WayCell(m_table));
    m_table->setOwnRows(true);
    m_table->verticalHeader()->setDefaultSectionSize(48);
    m_table->setMinimumHeight(180);                  // three files
    ListColumns columns{QStringLiteral("staging_way"), {380, 98, 88, 88, 88, 340, 90}, WayRows::File, 250, 46, WayRows::Now, Qt::AscendingOrder};
    columns.least = {0, 0, 0, 0, 0, 170, 0};
    columns.goFirst = {WayRows::Since};
    columns.longest = {{WayRows::Now, QStringLiteral("Being downloaded: 23%, 88.8 MB/s, 10 min left")}};
    m_table->setColumns(columns, &m_s.wayTableState, &m_s.tablesKeepWidths);
    connect(m_table, &ListTable::columnsChanged, this, &WayView::settingsChanged);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QWidget::customContextMenuRequested, this, &WayView::rowMenu);
    connect(m_table, &QAbstractItemView::doubleClicked, this, [this] { run(act()); });
    m_table->installEventFilter(this);
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_filling) return;
        fillDetails();
        fillButtons();
    });
    m_empty = new pagetable::EmptyText(m_table);
    b->addWidget(m_table, 1);
}

void WayView::buildDetails()
{
    QVBoxLayout* b = nullptr;
    m_board->add(CardBoard::Right, kDetails, &b, &m_title);
    for (QToolButton* t : m_title->parentWidget()->findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly)) m_fold = t;
    m_fold->setVisible(!m_board->cards()->isOpen(kDetails));
    auto* h = new QHBoxLayout;
    h->setSpacing(12);
    auto* text = new QVBoxLayout;
    text->setSpacing(4);
    m_head = new QLabel;
    m_more = new QLabel;
    m_more->setObjectName(QStringLiteral("muted"));
    for (QLabel* l : {m_head, m_more}) {
        l->setWordWrap(true);
        l->setTextFormat(Qt::PlainText);
        l->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        text->addWidget(l);
    }
    text->addStretch();
    h->addLayout(text, 1);
    m_play = new QPushButton(QStringLiteral("Play"));
    m_play->setToolTip(QStringLiteral("Plays the download, to see what it is."));
    m_out = new QPushButton(QStringLiteral("Leave Out"));
    m_out->setToolTip(QStringLiteral("Takes it off this way. Nothing is deleted, and Put Back brings it back."));
    h->addWidget(m_play, 0, Qt::AlignVCenter);
    h->addWidget(m_out, 0, Qt::AlignVCenter);
    b->addLayout(h);
    connect(m_play, &QPushButton::clicked, this, &WayView::play);
    connect(m_out, &QPushButton::clicked, this, &WayView::leaveOut);
}

QWidget* WayView::buildBottom()
{
    auto* bar = new QFrame;
    bar->setObjectName(QStringLiteral("bottomBar"));
    auto* h = new QHBoxLayout(bar);
    h->setContentsMargins(14, 10, 14, 10);
    h->setSpacing(10);
    m_note = new ElideLabel;
    m_note->setObjectName(QStringLiteral("muted"));
    m_note->setText(QStringLiteral("The downloads themselves are never renamed or moved."));
    h->addWidget(m_note, 1);
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setToolTip(QStringLiteral("Looks for new files in the staging folder now."));
    m_pause = new QPushButton(QStringLiteral("Pause All"));
    m_scan = new QPushButton(QStringLiteral("Scan the Library"));
    m_scan->setToolTip(QStringLiteral("Jellyfin looks for all files that were sent and wait for it."));
    m_main = new QPushButton(words(Choose, false));
    m_main->setObjectName(QStringLiteral("primary"));
    for (QPushButton* b : {m_refresh, m_pause, m_scan, m_main}) h->addWidget(b);
    connect(m_refresh, &QPushButton::clicked, this, &WayView::refresh);
    connect(m_pause, &QPushButton::clicked, this, [this] { m_way->setPaused(!m_way->book().paused()); });
    connect(m_scan, &QPushButton::clicked, this, [this] { m_way->scanLibrary(); });
    connect(m_main, &QPushButton::clicked, this, [this] { run(act()); });
    return bar;
}

void WayView::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    m_way->open();
    fill();
}

bool WayView::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_table && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && k->modifiers() == Qt::NoModifier && !chosen().isEmpty()) {
            run(act());
            return true;
        }
        if (k->key() == Qt::Key_Delete && k->modifiers() == Qt::NoModifier && !chosen().isEmpty()) {
            leaveOut();
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}

QString WayView::statusText() const
{
    const int n = m_way->book().counts(m_way->now()).look;
    if (n) return n == 1 ? QStringLiteral("1 Needs a Look") : QStringLiteral("%1 Need a Look").arg(count(n));
    return m_way->book().paused() ? QStringLiteral("Paused") : QString();
}

QString WayView::statusTone() const { return m_way->book().counts(m_way->now()).look ? QStringLiteral("warn") : QStringLiteral("idle"); }

void WayView::applyLook()
{
    for (WayStep* s : std::as_const(m_steps)) s->applyLook();
    m_play->setIcon(icons::icon(QStringLiteral("play"), tint("text"), 16));
    m_stale = true;
    if (isVisible()) fill();
    else fillButtons();
    m_table->viewport()->update();
    update();
}

void WayView::resetView()
{
    m_board->cards()->resetView();
    show(QStringLiteral("today"));
    m_table->resetColumns();
}

void WayView::selectAll() { m_table->selectAll(); }
void WayView::keepState() { m_table->keepState(); }

QList<Page::Doing> WayView::doing() const
{
    QList<Page::Doing> l;
    for (const way::File* f : m_way->book().all())
        if (f->state == way::State::Busy && f->step == way::Sent && !f->leftOut)
            l << Page::Doing{QStringLiteral("On Its Way"), f->title.isEmpty() ? f->name() : f->title, f->share, f->speed};
    return l;
}

void WayView::refresh()
{
    m_way->refresh();
    if (!m_way->isSample()) m_page->readAgain();
}

void WayView::show(const QString& what)
{
    const int i = m_show->findData(what);
    if (i >= 0) m_show->setCurrentIndex(i);
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

void WayView::fill()
{
    m_stale = false;
    fillSteps();
    fillFiles();
    fillDetails();
    fillButtons();
}

void WayView::fillSteps()
{
    const way::Book& book = m_way->book();
    const auto safe = [](const QString& s) { return core::fmt::breakable(s).toHtmlEscaped(); };
    const QString folder = m_page->stagingFolder().isEmpty() ? QStringLiteral("the staging folder") : safe(m_page->stagingNames());
    const bool several = m_page->stagingFolders().size() > 1;
    const QString server = safe(m_way->world().server);
    const TransferPage::Goal goal = m_way->isSample() ? TransferPage::Goal{} : m_way->goal();
    for (int k = 0; k < way::StepCount; ++k) {
        const bool self = book.byItself(k);
        const QString why = m_way->whyNot(k);
        QString line, tip;
        switch (k) {
        case way::Downloaded:
            line = m_way->folderAway() ? (several ? QStringLiteral("None of the staging folders can be reached right now") : QStringLiteral("The folder %1 can't be reached right now").arg(folder))
                   : self              ? (several ? QStringLiteral("Watches %1") : QStringLiteral("Watches the folder %1")).arg(folder)
                                       : QStringLiteral("Refresh looks for new files in %1").arg(folder);
            tip = QStringLiteral("A file counts as downloaded only when all of it is there.");
            break;
        case way::Named:
            line = self ? QStringLiteral("Sure matches only, others wait for a look") : QStringLiteral("Add to Source Folder on the tab Files");
            tip = QStringLiteral("The names are made in %1.").arg(safe(m_page->sourceNames()));
            break;
        case way::Sent: {
            const QString hours = book.hours().isEmpty() ? QStringLiteral("at any time") : lowered(core::jobs::quietText(book.hours()));
            line = self ? QStringLiteral("To %1, <a href=\"hours\" style=\"color:%2; text-decoration:none\">%3</a>").arg(server, tint("accent").name(), hours.toHtmlEscaped())
                        : QStringLiteral("Start Transfer on the Transfer page");
            if (self && goal.takeOut) line += QStringLiteral(". What was sent is taken out of the source folder");
            tip = goal.root.isEmpty() ? QStringLiteral("One after another, and never over another file.")
                                      : QStringLiteral("To %1, one after another, and never over another file.").arg(goal.folder ? native(goal.root) : goal.name + QStringLiteral(": ") + goal.root);
            break;
        }
        default:
            line = self ? QStringLiteral("Scans the library, then looks if it is there") : QStringLiteral("Scan and look with one click");
            tip = QStringLiteral("One scan for all files that arrived together.");
            break;
        }
        const bool bad = !why.isEmpty() && (self || k == way::Seen);
        if (bad) {
            line = k == way::Seen && !m_way->jellyfinKnown() ? QStringLiteral("Needs the sign-in on the Jellyfin page, or an API key") : why.toHtmlEscaped();
            if (self) line = QStringLiteral("<span style=\"color:%1\">%2</span>").arg(tint("warn").name(), line);
            tip = why;
        }
        m_steps.at(k)->show(self, line, tip, why);
    }
    m_row->again();
    m_stepsNote->setText(book.paused()                          ? QStringLiteral("Paused: nothing is started until Resume.")
                         : book.anyByItself()                   ? QStringLiteral("Each step goes automatically or waits for a click.")
                         : book.explained(0) || book.explained(1) || book.explained(2) || book.explained(3) ? QStringLiteral("Every step waits for a click.")
                                                                : QStringLiteral("This is how it starts: every step waits for a click."));
}

bool WayView::isIn(const way::File& f, const QString& what, const QDateTime& now)
{
    if (what == QLatin1String("before")) return f.before;
    if (what == QLatin1String("out")) return f.leftOut;
    if (f.before || f.leftOut) return false;
    if (what == QLatin1String("arrived")) return f.arrived();
    if (what == QLatin1String("look")) return !f.arrived() && f.state == way::State::Look;
    if (what == QLatin1String("way")) return !f.arrived() && f.state != way::State::Look;
    return !f.arrived() || f.since.toLocalTime().date() == now.toLocalTime().date();
}

void WayView::fillFiles()
{
    const way::Book& book = m_way->book();
    const QDateTime now = m_way->now();
    const way::World w = m_way->world();
    const way::Counts c = book.counts(now);
    const QString what = m_show->currentData().toString();
    const QLocale l = QLocale::system();
    QList<WayRows::Row> rows;
    for (const way::File* f : book.all()) {
        if (!isIn(*f, what, now)) continue;
        WayRows::Row r;
        r.key = f->key;
        r.title = f->title.isEmpty() ? f->name() : f->title;
        const QString size = f->bytes > 0 ? core::fmt::size(f->bytes) : QStringLiteral("no size yet");
        r.under = f->title.isEmpty() ? size : f->name() + QStringLiteral(", ") + size;
        r.now = book.nowText(*f, w, now);
        for (int k = 0; k < way::StepCount; ++k) r.shown[k] = int(book.shown(*f, k));
        const bool quiet = f->before || f->leftOut;
        r.tone = quiet ? QStringLiteral("muted") : f->arrived() ? QStringLiteral("ok") : f->state == way::State::Look ? QStringLiteral("warn")
                 : f->state == way::State::Rest && book.shown(*f, f->step) != Shown::Click ? QStringLiteral("muted") : QString();
        const QDateTime since = f->since.toLocalTime();
        if (since.isValid()) {
            r.since = since.date() == now.toLocalTime().date() ? l.toString(since.time(), QLocale::ShortFormat) : core::fmt::when(f->since, now);
            r.sinceTip = core::fmt::moment(f->since, now);
        }
        r.at = f->since.toMSecsSinceEpoch();
        r.rank = int(rows.size());
        rows << r;
    }
    // The chosen ones stay chosen, also when others came or went.
    const QStringList keys = chosen();
    const QString current = m_table->currentIndex().data(WayRows::KeyRole).toString();
    const int scroll = m_table->verticalScrollBar()->value();
    m_filling = true;
    bool reset = false;
    const QMetaObject::Connection c1 = connect(m_rows, &QAbstractItemModel::modelReset, this, [&reset] { reset = true; });
    m_rows->setRows(rows);
    disconnect(c1);
    if (reset) {
        const QSet<QString> want(keys.cbegin(), keys.cend());
        QItemSelection again;
        QModelIndex at;
        for (int i = 0; i < m_sort->rowCount(); ++i) {
            const QString key = m_sort->index(i, 0).data(WayRows::KeyRole).toString();
            if (want.contains(key)) again.select(m_sort->index(i, 0), m_sort->index(i, WayRows::ColumnCount - 1));
            if (key == current) at = m_sort->index(i, 0);
        }
        if (at.isValid()) m_table->selectionModel()->setCurrentIndex(at, QItemSelectionModel::NoUpdate);
        m_table->selectionModel()->select(again, QItemSelectionModel::ClearAndSelect);
        if (m_nextRow >= 0 && again.isEmpty() && m_sort->rowCount() > 0)
            m_table->selectionModel()->setCurrentIndex(m_sort->index(qMin(m_nextRow, m_sort->rowCount() - 1), 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        m_nextRow = -1;
        m_table->verticalScrollBar()->setValue(scroll);
    }
    if (!m_opened && !rows.isEmpty()) {              // the list was just opened: its first file is chosen
        m_opened = true;
        if (chosen().isEmpty()) m_table->selectionModel()->setCurrentIndex(m_sort->index(0, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    m_filling = false;

    QString note = way::Book::countText(c);
    if (what == QLatin1String("arrived")) note = QStringLiteral("%1 arrived").arg(count(c.arrived));
    else if (what == QLatin1String("out")) note = QStringLiteral("%1 left out").arg(count(c.leftOut));
    else if (what == QLatin1String("before")) note = QStringLiteral("%1 in the folder from before").arg(count(c.before));
    m_filesNote->setText(note);

    const bool said = c.before > 0 && what != QLatin1String("before") && m_s.wayBeforeHidden != book.folder();
    if (said) m_beforeText->setText(c.before == 1 ? QStringLiteral("1 file was here already and stays where it is.") : QStringLiteral("%1 files were here already and stay where they are.").arg(count(c.before)));
    m_beforeShow->setText(c.before == 1 ? QStringLiteral("Show It") : QStringLiteral("Show Them"));
    m_beforeAll->setText(c.before == 1 ? QStringLiteral("Put It on Its Way…") : QStringLiteral("Put Them on Their Way…"));
    if (m_before->isHidden() == said) m_before->setVisible(said);

    const QString folder = m_page->stagingNames();
    QString nothing;
    if (what == QLatin1String("look")) nothing = QStringLiteral("Nothing Needs a Look\nEvery file goes on, or waits for a click.");
    else if (what == QLatin1String("way")) nothing = QStringLiteral("Nothing on Its Way");
    else if (what == QLatin1String("arrived")) nothing = QStringLiteral("Nothing Has Arrived Yet\nA file is listed here once Jellyfin shows it.");
    else if (what == QLatin1String("out")) nothing = QStringLiteral("Nothing Is Left Out\nLeave Out takes a file off this way. It isn't deleted, and Put Back brings it back.");
    else if (what == QLatin1String("before")) nothing = QStringLiteral("Nothing From Before\nWhat lay in the staging folder before the first look is listed here.");
    else if (m_page->stagingFolder().isEmpty()) nothing = QStringLiteral("No Staging Folder Yet\nChoose one on the tab Files: new downloads are found there.");
    else if (m_way->folderAway()) nothing = QStringLiteral("The Folder Can't Be Reached\n%1 can't be read right now. It is looked for again automatically.").arg(core::fmt::breakable(folder));
    else nothing = QStringLiteral("Nothing on Its Way\n%1").arg(book.byItself(way::Downloaded) ? QStringLiteral("New files in %1 appear here automatically.").arg(core::fmt::breakable(folder))
                                                                                             : QStringLiteral("Refresh looks for new files in %1. With Downloaded set to Automatically they appear here on their own.").arg(core::fmt::breakable(folder)));
    m_empty->show(nothing, rows.isEmpty());
}

void WayView::fillDetails()
{
    const QStringList keys = chosen();
    const way::Book& book = m_way->book();
    const way::File* f = first();
    QString title = kDetails, head, more;
    if (!f) {
        head = m_rows->rows().isEmpty() ? QStringLiteral("There is no file to choose yet.") : QStringLiteral("Choose a file to see how far it is and what can be done.");
    } else if (keys.size() == 1) {
        title = f->title.isEmpty() ? f->name() : f->title;             // (names stay as they are written)
        head = book.headText(*f, m_way->world(), m_way->now());
        more = book.moreText(*f, m_way->world(), m_way->now());
    } else {
        title = QStringLiteral("%1 FILES").arg(count(keys.size()));
        int looks = 0;
        for (const QString& k : keys)
            if (const way::File* x = book.find(k)) looks += x->state == way::State::Look && !x->arrived() && !x->leftOut && !x->before;
        head = QStringLiteral("%1 are chosen%2.").arg(files(keys.size()), looks ? QStringLiteral(", %1 of them %2 a look").arg(count(looks), looks == 1 ? QStringLiteral("needs") : QStringLiteral("need")) : QString());
        more = QStringLiteral("The button at the bottom is for all of them that it fits.");
    }
    if (m_title->text() != title) m_title->setText(title);
    if (m_head->text() != core::fmt::breakable(head)) m_head->setText(core::fmt::breakable(head));
    if (m_more->text() != core::fmt::breakable(more)) m_more->setText(core::fmt::breakable(more));
    // Always room for one line more than the usual two: the list above it doesn't move when another file is chosen.
    m_head->parentWidget()->setMinimumHeight(m_head->fontMetrics().lineSpacing() * 2 + m_more->fontMetrics().lineSpacing() + 4);

    menus::setAvailable(m_play, keys.size() == 1, keys.isEmpty() ? QStringLiteral("Choose a file first.") : QStringLiteral("Choose one file to play it."));
    const QString noOut = whyNoOut();
    menus::setAvailable(m_out, noOut.isEmpty(), noOut);
}

void WayView::fillButtons()
{
    const way::Book& book = m_way->book();
    const bool paused = book.paused();
    m_refresh->setVisible(!book.byItself(way::Downloaded));
    if (m_pause->text() != (paused ? QLatin1String("Resume") : QLatin1String("Pause All"))) {
        m_pause->setMinimumWidth(m_pause->isVisible() ? m_pause->width() : 0);      // (one word is shorter: nothing jumps)
        m_pause->setText(paused ? QStringLiteral("Resume") : QStringLiteral("Pause All"));
    }
    m_pause->setIcon(icons::icon(paused ? QStringLiteral("play") : QStringLiteral("pause"), tint("text"), 16));
    bool going = paused || book.anyByItself();
    int waiting = 0;
    for (const way::File* f : book.all()) {
        if (f->before || f->leftOut || f->arrived()) continue;
        going |= f->asked;
        waiting += f->step == way::Seen && f->state != way::State::Busy;
    }
    menus::setAvailable(m_pause, going, QStringLiteral("Every step waits for a click, so there is nothing to pause."));
    if (going) m_pause->setToolTip(paused ? QStringLiteral("Goes on where it was.") : QStringLiteral("Nothing new is started until Resume. What is being sent goes on from there later."));
    const QString seen = m_way->whyNot(way::Seen);
    menus::setAvailable(m_scan, waiting > 0 && seen.isEmpty() && !paused, waiting == 0 ? QStringLiteral("No file waits for Jellyfin.") : !seen.isEmpty() ? seen : QStringLiteral("It is paused: Resume first."));

    const Act a = act();
    const way::File* f = first();
    // As wide as its longest words: the other buttons stay where they are.
    int widest = 0;
    for (const Act x : {Choose, Add, Send, SignIn, Look, Again, Back, Open, Target})
        for (const bool before : {false, true}) {
            m_main->setText(words(x, before));
            widest = qMax(widest, m_main->sizeHint().width());
        }
    m_main->setText(words(a == Nothing ? Choose : a, f && f->before));
    m_main->setMinimumWidth(widest);
    const QString why = whyNot(a);
    m_main->setEnabled(why.isEmpty());
    m_main->setToolTip(why);
}

// ---------------------------------------------------------------------------------------------------------------
// What can be done

QStringList WayView::chosen() const
{
    QModelIndexList rows = m_table->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    QStringList l;
    for (const QModelIndex& i : std::as_const(rows)) l << i.data(WayRows::KeyRole).toString();
    return l;
}

void WayView::choose(const QString& key)
{
    for (int i = 0; i < m_sort->rowCount(); ++i)
        if (m_sort->index(i, 0).data(WayRows::KeyRole).toString() == key) {
            m_table->selectionModel()->setCurrentIndex(m_sort->index(i, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            m_table->scrollTo(m_sort->index(i, 0));
            return;
        }
}

const way::File* WayView::first() const
{
    const QStringList keys = chosen();
    return keys.isEmpty() ? nullptr : m_way->book().find(keys.first());
}

QString WayView::words(Act a, bool before)
{
    switch (a) {
    case Add: return QStringLiteral("Add to Source Folder");
    case Send: return QStringLiteral("Send Now");
    case SignIn: return QStringLiteral("Sign In…");
    case Look: return QStringLiteral("Scan and Look");
    case Again: return QStringLiteral("Try Again");
    case Back: return before ? QStringLiteral("Put on Its Way") : QStringLiteral("Put Back");
    case Open: return QStringLiteral("Open in Jellyfin");
    case Method: return QStringLiteral("Choose Method…");
    case Target: return QStringLiteral("Choose Target Folder…");
    default: return QStringLiteral("Choose Match…");
    }
}

WayView::Act WayView::actOf(const way::File& f)
{
    if (f.before || f.leftOut) return Back;
    if (f.arrived()) return Open;
    if (f.state == way::State::Look) {
        switch (f.trouble) {
        case Trouble::NoMatch:
        case Trouble::NotSure:
        case Trouble::SameName: return Choose;
        case Trouble::TakenOut: return Add;
        case Trouble::SignIn: return SignIn;
        case Trouble::Method: return Method;
        case Trouble::Target: return Target;
        case Trouble::CutOff: return Nothing;
        default: return Again;
        }
    }
    switch (f.step) {
    case way::Named: return f.sure ? Add : Choose;
    case way::Sent: return Send;
    case way::Seen: return Look;
    default: return Choose;
    }
}

WayView::Act WayView::act() const
{
    const way::File* f = first();
    if (!f) return Nothing;
    const Act a = actOf(*f);
    return a == Look && noJellyfin() ? SignIn : a;
}

bool WayView::noJellyfin() const { return !m_way->isSample() && !m_way->jellyfinKnown(); }

QString WayView::whyNot(Act a) const
{
    const QStringList keys = chosen();
    if (keys.isEmpty()) return QStringLiteral("Choose a file first.");
    const way::Book& book = m_way->book();
    if (book.paused() && (a == Add || a == Send || a == Look || a == Again)) return QStringLiteral("It is paused: Resume first.");
    QString why;
    for (const QString& k : keys) {                  // one it fits is enough
        const way::File* f = book.find(k);
        if (!f) continue;
        QString no;
        const bool there = !f->before && !f->leftOut && !f->arrived(), busy = f->state == way::State::Busy;
        const QString away = f->before ? QStringLiteral("Put it on its way first.") : f->leftOut ? QStringLiteral("Put it back first.") : QStringLiteral("Jellyfin has it already.");
        const QString early = f->step == way::Downloaded ? QStringLiteral("It isn't completely downloaded yet.") : QStringLiteral("It has no name yet.");
        switch (a) {
        case Nothing: no = f->trouble == Trouble::CutOff ? QStringLiteral("Its download was removed before it was complete: nothing can be done with half a file.") : early; break;
        case Choose:
            if (!there) no = away;
            else if (f->step == way::Downloaded) no = QStringLiteral("It isn't completely downloaded yet.");
            else if (busy) no = QStringLiteral("It gets its name right now.");
            else if (f->step > way::Named) no = QStringLiteral("It has its name already. Another match can be chosen on the tab Files.");
            break;
        case Add:
            if (!there) no = away;
            else if (f->trouble == Trouble::TakenOut) no.clear();
            else if (f->step == way::Downloaded) no = early;
            else if (f->step > way::Named) no = QStringLiteral("The source folder has it already.");
            else if (busy) no = QStringLiteral("It gets its name right now.");
            else if (!f->sure) no = QStringLiteral("Choose a match first.");
            else no = m_way->whyNot(way::Named);
            break;
        case Send:
            if (!there) no = away;
            else if (f->step < way::Sent) no = early;
            else if (f->step > way::Sent) no = QStringLiteral("It was sent already.");
            else if (busy) no = QStringLiteral("It is being sent right now.");
            else no = m_way->whyNot(way::Sent);
            break;
        case SignIn:
            if (f->trouble != Trouble::SignIn && !(f->step == way::Seen && there && noJellyfin())) no = QStringLiteral("It doesn't wait for a sign-in.");
            break;
        case Look:
            if (!there) no = away;
            else if (f->step < way::Seen) no = QStringLiteral("It wasn't sent yet.");
            else if (busy) no = QStringLiteral("Jellyfin is looking for it right now.");
            else no = m_way->whyNot(way::Seen);
            break;
        case Method:
            if (f->trouble != Trouble::Method) no = QStringLiteral("It doesn't wait for another method.");
            break;
        case Target:
            if (f->trouble != Trouble::Target) no = QStringLiteral("It doesn't wait for a target folder.");
            break;
        case Again:
            if (!there || f->state != way::State::Look) no = QStringLiteral("There is nothing to try again.");
            break;
        case Back:
            if (!f->before && !f->leftOut) no = QStringLiteral("It is on its way already.");
            break;
        case Open:
            if (!f->arrived()) no = QStringLiteral("Jellyfin doesn't have it yet.");
            else if (f->item.isEmpty() || m_way->jellyfinPage(f->item).isEmpty()) no = QStringLiteral("Its page in Jellyfin isn't known.");
            break;
        }
        if (no.isEmpty()) return {};
        if (why.isEmpty()) why = no;
    }
    return why;
}

void WayView::run(Act a)
{
    if (a == Nothing || !whyNot(a).isEmpty()) return;
    const QStringList all = chosen();
    const way::Book& book = m_way->book();
    QStringList keys;
    for (const QString& k : all) {
        const way::File* f = book.find(k);
        if (!f) continue;
        const Act own = actOf(*f);
        if (own == a || (a == Choose && own == Add && f->trouble == Trouble::None) || (a == Send && (own == Again || own == Method) && f->step == way::Sent) || (a == Look && own == Again && f->step == way::Seen)) keys << k;
    }
    if (a == SignIn && noJellyfin() && first() && first()->step == way::Seen) return emit m_page->pageWanted(QStringLiteral("jellyfin"));
    if (keys.isEmpty()) return;
    switch (a) {
    case Choose: {
        const QStringList rows = m_way->rowPaths(keys);
        if (rows.isEmpty()) {
            m_page->tell(QStringLiteral("The folder is being read again. Try it in a moment."), QStringLiteral("warn"));
            m_page->readAgain();
            return;
        }
        m_page->chooseMatchFor(rows);
        return;
    }
    case Add:
    case Send:
    case Look:
    case Again: m_way->ask(keys); return;
    case SignIn: signIn(); return;
    case Method: emit m_page->pageWanted(QStringLiteral("transfer/send")); return;
    case Target: m_way->chooseTargets(keys, window()); return;
    case Back:
        if (keys.size() > 5 && book.find(keys.first())->before) {
            if (!asks::sure(window(), {QStringLiteral("Put %1 on their way?").arg(files(keys.size())), QStringLiteral("They go through the four steps as new files do: what goes automatically is done with them too. The downloads themselves stay as they are."),
                                       QStringLiteral("Put on Their Way"), false, QStringLiteral("Put on Their Way")})) return;
        }
        putBack(keys);
        return;
    case Open: {
        const way::File* f = book.find(keys.first());
        if (f && !m_way->isSample()) QDesktopServices::openUrl(QUrl(m_way->jellyfinPage(f->item)));
        return;
    }
    case Nothing: return;
    }
}

QString WayView::whyNoOut() const
{
    QString why = QStringLiteral("Choose a file first.");
    for (const QString& k : chosen()) {
        const way::File* f = m_way->book().find(k);
        if (!f) continue;
        if (!f->leftOut && !f->arrived()) return {};
        why = f->leftOut ? QStringLiteral("It is left out already.") : QStringLiteral("It has arrived: there is nothing left to do with it.");
    }
    return why;
}

void WayView::leaveOut()
{
    QStringList keys;
    QString name;
    for (const QString& k : chosen()) {
        const way::File* f = m_way->book().find(k);
        if (!f || f->leftOut || f->arrived()) continue;
        if (name.isEmpty()) name = f->title.isEmpty() ? f->name() : f->title;
        keys << k;
    }
    if (keys.isEmpty()) return;
    const QModelIndexList rows = m_table->selectionModel()->selectedRows();
    m_nextRow = rows.isEmpty() ? -1 : std::min_element(rows.cbegin(), rows.cend(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); })->row();
    m_way->leaveOut(keys);
    m_outNow = keys;
    m_page->tell(keys.size() == 1 ? QStringLiteral("%1 is left out. Nothing was deleted.").arg(core::fmt::breakable(name)) : QStringLiteral("%1 are left out. Nothing was deleted.").arg(files(keys.size())),
                 QStringLiteral("ok"), QStringLiteral("Undo"), [way = QPointer<WayRunner>(m_way), keys] { if (way) way->putBack(keys); });
}

QString WayView::whyNoUndo() const
{
    for (const QString& k : m_outNow)
        if (const way::File* f = m_way->book().find(k); f && f->leftOut) return {};
    return QStringLiteral("Nothing to undo yet.");
}

void WayView::undo()
{
    if (!whyNoUndo().isEmpty()) return;
    const QStringList keys = std::exchange(m_outNow, {});
    m_way->putBack(keys);
    m_page->tell(keys.size() == 1 ? QStringLiteral("It is back on its way.") : QStringLiteral("%1 are back on their way.").arg(files(keys.size())), QStringLiteral("ok"));
}

void WayView::play()
{
    const way::File* f = first();
    if (!f || m_way->isSample()) return;
    const QString own = m_way->pathOf(*f), ready = f->target.isEmpty() || f->ready.isEmpty() ? QString() : QDir(f->ready).filePath(f->target);
    m_page->play(!QFileInfo::exists(own) && !ready.isEmpty() && QFileInfo::exists(ready) ? ready : own);
}

void WayView::putAllOnTheirWay()
{
    QStringList keys;
    for (const way::File* f : m_way->book().all())
        if (f->before) keys << f->key;
    if (keys.isEmpty()) return;
    const bool one = keys.size() == 1;
    const QString more = m_way->book().anyByItself() ? QStringLiteral("What goes automatically is done with %1 too, one after another. Show Them lists them first, to choose some only. The downloads themselves stay as they are.").arg(one ? QStringLiteral("it") : QStringLiteral("them"))
                                                     : QStringLiteral("Every step waits for a click, so nothing happens automatically. The downloads themselves stay as they are.");
    if (!asks::sure(window(), {QStringLiteral("Put %1 on %2 way?").arg(files(keys.size()), one ? QStringLiteral("its") : QStringLiteral("their")), more, one ? QStringLiteral("Put on Its Way") : QStringLiteral("Put on Their Way"), false,
                               one ? QStringLiteral("Put on Its Way") : QStringLiteral("Put on Their Way")})) return;
    putBack(keys);
}

// They leave the list of what was here before: when none is left in it, the list shows where they are now.
void WayView::putBack(const QStringList& keys)
{
    m_way->putBack(keys);
    const auto all = m_way->book().all();
    const QString show = m_show->currentData().toString();
    if ((show != QLatin1String("before") && show != QLatin1String("out")) || std::any_of(all.cbegin(), all.cend(), [&show](const way::File* f) { return show == QLatin1String("out") ? f->leftOut : f->before; })) return;
    m_show->setCurrentIndex(m_show->findData(QStringLiteral("today")));
    if (keys.size() > 1) m_page->tell(QStringLiteral("%1 are on their way.").arg(files(keys.size())), QStringLiteral("ok"));
}

void WayView::signIn()
{
    const TransferPage::Goal g = m_way->goal();
    if (g.folder || g.server.name.isEmpty()) return;
    auto* c = new SshConnection(this);               // only to sign in: what is sent has a line of its own
    connectServer(c, g.server, window(), [this, c](bool ok, const QString& error) {
        c->close();
        c->deleteLater();
        if (ok) m_way->signedIn();
        else if (!wasCancelled(error)) m_page->fail(error);
    }, [this](const core::SshProfile& p) {
        storeServer(m_s.servers, p);
        emit settingsChanged();
    });
}

QString WayView::onePath() const
{
    const way::File* f = first();
    const QString path = f && chosen().size() == 1 && !m_way->isSample() ? m_way->pathOf(*f) : QString();
    return QFileInfo::exists(path) ? path : QString();
}

void WayView::rowMenu(const QPoint& pos)
{
    const QModelIndex at = m_table->indexAt(pos);
    if (at.isValid() && !m_table->selectionModel()->isRowSelected(at.row(), {}))
        m_table->selectionModel()->setCurrentIndex(m_sort->index(at.row(), 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    const way::File* f = first();
    if (!f) return;
    const bool one = chosen().size() == 1;
    const Act own = act();
    QMenu m(this);
    m.setToolTipsVisible(true);
    const auto entry = [&](Act a, const QString& text) {
        QAction* x = m.addAction(text, this, [this, a] { run(a); });
        const QString why = whyNot(a);
        menus::setAvailable(x, why.isEmpty(), why);
        if (a == own) m.setDefaultAction(x);
    };
    menus::setAvailable(m.addAction(QStringLiteral("Play"), this, &WayView::play), one, QStringLiteral("Choose one file to play it."));
    menus::setAvailable(m.addAction(QStringLiteral("Media Info…"), this, [this] { m_page->showMediaInfo(); }), !onePath().isEmpty(),
                        one ? QStringLiteral("The file isn't here any more.") : QStringLiteral("Choose one video to see what is in it."));
    m.addSeparator();
    entry(Choose, words(Choose, false));
    entry(Add, words(Add, false));
    entry(Send, words(Send, false));
    entry(Look, words(Look, false));
    if (own == SignIn) entry(SignIn, words(SignIn, false));
    if (own == Method) entry(Method, words(Method, false));
    if (own == Again) entry(Again, words(Again, false));
    m.addSeparator();
    if (f->leftOut || f->before) entry(Back, words(Back, f->before));
    const QString noOut = whyNoOut();
    menus::setAvailable(m.addAction(QStringLiteral("Leave Out"), this, &WayView::leaveOut), noOut.isEmpty(), noOut);
    m.addSeparator();
    const QString path = m_way->pathOf(*f);
    menus::setAvailable(m.addAction(QStringLiteral("Show in Folder"), this, [this, path] { m_page->showFile(path); }), !m_way->isSample() && QFileInfo::exists(path), QStringLiteral("The download isn't there any more."));
    menus::setAvailable(m.addAction(QStringLiteral("Copy New Name"), this, [name = native(f->target)] { QApplication::clipboard()->setText(name); }), one && !f->target.isEmpty(), one ? QStringLiteral("It has no name yet.") : QStringLiteral("Choose one file first."));
    entry(Open, words(Open, false));
    menus::giveIcons(&m);
    m.exec(m_table->viewport()->mapToGlobal(pos));
}

// Films that are free to all, on a server that doesn't exist: an evening at 7:41.
void WayView::showSample(bool start)
{
    const QDateTime now(QDate::currentDate(), QTime(19, 41));
    const auto at = [&now](int hour, int minute) { return QDateTime(now.date(), QTime(hour, minute)); };
    const QString folder = m_page->stagingFolder().isEmpty() ? QStringLiteral("X:/Downloads") : m_page->stagingFolder(), ready = m_page->links().sources.value(0).path;
    way::Book b;
    b.look(folder, {}, at(16, 0));
    if (!start) {
        for (const int k : {way::Downloaded, way::Named, way::Sent}) b.setByItself(k, true, at(16, 0));
        QList<way::Found> there;
        const auto came = [&](const QString& name, double gb, const QDateTime& when) {
            way::Found f;
            f.path = name;
            f.bytes = qint64(gb * 1024 * 1024 * 1024);
            f.modified = when;
            f.complete = true;
            there << f;
            b.look(folder, there, when);
            return way::Book::keyOf(folder, name);
        };
        const auto named = [&](const QString& key, const QString& title, const QString& target, const QDateTime& when) {
            way::Match m;
            m.sure = true;
            m.title = title;
            m.target = target;
            m.files = QStringList{target};
            m.ready = ready;
            b.matched(key, m, when);
            b.naming({key}, when);
            b.named(key, when);
        };
        const auto unsure = [&](const QString& key, Trouble t, const QString& why, const QDateTime& when) {
            way::Match m;
            m.trouble = t;
            m.why = why;
            b.matched(key, m, when);
        };
        const QString films = QStringLiteral("Media Server:/Media_10/");
        const QString faust = came(QStringLiteral("Faust.1926.1080p.BluRay.mkv"), 7.4, at(16, 10));
        named(faust, QStringLiteral("Faust (1926)"), QStringLiteral("Movies/Faust (1926)/Faust (1926).mkv"), at(16, 11));
        for (const int minute : {12, 14, 31}) {
            b.sending(faust, at(16, minute));
            b.notSent(faust, Trouble::Away, QStringLiteral("Media Server didn't answer."), at(16, minute));
        }
        unsure(came(QStringLiteral("Phantom.of.the.Opera.1080p.x264-GRP.mkv"), 7.3, at(17, 2)), Trouble::NotSure, QStringLiteral("Two films fit: 1925 and 1943."), at(17, 2));
        const QString general = came(QStringLiteral("The.General.1926.1080p.BluRay.x264.mp4"), 5.8, at(18, 0)), generalFile = QStringLiteral("Movies/The General (1926)/The General (1926).mp4");
        named(general, QStringLiteral("The General (1926)"), generalFile, at(18, 1));
        b.sending(general, at(18, 1));
        b.sent(general, films + generalFile, at(18, 5));
        b.scanned({general}, at(18, 6));
        b.seen(general, QStringLiteral("1"), true, true, at(18, 12));
        unsure(came(QStringLiteral("home_movie_final_v2.mp4"), 1.2, at(18, 40)), Trouble::NoMatch, QStringLiteral("No film or show has this name."), at(18, 40));
        const QString nosferatu = came(QStringLiteral("nosferatu.1922.restored.x264-GRP.mkv"), 4.1, at(19, 10)), nosferatuFile = QStringLiteral("Movies/Nosferatu (1922)/Nosferatu (1922).mkv");
        named(nosferatu, QStringLiteral("Nosferatu (1922)"), nosferatuFile, at(19, 11));
        b.sending(nosferatu, at(19, 11));
        b.sent(nosferatu, films + nosferatuFile, at(19, 20));
        const QString bonanza = came(QStringLiteral("Bonanza.S04E02.1080p.WEB.x264-GRP.mkv"), 2.0, at(19, 40));
        named(bonanza, QStringLiteral("Bonanza S04E02"), QStringLiteral("Shows/Bonanza (1959)/Season 04/Bonanza S04E02.mkv"), at(19, 41));
        b.sending(bonanza, at(19, 41));
        b.progress(bonanza, 0.64, 88.0 * 1024 * 1024, 10);
        way::Found half;
        half.path = QStringLiteral("Detour.1945.720p.BluRay.x264-GRP.mkv");
        half.bytes = qint64(1.6 * 1024 * 1024 * 1024);
        half.modified = at(19, 38);
        half.half = half.live = true;
        half.share = 0.23;
        half.speed = 6.2 * 1024 * 1024;
        half.left = 240;
        there << half;
        b.look(folder, there, at(19, 38));
    }
    m_way->setClock([now] { return now; });
    m_way->showSample(b, QStringLiteral("Media Server"));
    m_opened = false;
    fill();
}

// ---------------------------------------------------------------------------------------------------------------
// By itself

void WayView::stepChosen(int step, bool byItself)
{
    if (byItself && !m_way->book().explained(step) && !explain(step)) return fillSteps();   // the box says By Hand again
    m_way->setByItself(step, byItself);
    fill();
}

bool WayView::explain(int step)
{
    const way::Book& book = m_way->book();
    const TransferPage::Goal goal = m_way->isSample() ? TransferPage::Goal{} : m_way->goal();
    const QString server = m_way->world().server;
    const int n = book.startsWith(step);
    asks::Sure s;
    bool several = false, choice = false;                      // several target folders; a source folder with more than one
    switch (step) {
    case way::Downloaded: {
        s.title = QStringLiteral("Downloaded Automatically");
        s.text = QStringLiteral("Let " APP_NAME " watch the staging folder?");
        s.more = QStringLiteral("New files in %1 are put on this list once they are completely downloaded. The downloads themselves are never renamed, moved or deleted, so they go on seeding.").arg(core::fmt::breakable(m_page->stagingNames()));
        const int before = book.counts(m_way->now()).before;
        if (before > 0) s.more += before == 1 ? QStringLiteral(" The file that is there already stays where it is.") : QStringLiteral(" The %1 files that are there already stay where they are.").arg(count(before));
        s.yes = QStringLiteral("Watch the Folder");
        break;
    }
    case way::Named:
        s.title = QStringLiteral("Named Automatically");
        s.text = QStringLiteral("Let " APP_NAME " give names without asking?");
        s.more = QStringLiteral("A file that can only be one film or episode gets its name in %1, as Add to Source Folder does it. If two fit or none does, the file waits for a look. The downloads themselves stay as they are.").arg(core::fmt::breakable(m_page->sourceNames()));
        s.yes = QStringLiteral("Name Automatically");
        break;
    case way::Sent:
        s.title = QStringLiteral("Sent Automatically");
        for (const core::links::Source& one : m_page->links().sources) {
            several |= m_page->links().targets.size() > 1;
            choice |= one.targets.size() > 1;
        }
        s.text = QStringLiteral("Let " APP_NAME " send files to %1 without asking?").arg(server);
        s.more = QStringLiteral("Every file that has its name is copied%1, one after another%2. Nothing on %3 is ever replaced or deleted: if another file of the same name is there, this one stops and waits for a look.")
                     .arg(several ? QStringLiteral(" to the target folder that its source folder is linked to") : goal.root.isEmpty() ? QString() : QStringLiteral(" to ") + core::fmt::breakable(goal.folder ? native(goal.root) : goal.root),
                          book.hours().isEmpty() ? QString() : QStringLiteral(", ") + lowered(core::jobs::quietText(book.hours())), server);
        if (choice) s.more += QStringLiteral(" A file that can go to more than one folder waits until one is chosen.");
        if (goal.takeOut) s.more += QStringLiteral(" Take Sent Files Out of the Source Folder is on: what was sent is then taken out of the source folder on this PC.");
        s.yes = QStringLiteral("Send Automatically");
        break;
    default:
        s.title = QStringLiteral("Seen by Jellyfin Automatically");
        s.text = QStringLiteral("Let " APP_NAME " ask Jellyfin without a click?");
        s.more = QStringLiteral("When files were sent, Jellyfin is asked once to look for new files in their library, and then whether it shows them. Nothing in Jellyfin is changed or removed.");
        s.yes = QStringLiteral("Ask Automatically");
        break;
    }
    if (n > 0) s.more += n == 1 ? QStringLiteral("\n\n1 file on the list waits for this and goes on at once.") : QStringLiteral("\n\n%1 files on the list wait for this and go on at once.").arg(count(n));
    if (!asks::sure(window(), s)) return false;
    m_way->setExplained(step);
    return true;
}

void WayView::hoursMenu()
{
    QStringList usual{QString(), QStringLiteral("22-7"), QStringLiteral("23-6"), QStringLiteral("0-6"), QStringLiteral("1-7"), QStringLiteral("9-17")};
    const QString now = m_way->book().hours();
    if (!usual.contains(now)) usual << now;
    auto* m = new QMenu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    for (const QString& h : std::as_const(usual)) {
        QAction* a = m->addAction(h.isEmpty() ? QStringLiteral("At Any Time") : core::jobs::quietText(h), this, [this, h] { m_way->setHours(h); });
        a->setCheckable(true);
        a->setChecked(h == now);
    }
    QLabel* line = m_steps.at(way::Sent)->line();
    m->popup(line->mapToGlobal(QPoint(0, line->height() + 2)));
}
