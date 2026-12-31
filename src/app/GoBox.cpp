#include "GoBox.h"

#include "FileIcons.h"
#include "Themes.h"
#include "core/Format.h"

#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHash>
#include <QHelpEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTextCharFormat>
#include <QTextLayout>
#include <QTextOption>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr int kSide = 18;            // from the box's edge to the icons and headings
constexpr int kTop = 50;             // the row that is typed in
constexpr int kBottom = 42;          // the keys
constexpr int kRow = 34;
constexpr int kHead = 30;
constexpr int kTallest = 700;        // of the whole box: all pages are in view, and it stays a box in a large window
constexpr int kMost = 5;             // of each kind, while there are several kinds
constexpr int kAlone = 60;           // while there is only one
constexpr int kLast = 6;             // of the last used, with nothing typed

QString kOpen() { return QStringLiteral("Open"); }
QString kRun() { return QStringLiteral("Run"); }
QString kSaysNothing() { return QStringLiteral("There is nothing with these letters."); }

double light(const QColor& c)
{
    const auto part = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF());
}
double contrast(const QColor& a, const QColor& b)
{
    const double x = light(a), y = light(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}
QColor mixed(const QColor& a, const QColor& b, double part)
{
    return QColor::fromRgbF(float(a.redF() * part + b.redF() * (1 - part)), float(a.greenF() * part + b.greenF() * (1 - part)), float(a.blueF() * part + b.blueF() * (1 - part)));
}

// The soft shadow of a box, a quarter of its size: it is all slopes. kShadow wider than the box on each side.
constexpr int kShadow = 72;
constexpr int kShadowDown = 24;
QImage shadowOf(const QSize& box)
{
    const auto slope = [](int length) {
        std::vector<double> v(size_t(length + 2 * kShadow) / 4);
        for (size_t i = 0; i < v.size(); ++i) {
            const double at = (double(i) + 0.5) * (length + 2 * kShadow) / double(v.size()) - kShadow;
            const double s = kShadow / 2.6 * std::sqrt(2.0);
            v[i] = (std::erf(at / s) - std::erf((at - length) / s)) / 2;
        }
        return v;
    };
    const std::vector<double> x = slope(box.width()), y = slope(box.height());
    QImage img(int(x.size()), int(y.size()), QImage::Format_ARGB32_Premultiplied);
    for (int row = 0; row < img.height(); ++row) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(row));
        for (int col = 0; col < img.width(); ++col) line[col] = qRgba(0, 0, 0, int(255 * x[size_t(col)] * y[size_t(row)]));
    }
    return img;
}

struct Colors {
    QColor card, line, edge, text, muted, off, found, chosen, onChosen, softOnChosen, greyChosen, hover;
    bool dark = true;
};
// Of the theme in use, each one readable where it stands.
Colors colorsNow()
{
    const themes::Theme& t = themes::now() ? *themes::now() : themes::forChoice(QStringLiteral("dark"));
    Colors c;
    c.card = QColor(t.c(QStringLiteral("card")));
    c.text = QColor(t.c(QStringLiteral("text")));
    c.muted = QColor(t.c(QStringLiteral("muted")));
    c.line = QColor(t.c(QStringLiteral("border")));
    c.dark = light(c.card) < 0.3;
    c.edge = mixed(c.muted, c.line, c.dark ? 0.18 : 0.3);
    double part = 0.55;
    do c.off = mixed(c.muted, c.card, part);
    while (contrast(c.off, c.card) < 3.1 && (part += 0.05) < 1);
    c.chosen = QColor(t.c(QStringLiteral("accent")));
    c.onChosen = QColor(t.c(QStringLiteral("accent_text")));
    c.softOnChosen = mixed(c.onChosen, c.chosen, 0.86);
    c.found = c.chosen;
    for (double p = 0.94; contrast(c.found, c.card) < (c.dark ? 7.8 : 4.6) && p > 0.4; p -= 0.06) c.found = mixed(c.chosen, c.text, p);
    c.greyChosen = mixed(c.text, c.card, 0.12);
    c.hover = c.chosen;
    c.hover.setAlphaF(0.16f);
    return c;
}

QFont headFont(const QFont& base)
{
    QFont f = base;
    f.setPointSizeF(base.pointSizeF() * 0.82);                    // as SOURCES and LIBRARY in the sidebar
    f.setBold(true);
    f.setLetterSpacing(QFont::AbsoluteSpacing, 0.4);
    return f;
}
QFont keyFont(const QFont& base)
{
    QFont f = base;
    f.setPointSizeF(8.5);                                         // as QLabel#keyHint
    return f;
}

}  // namespace

// What is typed. Every key is its own while the box is open: none of the window's commands behind it runs.
class GoField : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

protected:
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::ShortcutOverride) {
            e->accept();
            return true;
        }
        return QLineEdit::event(e);
    }
};

class GoLines : public QAbstractListModel {
public:
    enum Role { HeadRole = Qt::UserRole + 1, DetailRole, KeysRole, IconRole, OffRole, EntryRole, ShownRole, TotalRole };
    struct Line {
        bool head = false;
        QString text, detail, keys, icon;
        bool off = false;
        int entry = -1;
        QList<QPair<int, int>> marks;
        int shown = 0, total = 0;                                 // of a heading
    };
    using QAbstractListModel::QAbstractListModel;
    void set(const QList<Line>& l)
    {
        beginResetModel();
        m_lines = l;
        endResetModel();
    }
    const QList<Line>& lines() const { return m_lines; }
    int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : int(m_lines.size()); }
    Qt::ItemFlags flags(const QModelIndex& i) const override
    {
        return i.isValid() && !m_lines.at(i.row()).head ? Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::NoItemFlags;
    }
    QVariant data(const QModelIndex& i, int role) const override
    {
        if (!i.isValid()) return {};
        const Line& l = m_lines.at(i.row());
        switch (role) {
        case Qt::DisplayRole: return l.text;
        case Qt::AccessibleTextRole: return l.detail.isEmpty() ? l.text : l.text + QStringLiteral(", ") + l.detail;
        case HeadRole: return l.head;
        case DetailRole: return l.detail;
        case OffRole: return l.off;
        case EntryRole: return l.entry;
        default: return {};
        }
    }

private:
    QList<Line> m_lines;
};

class GoLook : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& i) const override { return {100, i.data(GoLines::HeadRole).toBool() ? kHead : kRow}; }

    // The room for the name and what stands beside it: the name first, up to where the other one needs at least a little.
    struct Fit {
        QString name, detail;
        int nameWide = 0;
        bool cut = false;
    };
    static Fit fit(const GoLines::Line& l, int room, const QFont& font)
    {
        const QFontMetrics fm(font);
        QFont bold = font;
        bold.setBold(true);
        const QFontMetrics bm(bold);
        Fit f;
        int more = 0;                                             // the marked letters are heavier
        for (const auto& [from, count] : l.marks) more += bm.horizontalAdvance(l.text.mid(from, count)) - fm.horizontalAdvance(l.text.mid(from, count));
        const int name = fm.horizontalAdvance(l.text) + more, detail = fm.horizontalAdvance(l.detail);
        const int gap = l.detail.isEmpty() ? 0 : 12;
        const int nameMost = l.detail.isEmpty() ? room : std::max(room - gap - detail, room * 2 / 3);
        f.name = name <= nameMost ? l.text : fm.elidedText(l.text, Qt::ElideRight, nameMost - more);
        f.nameWide = std::min(name, nameMost);
        f.detail = l.detail.isEmpty() ? QString() : fm.elidedText(l.detail, Qt::ElideRight, room - gap - f.nameWide);
        f.cut = f.name != l.text || f.detail != l.detail;
        return f;
    }
    static int chip(QPainter* p, const QString& text, int right, int middle, const QFont& base, const QColor& ink, const QColor& edge, const QColor& back)
    {
        const QFont f = keyFont(base);
        const QFontMetrics fm(f);
        const QRectF r(right - fm.horizontalAdvance(text) - 13, middle - 10, fm.horizontalAdvance(text) + 13, 20);
        p->setPen(QPen(edge, 1));
        p->setBrush(back);
        p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        p->setFont(f);
        p->setPen(ink);
        p->drawText(r, Qt::AlignCenter, text);
        return int(r.left()) - 8;
    }
    int chipsWide(const GoLines::Line& l, bool chosen, const QFont& base) const
    {
        const QFontMetrics fm(keyFont(base));
        int w = 0;
        for (const QString& t : {l.keys, chosen && !l.off ? QStringLiteral("Enter") : QString()})
            if (!t.isEmpty()) w += fm.horizontalAdvance(t) + 13 + 8;
        return w;
    }

    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override
    {
        const auto* model = static_cast<const GoLines*>(i.model());
        const GoLines::Line& l = model->lines().at(i.row());
        const Colors c = colorsNow();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = o.rect;
        if (l.head) {
            p->setFont(headFont(o.font));
            p->setPen(c.muted);
            const QRect at(r.left() + kSide, r.top() + 10, r.width() - 2 * kSide, 16);
            p->drawText(at, Qt::AlignLeft | Qt::AlignVCenter, l.text);
            if (l.total > l.shown) {
                p->setFont(keyFont(o.font));
                p->drawText(at, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1 of %2").arg(l.shown).arg(core::fmt::count(l.total)));
            }
            p->restore();
            return;
        }
        const bool chosen = o.state & QStyle::State_Selected;
        const QRect bar = r.adjusted(6, 0, -6, 0);
        if (chosen || (o.state & QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(chosen ? (l.off ? c.greyChosen : c.chosen) : c.hover);
            p->drawRoundedRect(bar, 6, 6);
        }
        const bool lit = chosen && !l.off;
        const QColor ink = lit ? c.onChosen : l.off ? c.off : c.text;
        const QColor soft = lit ? c.softOnChosen : l.off ? (chosen ? c.muted : c.off) : c.muted;
        const int middle = r.center().y() + 1;
        icons::paint(p, l.icon, QRectF(r.left() + kSide, middle - 8, 16, 16), lit ? c.onChosen : l.off ? c.off : c.muted);
        int right = r.right() + 1 - kSide;
        const QColor chipEdge = lit ? mixed(c.onChosen, c.chosen, 0.4) : l.off ? mixed(c.off, c.card, 0.6) : c.edge;
        const QColor chipBack = lit ? mixed(QColor(Qt::black), c.chosen, light(c.onChosen) > 0.5 ? 0.12 : 0) : mixed(c.text, c.card, 0.04);
        if (lit) right = chip(p, QStringLiteral("Enter"), right, middle, o.font, c.onChosen, chipEdge, chipBack);
        if (!l.keys.isEmpty()) right = chip(p, l.keys, right, middle, o.font, lit ? c.onChosen : soft, chipEdge, chipBack);
        const int left = r.left() + kSide + 16 + 12;
        const Fit f = fit(l, right - left, o.font);

        // The name, its typed letters lighter and heavier; on the chosen row they are underlined.
        QList<QTextLayout::FormatRange> parts;
        if (!l.off)
            for (const auto& [from, count] : l.marks) {
                QTextCharFormat m;
                m.setFontWeight(QFont::DemiBold);
                if (lit) {
                    m.setFontUnderline(true);
                    m.setForeground(c.onChosen);
                } else {
                    m.setForeground(c.found);
                }
                const int most = int(f.name.size()) - (f.name == l.text ? 0 : 1) - from;
                if (most > 0) parts << QTextLayout::FormatRange{from, std::min(count, most), m};
            }
        QTextLayout t(f.name, o.font);
        QTextOption one;
        one.setWrapMode(QTextOption::NoWrap);
        t.setTextOption(one);
        t.setFormats(parts);
        t.beginLayout();
        QTextLine line = t.createLine();
        line.setLineWidth(100000);
        t.endLayout();
        const QFontMetrics fm(o.font);
        const double y = middle - fm.height() / 2.0;
        p->setPen(ink);
        t.draw(p, QPointF(left, y));
        if (!f.detail.isEmpty()) {
            p->setFont(o.font);
            p->setPen(soft);
            p->drawText(QPointF(left + line.naturalTextWidth() + 12, y + fm.ascent()), f.detail);
        }
        p->restore();
    }

    // What had to be cut is whole in the tip.
    bool helpEvent(QHelpEvent* e, QAbstractItemView* view, const QStyleOptionViewItem& o, const QModelIndex& i) override
    {
        if (e->type() == QEvent::ToolTip && i.isValid()) {
            const GoLines::Line& l = static_cast<const GoLines*>(i.model())->lines().at(i.row());
            const int room = o.rect.width() - 2 * kSide - 28 - chipsWide(l, view->currentIndex() == i, view->font());
            if (!l.head && fit(l, room, view->font()).cut) {
                QToolTip::showText(e->globalPos(), l.detail.isEmpty() ? l.text : l.text + QLatin1Char('\n') + l.detail, view);
                return true;
            }
            QToolTip::hideText();
            return true;
        }
        return QStyledItemDelegate::helpEvent(e, view, o, i);
    }
};

class GoList : public QListView {
public:
    explicit GoList(QWidget* parent) : QListView(parent), model(new GoLines(this))
    {
        setObjectName(QStringLiteral("goList"));
        setAccessibleName(QStringLiteral("Found"));
        setModel(model);
        setItemDelegate(new GoLook(this));
        setFocusPolicy(Qt::NoFocus);                              // the keyboard stays with what is typed
        setFrameShape(QFrame::NoFrame);
        setSelectionMode(QAbstractItemView::SingleSelection);
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        setMouseTracking(true);
        viewport()->setAutoFillBackground(false);
    }
    std::function<void(int entry, bool inFiles)> clicked;
    GoLines* model;
    int tall() const
    {
        int h = 0;
        for (const GoLines::Line& l : model->lines()) h += l.head ? kHead : kRow;
        return h;
    }
    // A click is one on the same row, down and up.
    void mousePressEvent(QMouseEvent* e) override
    {
        m_pressed = e->button() == Qt::LeftButton ? indexAt(e->position().toPoint()).row() : -1;
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        const QModelIndex i = indexAt(e->position().toPoint());
        const int was = std::exchange(m_pressed, -1);
        e->accept();
        if (!i.isValid() || i.row() != was || model->lines().at(i.row()).head) return;
        setCurrentIndex(i);
        clicked(model->lines().at(i.row()).entry, e->modifiers() & Qt::ControlModifier);
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override { mousePressEvent(e); }

private:
    int m_pressed = -1;
};

// ---------------------------------------------------------------------------------------------------------------

QString GoBox::heading(int group)
{
    switch (group) {
    case GoEntry::Pages: return QStringLiteral("PAGES");
    case GoEntry::Commands: return QStringLiteral("COMMANDS");
    case GoEntry::Servers: return QStringLiteral("SERVERS");
    case GoEntry::Containers: return QStringLiteral("CONTAINERS");
    case GoEntry::Films: return QStringLiteral("FILMS AND SHOWS");
    case GoEntry::Staging: return QStringLiteral("STAGING");
    case GoEntry::Torrents: return QStringLiteral("TORRENTS");
    case GoEntry::Folders: return QStringLiteral("FOLDERS");
    case GoEntry::Channels: return QStringLiteral("CHANNELS");
    case GoEntry::Videos: return QStringLiteral("YOUTUBE VIDEOS");
    case GoEntry::Settings: return QStringLiteral("SETTINGS");
    case GoEntry::Guide: return QStringLiteral("GUIDE");
    default: return QString();
    }
}

GoBox::GoBox(QWidget* window, QStringList& recent) : QWidget(window), m_recent(recent), m_field(new GoField(this)), m_list(new GoList(this))
{
    setObjectName(QStringLiteral("goBox"));
    setAccessibleName(QStringLiteral("Go to Anything"));
    hide();
    m_field->setObjectName(QStringLiteral("goField"));
    m_field->setAccessibleName(QStringLiteral("Go to Anything"));
    m_field->setPlaceholderText(QStringLiteral("Go to a Page, a Command, a Film…"));
    m_field->setMaxLength(200);
    m_field->installEventFilter(this);
    connect(m_field, &QLineEdit::textChanged, this, [this] {
        m_moved = false;
        look();
    });
    m_list->clicked = [this](int entry, bool inFiles) { start(entry, inFiles); };
    const auto label = [this](const QString& text, const char* name) {
        auto* l = new QLabel(text, this);
        l->setObjectName(QString::fromLatin1(name));
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
        return l;
    };
    m_esc = label(QStringLiteral("Esc"), "keyHint");
    m_up = label(QStringLiteral("↑"), "keyHint");
    m_down = label(QStringLiteral("↓"), "keyHint");
    m_choose = label(QStringLiteral("Choose"), "goWords");
    m_enter = label(QStringLiteral("Enter"), "keyHint");
    m_does = label(QStringLiteral("Open"), "goWords");
    m_ctrlEnter = label(QStringLiteral("Ctrl+Enter"), "keyHint");
    m_inFiles = label(QStringLiteral("Show in Files"), "goWords");
    m_type = label(QStringLiteral("Type"), "goWords");
    m_mark = label(QStringLiteral(">"), "keyHint");
    m_only = label(QStringLiteral("for commands only"), "goWords");
    window->installEventFilter(this);
}

void GoBox::addSource(GoSource* s, const QString& page) { m_sources << Source{s, page}; }

void GoBox::gather()
{
    QScopedValueRollback busy(m_gathering, true);
    m_entries.clear();
    for (const Source& s : std::as_const(m_sources)) {
        const qsizetype from = m_entries.size();
        s.source->goEntries(m_entries);
        if (!s.page.isEmpty())
            for (qsizetype i = from; i < m_entries.size(); ++i) m_entries[i].page = s.page;
    }
    QHash<QString, int> lately;
    for (int i = 0; i < m_recent.size(); ++i) lately.insert(m_recent.at(i), 99 - i);
    m_index.clear();
    m_index.reserve(int(m_entries.size()));
    for (const GoEntry& e : std::as_const(m_entries))
        m_index.add({e.group, e.title, e.also, e.detail, std::max(e.likely, lately.value(e.id, -1)), !e.whyNot.isEmpty(), e.chief});
}

void GoBox::open()
{
    if (m_open) return m_field->selectAll();
    // Over a question or another window of the app it isn't opened: that one has to be answered first.
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) return;
    m_open = true;
    m_before = window()->focusWidget();
    gather();
    {
        const QSignalBlocker quiet(m_field);
        m_field->clear();
    }
    look();
    raise();
    show();
    m_field->setFocus(Qt::OtherFocusReason);
    for (const Source& s : std::as_const(m_sources)) {
        s.source->goChanged = [this] {
            if (!m_open || m_gathering) return;
            // (its id first: gathered anew, an entry has another number)
            const int marked = current();
            const QString was = marked >= 0 ? m_entries.value(m_list->model->lines().at(marked).entry).id : QString();
            gather();
            look(true, was);
        };
        s.source->goOpened();
    }
}

void GoBox::close()
{
    if (!m_open) return;
    m_open = false;
    for (const Source& s : std::as_const(m_sources)) s.source->goChanged = {};
    // The keyboard first: hiding what has it would give it to any widget nearby.
    if (m_before && m_before->isVisible() && m_before->isEnabled()) m_before->setFocus(Qt::OtherFocusReason);
    else m_field->clearFocus();
    m_before = nullptr;
    hide();
    m_list->model->set({});
    m_entries.clear();
    m_index.clear();
}

void GoBox::type(const QString& text) { m_field->setText(text); }
QString GoBox::typed() const { return m_field->text(); }

QList<GoBox::Line> GoBox::lines() const
{
    QList<Line> l;
    for (const GoLines::Line& one : m_list->model->lines()) l << Line{one.head, one.text, one.detail, one.keys, one.off, one.entry};
    return l;
}
int GoBox::current() const { return m_list->currentIndex().isValid() ? m_list->currentIndex().row() : -1; }

void GoBox::look(bool keep, const QString& was)
{
    QString text = m_field->text();
    const bool commands = text.trimmed().startsWith(QLatin1Char('>'));
    if (commands) text = text.trimmed().mid(1);
    QList<GoLines::Line> l;
    const auto row = [&](int entry, const QList<QPair<int, int>>& marks) {
        const GoEntry& e = m_entries.at(entry);
        GoLines::Line one;
        one.text = e.title;
        one.off = !e.whyNot.isEmpty();
        one.detail = one.off ? e.whyNot : e.detail;
        one.keys = e.keys;
        one.icon = e.icon;
        one.entry = entry;
        one.marks = marks;
        l << one;
    };
    const auto head = [&](const QString& words, int shown, int total) {
        GoLines::Line one;
        one.head = true;
        one.text = words;
        one.shown = shown;
        one.total = total;
        l << one;
    };
    if (!text.trimmed().isEmpty()) {
        for (const core::go::Group& g : m_index.find(text, kMost, kAlone, commands ? int(GoEntry::Commands) : -1)) {
            head(heading(g.group), int(g.hits.size()), g.total);
            for (const core::go::Hit& h : g.hits) row(h.name, h.marks);
        }
    } else if (commands) {
        QList<int> all;
        for (int i = 0; i < m_entries.size(); ++i)
            if (m_entries.at(i).group == GoEntry::Commands) all << i;
        // Those of the page shown first, and what can't be used now last.
        std::stable_sort(all.begin(), all.end(), [this](int a, int b) {
            const GoEntry &x = m_entries.at(a), &y = m_entries.at(b);
            if (x.whyNot.isEmpty() != y.whyNot.isEmpty()) return x.whyNot.isEmpty();
            return x.likely > y.likely;
        });
        head(heading(GoEntry::Commands), int(all.size()), int(all.size()));
        for (const int i : std::as_const(all)) row(i, {});
    } else {
        // Nothing typed yet: what was used last, then the pages.
        QHash<QString, int> byId;
        for (int i = 0; i < m_entries.size(); ++i)
            if (!byId.contains(m_entries.at(i).id)) byId.insert(m_entries.at(i).id, i);
        // What comes in while the box is open (the films) doesn't push the rows aside: it is there the next time.
        if (!keep || m_lastShown.isEmpty()) {
            m_lastShown.clear();
            for (const QString& id : std::as_const(m_recent))
                if (const int i = byId.value(id, -1); i >= 0 && m_entries.at(i).whyNot.isEmpty() && m_lastShown.size() < kLast) m_lastShown << id;
            if (m_lastShown.isEmpty()) m_lastShown << QString();
        }
        QList<int> last;
        for (const QString& id : std::as_const(m_lastShown))
            if (const int i = byId.value(id, -1); i >= 0) last << i;
        if (!last.isEmpty()) head(QStringLiteral("LAST USED"), 0, 0);
        for (const int i : std::as_const(last)) row(i, {});
        head(heading(GoEntry::Pages), 0, 0);
        for (int i = 0; i < m_entries.size(); ++i)
            if (m_entries.at(i).group == GoEntry::Pages && m_entries.at(i).id.startsWith(QLatin1String("page/")) && !last.contains(i)) row(i, {});
    }
    m_list->model->set(l);
    int at = -1;
    for (int i = 0; i < l.size(); ++i) {
        if (l.at(i).head) continue;
        if (at < 0) at = i;
        if (m_moved && !was.isEmpty() && m_entries.at(l.at(i).entry).id == was) {     // (what comes in later may be better than a first row nobody chose)
            at = i;
            break;
        }
    }
    place();
    if (at >= 0) m_list->setCurrentIndex(m_list->model->index(at));
    if (at <= 1) m_list->scrollToTop();
    showKeys();
    update();
}

void GoBox::showKeys()
{
    const int at = current();
    const GoEntry e = at >= 0 ? m_entries.value(m_list->model->lines().at(at).entry) : GoEntry();
    // A key that does nothing for the marked one stays where it is, but faint.
    const auto faint = [](QLabel* l, bool on) {
        if (l->isEnabled() == !on) return;
        l->setEnabled(!on);
    };
    const bool runs = at >= 0 && e.whyNot.isEmpty();
    const bool none = m_list->model->rowCount() == 0;
    for (QLabel* l : {m_up, m_down, m_choose}) faint(l, none);
    faint(m_enter, !runs);
    faint(m_does, !runs);
    faint(m_ctrlEnter, !runs || !e.inFiles);
    faint(m_inFiles, !runs || !e.inFiles);
    const QString does = e.group == GoEntry::Commands && at >= 0 ? kRun() : kOpen();
    if (m_does->text() != does) m_does->setText(does);
}

void GoBox::place()
{
    if (!parentWidget()) return;
    setGeometry(parentWidget()->rect());
    const int wide = std::min(kWidth, width() - 32);
    const int top = std::clamp(height() * 105 / 1000, 24, 110);
    const bool none = m_list->model->rowCount() == 0;
    const int most = std::min(height() - top - 24, kTallest) - kTop - 1 - kBottom - 1 - 9;
    const int tall = std::min(none ? 64 : m_list->tall(), std::max(kRow, most));
    m_panel = QRect((width() - wide) / 2, top, wide, kTop + 1 + tall + 9 + 1 + kBottom);
    const int left = m_panel.left() + kSide, right = m_panel.right() + 1 - kSide;
    const auto put = [](QLabel* l, int x, int middle) {
        const QSize s = l->sizeHint();
        const bool chip = l->objectName() == QLatin1String("keyHint");
        const int h = chip ? 20 : s.height();
        l->setGeometry(x, middle - h / 2, s.width() + (chip ? 2 : 0), h);
        return x + l->width();
    };
    const int head = m_panel.top() + kTop / 2 + 1;
    m_esc->adjustSize();
    put(m_esc, right - m_esc->sizeHint().width() - 2, head);
    m_field->setGeometry(left + 18 + 12 - 2, head - 16, m_esc->x() - 12 - (left + 28), 32);     // (a line edit begins 2 px in)
    m_list->setGeometry(m_panel.left() + 1, m_panel.top() + kTop + 1, wide - 2, tall);
    const int foot = m_panel.bottom() + 1 - kBottom / 2;
    int x = put(m_up, left, foot) + 8;
    x = put(m_down, x, foot) + 8;
    x = put(m_choose, x, foot) + 20;
    x = put(m_enter, x, foot) + 8;
    // "Run" or "Open": the wider one has room, so that nothing beside it moves.
    m_does->setGeometry(x, foot - m_does->sizeHint().height() / 2, std::max(m_does->fontMetrics().horizontalAdvance(kOpen()), m_does->fontMetrics().horizontalAdvance(kRun())) + 2, m_does->sizeHint().height());
    x += m_does->width() + 18;
    x = put(m_ctrlEnter, x, foot) + 8;
    x = put(m_inFiles, x, foot);
    // At the right, where there is room for it.
    int r = right - m_only->sizeHint().width();
    put(m_only, r, foot);
    r -= m_mark->sizeHint().width() + 2 + 8;
    put(m_mark, r, foot);
    r -= m_type->sizeHint().width() + 8;
    put(m_type, r, foot);
    for (QLabel* l : {m_type, m_mark, m_only}) l->setVisible(r > x + 16);
}

void GoBox::step(int by)
{
    const auto& l = m_list->model->lines();
    if (l.isEmpty()) return;
    const int n = int(l.size());
    int at = current();
    // Round and round: below the last one is the first.
    for (int i = 0; i < n; ++i) {
        at = at < 0 ? (by > 0 ? 0 : n - 1) : (at + by + n) % n;
        if (!l.at(at).head) break;
    }
    if (l.at(at).head) return;
    m_moved = true;
    m_list->setCurrentIndex(m_list->model->index(at));
    // The heading above the first row of a kind is seen as well.
    if (at > 0 && l.at(at - 1).head) m_list->scrollTo(m_list->model->index(at - 1));
    m_list->scrollTo(m_list->model->index(at));
    showKeys();
}

void GoBox::turn(int pages)
{
    const auto& l = m_list->model->lines();
    int at = current();
    if (at < 0) return;
    const int rows = std::max(1, m_list->height() / kRow - 1);
    for (int left = rows, next = at + pages; left > 0 && next >= 0 && next < l.size(); next += pages) {
        if (l.at(next).head) continue;
        at = next;
        --left;
    }
    m_moved = true;
    m_list->setCurrentIndex(m_list->model->index(at));
    if (at > 0 && l.at(at - 1).head) m_list->scrollTo(m_list->model->index(at - 1));
    m_list->scrollTo(m_list->model->index(at));
    showKeys();
}

void GoBox::start(int entry, bool inFiles)
{
    if (entry < 0 || entry >= m_entries.size()) return;
    const GoEntry e = m_entries.at(entry);
    if (!e.whyNot.isEmpty()) return showKeys();                      // it says why; the box stays for something else
    const std::function<void()> run = inFiles ? e.inFiles : e.run;
    if (!run) return;
    m_recent.removeAll(e.id);
    m_recent.prepend(e.id);
    while (m_recent.size() > kKept) m_recent.removeLast();
    if (used) used();
    close();
    // After the key or the click is through: it may open a window of its own.
    QTimer::singleShot(0, parentWidget(), [run, page = inFiles ? QString() : e.page, show = showPage] {
        if (!page.isEmpty() && show) show(page);
        run();
    });
}

bool GoBox::key(QKeyEvent* e)
{
    if (openKeys && openKeys().contains(QKeySequence(e->keyCombination()))) {
        close();
        return true;
    }
    switch (e->key()) {
    case Qt::Key_Escape: close(); return true;
    case Qt::Key_Down: step(1); return true;
    case Qt::Key_Up: step(-1); return true;
    case Qt::Key_PageDown: turn(1); return true;
    case Qt::Key_PageUp: turn(-1); return true;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return true;                               // there is nowhere else to go
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!e->isAutoRepeat() && current() >= 0) start(m_list->model->lines().at(current()).entry, e->modifiers() & Qt::ControlModifier);
        return true;
    default: return false;
    }
}

bool GoBox::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_field && e->type() == QEvent::KeyPress && key(static_cast<QKeyEvent*>(e))) return true;
    if (o == parentWidget() && m_open) {
        if (e->type() == QEvent::Resize) place();
        // A question came up behind it (a password, a transfer that failed): that one is answered, not this.
        else if (e->type() == QEvent::WindowBlocked) close();
    }
    return QWidget::eventFilter(o, e);
}

void GoBox::mousePressEvent(QMouseEvent* e)
{
    e->accept();
    if (!m_panel.contains(e->position().toPoint())) close();
}

void GoBox::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (m_open && (e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange || e->type() == QEvent::FontChange)) {
        place();
        update();
    }
}

void GoBox::paintEvent(QPaintEvent*)
{
    const Colors c = colorsNow();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), c.dark ? QColor(11, 12, 15, 156) : QColor(24, 28, 36, 96));
    const QRectF box(m_panel);
    if (m_shadowOf != m_panel.size() || m_shadow.isNull()) {
        m_shadowOf = m_panel.size();
        m_shadow = shadowOf(m_shadowOf);
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setOpacity(c.dark ? 0.8 : 0.4);
    p.drawImage(box.adjusted(-kShadow, kShadowDown - kShadow, kShadow, kShadowDown + kShadow), m_shadow);
    p.setOpacity(1);
    p.setPen(QPen(c.edge, 1));
    p.setBrush(c.card);
    p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(c.line, 1));
    p.drawLine(m_panel.left() + 1, m_panel.top() + kTop, m_panel.right() - 1, m_panel.top() + kTop);
    p.drawLine(m_panel.left() + 1, m_panel.bottom() - kBottom, m_panel.right() - 1, m_panel.bottom() - kBottom);
    p.setRenderHint(QPainter::Antialiasing);
    icons::paint(&p, QStringLiteral("search"), QRectF(m_panel.left() + kSide, m_panel.top() + kTop / 2 - 8, 18, 18), c.muted);
    if (m_list->model->rowCount() == 0) {
        p.setPen(c.muted);
        QStringList says{kSaysNothing()};
        for (const Source& s : std::as_const(m_sources))
            if (const QString more = s.source->goMissing(); !more.isEmpty()) says << more;
        p.drawText(m_list->geometry().adjusted(20, 0, -20, 0), Qt::AlignCenter | Qt::TextWordWrap, says.join(QLatin1Char('\n')));
    }
}
