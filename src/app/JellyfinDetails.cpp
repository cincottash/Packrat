#include "JellyfinDetails.h"

#include "Asks.h"
#include "DashGrid.h"
#include "DashParts.h"
#include "Dashboard.h"
#include "FileDialogs.h"
#include "FileIcons.h"
#include "JellyfinSample.h"
#include "PageTable.h"
#include "ReadOnly.h"
#include "TailscaleDialogs.h"
#include "WrapRow.h"
#include "core/Format.h"

#include <QBuffer>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStringListModel>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QThreadPool>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

using namespace core::jelly;
using namespace core::jelly::details;
using P = JellyfinClient;

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

constexpr int kAtOnce = 6, kWaiting = 60, kLargest = 520;           // pictures loaded at once; asked for and not scrolled past; their side here
constexpr qint64 kMostLoaded = 15 * 1000 * 1000;                    // bytes of one picture for a tile

QByteArray bytes(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

void mark(QWidget* w, const char* property, bool on)
{
    if (w->property(property).toBool() == on) return;
    w->setProperty(property, on);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

// Read, and made small on the way: a picture of 3000 pixels takes a tenth of the time like this.
QImage small(const QByteArray& data)
{
    QBuffer b;
    b.setData(data);
    b.open(QIODevice::ReadOnly);
    QImageReader r(&b);
    r.setAutoTransform(true);
    if (const QSize s = r.size(); s.isValid() && qMax(s.width(), s.height()) > kLargest * 2) r.setScaledSize(s.scaled(kLargest, kLargest, Qt::KeepAspectRatioByExpanding));
    return r.read();
}

QString hostOf(const QString& address) { return QUrl(address).host(); }

// Three lines at least, and all the room that is left.
class LinesField : public QPlainTextEdit {
public:
    LinesField() { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }
    QSize minimumSizeHint() const override { return {90, 3 * fontMetrics().lineSpacing() + 26}; }
    QSize sizeHint() const override { return minimumSizeHint(); }

protected:
    // Only whole lines: what is left below the last one stays empty.
    void resizeEvent(QResizeEvent* e) override
    {
        const int rest = qMax(0, contentsRect().height() - int(document()->documentMargin())) % qMax(1, fontMetrics().lineSpacing());
        if (viewportMargins().bottom() != rest) setViewportMargins(0, 0, 0, rest);
        QPlainTextEdit::resizeEvent(e);
    }
};

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The small pictures from the web

namespace jellyparts {

FarPictures::FarPictures(QObject* parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

QPixmap FarPictures::get(const QString& address)
{
    if (const QPixmap* have = m_all.object(address)) return *have;
    if (address.isEmpty() || m_gone.contains(address) || m_coming.contains(address)) return {};
    if (address.startsWith(QLatin1String("sample:"))) {
        const QPixmap pm = QPixmap::fromImage(jellyfinsample::found(address));
        m_all.insert(address, new QPixmap(pm), qMax(1, pm.width() * pm.height() / 256));
        return pm;
    }
    m_queue.removeAll(address);
    m_queue.prepend(address);
    if (m_queue.size() > kWaiting) m_queue.resize(kWaiting);
    QTimer::singleShot(0, this, &FarPictures::next);
    return {};
}

void FarPictures::stop()
{
    ++m_round;
    m_queue.clear();
    const auto all = m_coming;
    m_coming.clear();
    for (const QPointer<QNetworkReply>& r : all)
        if (r) r->abort();
}

void FarPictures::next()
{
    while (m_coming.size() < kAtOnce && !m_queue.isEmpty()) {
        const QString address = m_queue.takeFirst();
        if (m_coming.contains(address)) continue;
        QNetworkRequest req{QUrl(address)};
        req.setHeader(QNetworkRequest::UserAgentHeader, q(APP_NAME "/" APP_VERSION));
        req.setRawHeader("Accept", P::pictureKinds());
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        req.setMaximumRedirectsAllowed(4);
        req.setTransferTimeout(30000);
        QNetworkReply* r = m_net->get(req);
        ++m_count;
        m_coming.insert(address, r);
        connect(r, &QNetworkReply::downloadProgress, r, [r](qint64 now, qint64 all) { if (now > kMostLoaded || all > kMostLoaded) r->abort(); });
        connect(r, &QNetworkReply::finished, this, [this, r, address, round = m_round] {
            r->deleteLater();
            if (round != m_round) return;                         // (stopped: it is asked for again when it is looked at again)
            const QByteArray data = r->error() == QNetworkReply::NoError ? r->readAll() : QByteArray();
            if (data.isEmpty()) {
                m_coming.remove(address);
                m_gone << address;
                emit ready();
                return next();
            }
            QThreadPool::globalInstance()->start([self = QPointer<FarPictures>(this), data, address, round] {
                const QImage img = small(data);
                QMetaObject::invokeMethod(qApp, [self, img, address, round] {
                    if (!self) return;
                    if (round == self->m_round) self->m_coming.remove(address);
                    if (img.isNull()) self->m_gone << address;
                    else self->m_all.insert(address, new QPixmap(QPixmap::fromImage(img)), qMax(1, img.width() * img.height() / 256));
                    emit self->ready();
                    self->next();
                }, Qt::QueuedConnection);
            });
        });
    }
}

// ---------------------------------------------------------------------------------------------------------------
// The tiles

class TileLook : public QStyledItemDelegate {
public:
    explicit TileLook(PictureTiles* v) : QStyledItemDelegate(v), m_v(v) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return m_v->gridSize(); }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& at) const override
    {
        if (at.row() >= m_v->m_tiles.size()) return;
        const PictureTiles::Tile& t = m_v->m_tiles.at(at.row());
        const QPalette pal = m_v->palette();
        const QRect pic = m_v->pictureOf(o.rect);
        const bool chosen = t.id == m_v->m_chosen, over = m_v->m_hover == at.row() && m_v->m_may, whole = m_v->m_shape == Free;
        const QColor accent = pal.color(QPalette::Highlight), onAccent = pal.color(QPalette::HighlightedText);
        p->save();
        p->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const qreal dpr = p->device()->devicePixelRatioF();
        const QSize wanted = !whole ? (QSizeF(pic.size()) * dpr).toSize() : t.size.isEmpty() ? QSize() : t.size.scaled((QSizeF(pic.width() - 24, pic.height() - 24) * dpr).toSize(), Qt::KeepAspectRatio);
        const QPixmap pm = !t.own.isNull() ? t.own : !t.address.isEmpty() ? m_v->m_far.get(t.address) : t.picture.isNull() || wanted.isEmpty() ? QPixmap() : m_v->m_c.picture(t.picture, wanted);
        QPainterPath shape;
        shape.addRoundedRect(pic, 6, 6);
        p->fillPath(shape, dash::thin(pal, 0.09));
        if (!pm.isNull()) {
            // A poster fills its frame, and what is too much of it is cut off evenly. A logo is seen whole.
            const double sx = double(pic.width() - (whole ? 24 : 0)) / pm.width(), sy = double(pic.height() - (whole ? 24 : 0)) / pm.height(), s = whole ? qMin(sx, sy) : qMax(sx, sy);
            const QRectF r(pic.x() + (pic.width() - pm.width() * s) / 2, pic.y() + (pic.height() - pm.height() * s) / 2, pm.width() * s, pm.height() * s);
            p->setClipPath(shape);
            if (whole) p->fillRect(pic, QColor(38, 42, 50));       // (most logos are white: they need something dark behind them in any theme)
            if (t.away) p->setOpacity(0.3);
            p->drawPixmap(r, pm, QRectF(pm.rect()));
            p->setOpacity(1);
            p->setClipping(false);
        } else {
            const bool gone = !t.address.isEmpty() && m_v->m_far.isGone(t.address);
            const double size = qBound(20.0, qMin(pic.width(), pic.height()) / 3.5, 40.0);
            const QRect words = pic.adjusted(10, 0, -10, 0);
            QFont small = o.font;
            small.setPointSizeF(small.pointSizeF() > 0 ? small.pointSizeF() * 0.92 : 9);
            const int high = t.note.isEmpty() ? 0 : QFontMetrics(small).boundingRect(words, Qt::AlignHCenter | Qt::TextWordWrap, t.note).height() + 8;
            const double top = pic.center().y() - (size + high) / 2;
            icons::paint(p, gone ? q("alert") : q("picture"), QRectF(pic.center().x() - size / 2, top, size, size), dash::tone(pal, q("muted")));
            if (high > 0) {
                p->setFont(small);
                p->setPen(dash::tone(pal, q("muted")));
                p->drawText(QRectF(words.x(), top + size + 8, words.width(), high), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, t.note);
            }
        }
        if (over && !chosen) p->fillPath(shape, QColor(255, 255, 255, 26));
        QFont f = o.font;
        f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.92 : 9);
        if (t.now || t.away) {
            const QString what = t.away ? q("Goes Away") : q("Now");
            const QColor back = t.away ? dash::tone(pal, q("err")) : QColor(0, 0, 0, 185);
            p->setFont(f);
            const QFontMetrics fm(f);
            const QRectF r(pic.x() + 7, pic.bottom() - 7 - 21, fm.horizontalAdvance(what) + 20, 21);
            p->setPen(Qt::NoPen);
            p->setBrush(back);
            p->drawRoundedRect(r, 10.5, 10.5);
            p->setPen(t.away && qGray(back.rgb()) > 125 ? QColor(28, 8, 8) : QColor(Qt::white));
            p->drawText(r, Qt::AlignCenter, what);
        }
        p->setBrush(Qt::NoBrush);
        if (chosen) {
            p->setPen(QPen(accent, 2.5));
            p->drawRoundedRect(QRectF(pic).adjusted(-3.5, -3.5, 3.5, 3.5), 9, 9);
            const QRectF r(pic.right() - 7 - 22, pic.y() + 7, 22, 22);
            p->setPen(Qt::NoPen);
            p->setBrush(accent);
            p->drawEllipse(r);
            p->setPen(QPen(onAccent, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->drawPolyline(QPolygonF{r.center() + QPointF(-4.5, 0.5), r.center() + QPointF(-1.3, 3.8), r.center() + QPointF(5, -3.5)});
        }
        if (m_v->hasFocus() && m_v->m_keys && m_v->currentIndex() == at) {
            p->setPen(QPen(chosen ? pal.color(QPalette::WindowText) : accent, 1.4, Qt::DotLine));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(QRectF(pic).adjusted(2, 2, -2, -2), 5, 5);
        }
        const QFontMetrics fm(o.font), sm(f);
        const QRect one(pic.left(), pic.bottom() + 8, pic.width() + 6, fm.height()), two(one.left(), one.bottom() + 1, one.width(), sm.height());
        p->setFont(o.font);
        p->setPen(dash::tone(pal, QString()));
        p->drawText(one, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(t.first, Qt::ElideRight, one.width()));
        p->setFont(f);
        p->setPen(dash::tone(pal, t.odd ? q("warn") : q("muted")));
        p->drawText(two, Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(t.second, Qt::ElideRight, two.width()));
        p->restore();
    }

private:
    PictureTiles* m_v;
};

PictureTiles::PictureTiles(JellyfinClient& c, FarPictures& far, QWidget* parent) : QListView(parent), m_c(c), m_far(far), m_model(new QStringListModel(this))
{
    setObjectName(q("posters"));
    setAccessibleName(q("Pictures"));
    setFrameShape(QFrame::NoFrame);
    setModel(m_model);
    setItemDelegate(new TileLook(this));
    setFlow(LeftToRight);
    setWrapping(true);
    setResizeMode(Adjust);
    setUniformItemSizes(true);
    setMovement(Static);
    setSelectionMode(NoSelection);
    setEditTriggers(NoEditTriggers);
    setVerticalScrollMode(ScrollPerPixel);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    m_empty = new pagetable::EmptyText(this);
    connect(&c, &JellyfinClient::pictureReady, viewport(), qOverload<>(&QWidget::update));
    connect(&far, &FarPictures::ready, viewport(), qOverload<>(&QWidget::update));
}

void PictureTiles::setTiles(const QList<Tile>& all, core::jelly::details::Shape shape)
{
    const auto ids = [](const QList<Tile>& l) {
        QStringList r;
        for (const Tile& t : l) r << t.id + (t.away ? q(" away") : QString());
        return r;
    };
    const bool same = ids(all) == ids(m_tiles) && shape == m_shape;
    m_tiles = all;
    m_shape = shape;
    if (!same) {
        QStringList names;
        for (const Tile& t : all) names << (t.away ? q("Goes away: ") : t.now ? q("Now: ") : QString()) + t.first + q(", ") + t.second;
        m_hover = -1;
        m_model->setStringList(names);
        fit();
    }
    m_empty->setVisible(m_empty->isVisibleTo(this) && all.isEmpty());
    viewport()->update();
}

void PictureTiles::setEmpty(const QString& text) { pagetable::setEmpty(m_empty, this, text, m_tiles.isEmpty() && !text.isEmpty()); }

void PictureTiles::setChosen(const QString& id)
{
    if (id == m_chosen) return;
    m_chosen = id;
    viewport()->update();
}

void PictureTiles::setMay(bool on)
{
    m_may = on;
    viewport()->update();
}

// The room of the ring around a chosen one is part of its cell.
QRect PictureTiles::pictureOf(const QRect& cell) const
{
    const int w = cell.width() - 15;
    const int h = m_shape == Tall ? qRound(w * 1.5) : m_shape == Square ? w : qRound(w * 9 / 16.0);
    return QRect(cell.x() + 5, cell.y() + 6, w, h);
}

void PictureTiles::fit()
{
    const int bar = verticalScrollBar()->sizeHint().width();
    const int room = qMax(120, width() - bar - 2), wanted = m_shape == Tall ? 147 : m_shape == Square ? 160 : 222;
    const int n = qMax(m_shape == Tall ? 2 : 1, room / wanted), w = room / n;
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() > 0 ? f.pointSizeF() * 0.92 : 9);
    const int high = pictureOf(QRect(0, 0, w, 10)).height() + 6 + 8 + fontMetrics().height() + QFontMetrics(f).height() + 12;
    if (gridSize() != QSize(w, high)) setGridSize(QSize(w, high));
    verticalScrollBar()->setSingleStep(high / 5);
}

void PictureTiles::resizeEvent(QResizeEvent* e)
{
    QListView::resizeEvent(e);
    fit();
}

void PictureTiles::pick(int row)
{
    if (!m_may || row < 0 || row >= m_tiles.size()) return;
    emit picked(m_tiles.at(row).id);
}

void PictureTiles::mouseReleaseEvent(QMouseEvent* e)
{
    QListView::mouseReleaseEvent(e);
    m_keys = false;
    if (e->button() != Qt::LeftButton) return;
    const QModelIndex i = indexAt(e->position().toPoint());
    if (i.isValid() && pictureOf(visualRect(i)).adjusted(0, 0, 0, 40).contains(e->position().toPoint())) pick(i.row());
}

void PictureTiles::setDropping(const QString& text)
{
    if (text == m_dropping) return;
    m_dropping = text;
    viewport()->update();
}

void PictureTiles::paintEvent(QPaintEvent* e)
{
    QListView::paintEvent(e);
    if (m_dropping.isEmpty()) return;
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    QColor cover = palette().color(QPalette::Window);
    cover.setAlpha(215);
    const QRectF r = QRectF(viewport()->rect()).adjusted(2, 2, -2, -2);
    p.setPen(QPen(palette().color(QPalette::Highlight), 2, Qt::DashLine));
    p.setBrush(cover);
    p.drawRoundedRect(r, 8, 8);
    p.setPen(palette().color(QPalette::WindowText));
    p.drawText(r, Qt::AlignCenter, m_dropping);
}

void PictureTiles::keyPressEvent(QKeyEvent* e)
{
    m_keys = true;
    if (e->key() == Qt::Key_Delete) {
        if (const Tile t = m_tiles.value(currentIndex().row()); m_may && !t.picture.isNull()) emit awayWanted(t.id);
        return;
    }
    if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) return pick(currentIndex().row());
    if (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Backspace) return e->ignore();   // (the page's: Back)
    QListView::keyPressEvent(e);
    viewport()->update();
}

void PictureTiles::contextMenuEvent(QContextMenuEvent* e)
{
    const QModelIndex i = e->reason() == QContextMenuEvent::Keyboard ? currentIndex() : indexAt(e->pos());
    if (!i.isValid() || i.row() >= m_tiles.size()) return;
    const Tile t = m_tiles.at(i.row());
    QMenu m(this);
    m.setToolTipsVisible(true);
    const QString no = m_may ? QString() : q("Nothing can be changed now.");
    if (t.away) {
        add(&m, q("&Keep This One"), no, [this, id = t.id] { emit awayWanted(id); }, q("Then it stays where it is."));
    } else {
        add(&m, t.now ? q("&Keep This One") : q("&Use This One"), !no.isEmpty() ? no : t.id == m_chosen || (t.now && m_chosen.isEmpty()) ? q("It is chosen already.") : QString(), [this, id = t.id] { emit picked(id); }, q("Nothing is sent before Save."));
        add(&m, q("&Take This One Away"), !no.isEmpty() ? no : t.picture.isNull() ? q("Jellyfin doesn't have it: only a picture in use can be taken away.") : QString(), [this, id = t.id] { emit awayWanted(id); }, q("Jellyfin deletes this picture when you press Save. Undo puts it back."));
    }
    m.exec(e->reason() == QContextMenuEvent::Keyboard ? viewport()->mapToGlobal(visualRect(i).center()) : e->globalPos());
}

bool PictureTiles::viewportEvent(QEvent* e)
{
    if (e->type() == QEvent::MouseMove || e->type() == QEvent::Leave) {
        const QModelIndex i = e->type() == QEvent::Leave ? QModelIndex() : indexAt(static_cast<QMouseEvent*>(e)->position().toPoint());
        const int now = i.isValid() ? i.row() : -1;
        if (now != m_hover) {
            m_hover = now;
            viewport()->setCursor(now >= 0 && m_may ? Qt::PointingHandCursor : Qt::ArrowCursor);
            QString tip = now >= 0 && now < m_tiles.size() ? m_tiles.at(now).tip : QString();
            if (!tip.isEmpty() && !m_tiles.at(now).address.isEmpty() && m_far.isGone(m_tiles.at(now).address)) tip += q("\nThis picture couldn't be loaded.");
            viewport()->setToolTip(tip);
            viewport()->update();
        }
    }
    return QListView::viewportEvent(e);
}

// ---------------------------------------------------------------------------------------------------------------
// The parts of the form

void DotTabs::setDots(const QSet<int>& on)
{
    if (on == m_on) return;
    m_on = on;
    update();
}

void DotTabs::paintEvent(QPaintEvent* e)
{
    QTabBar::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(dash::dot(palette(), q("accent")));
    for (const int i : std::as_const(m_on))
        if (i < count()) p.drawEllipse(QPointF(tabRect(i).right() - 7, tabRect(i).center().y() - 4), 3.2, 3.2);
}

DotLabel::DotLabel(const QString& text, bool before, QWidget* parent) : QLabel(text, parent), m_before(before)
{
    setTextFormat(Qt::PlainText);
    setContentsMargins(0, 0, before ? 0 : 15, 0);         // (after a name the dot has its room from the start)
}

void DotLabel::setOn(bool on)
{
    if (on == m_on) return;
    m_on = on;
    if (m_before) setContentsMargins(on ? 14 : 0, 0, 0, 0);
    setAccessibleDescription(on ? q("Changed") : QString());
    update();
}

void DotLabel::paintEvent(QPaintEvent* e)
{
    QLabel::paintEvent(e);
    if (!m_on) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(dash::dot(palette(), q("accent")));
    const double x = m_before ? 3.5 : fontMetrics().horizontalAdvance(text()) + 11;
    p.drawEllipse(QPointF(x, height() / 2.0 + 0.5), 3.5, 3.5);
}

TagsEdit::TagsEdit(QWidget* parent) : QFrame(parent), m_row(new WrapRow(6)), m_field(new QLineEdit)
{
    setObjectName(q("tagsEdit"));
    setCursor(Qt::IBeamCursor);
    setMinimumHeight(31);
    QSizePolicy s(QSizePolicy::Preferred, QSizePolicy::Preferred);
    s.setHeightForWidth(true);
    setSizePolicy(s);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(5, 3, 5, 3);
    auto* in = new QWidget;
    in->setLayout(m_row);
    v->addWidget(in);
    m_field->setPlaceholderText(q("Add…"));
    m_field->setAccessibleName(q("Add a Tag"));
    m_field->setMinimumWidth(54);
    m_field->setFixedHeight(23);
    m_field->installEventFilter(this);
    m_row->addWidget(m_field);
    connect(m_field, &QLineEdit::returnPressed, this, &TagsEdit::add);
    connect(m_field, &QLineEdit::textEdited, this, [this](const QString& t) { if (t.endsWith(QLatin1Char(',')) || t.endsWith(QLatin1Char(';'))) add(); });
}

QToolButton* TagsEdit::cross(const QString& tag) const
{
    const qsizetype i = m_tags.indexOf(tag);
    return i < 0 ? nullptr : m_chips.at(i)->findChild<QToolButton*>();
}

void TagsEdit::setTags(const QStringList& l)
{
    m_field->clear();
    if (l != m_tags) show(l);
}

void TagsEdit::show(const QStringList& l)
{
    m_tags = l;
    for (QFrame* c : std::as_const(m_chips)) {
        m_row->removeWidget(c);
        c->hide();
        c->deleteLater();
    }
    m_chips.clear();
    m_row->removeWidget(m_field);
    for (const QString& t : l) {
        auto* c = new QFrame(m_field->parentWidget());
        c->setObjectName(q("tagChip"));
        c->setFixedHeight(23);
        c->setCursor(Qt::ArrowCursor);
        auto* h = new QHBoxLayout(c);
        h->setContentsMargins(10, 0, 5, 0);
        h->setSpacing(3);
        auto* name = new QLabel(c);
        name->setTextFormat(Qt::PlainText);
        name->setText(name->fontMetrics().elidedText(t, Qt::ElideRight, 190));
        if (name->text() != t) name->setToolTip(t);
        h->addWidget(name);
        auto* x = new QToolButton(c);
        x->setIcon(icons::icon(q("close"), dash::tone(palette(), q("muted")), 12));
        x->setIconSize(QSize(12, 12));
        x->setFixedSize(18, 18);
        x->setCursor(Qt::PointingHandCursor);
        x->setFocusPolicy(Qt::NoFocus);
        x->setToolTip(QStringLiteral("Remove %1").arg(t));
        x->setAccessibleName(x->toolTip());
        connect(x, &QToolButton::clicked, this, [this, t] { remove(t); });
        h->addWidget(x);
        m_row->addWidget(c);
        c->show();
        m_chips << c;
    }
    m_row->addWidget(m_field);
    m_row->invalidate();
    updateGeometry();
}

void TagsEdit::add()
{
    QString t = m_field->text().simplified();
    while (t.endsWith(QLatin1Char(',')) || t.endsWith(QLatin1Char(';'))) t = t.chopped(1).trimmed();
    m_field->clear();
    if (t.isEmpty() || m_tags.contains(t, Qt::CaseInsensitive)) return;
    show(m_tags + QStringList{t});
    m_field->setFocus();
    emit changed();
}

void TagsEdit::remove(const QString& tag)
{
    QStringList l = m_tags;
    l.removeAll(tag);
    show(l);
    m_field->setFocus();
    emit changed();
}

void TagsEdit::changeEvent(QEvent* e)
{
    QFrame::changeEvent(e);
    if (e->type() != QEvent::PaletteChange) return;
    for (const QFrame* c : std::as_const(m_chips))
        if (auto* x = c->findChild<QToolButton*>()) x->setIcon(icons::icon(q("close"), dash::tone(palette(), q("muted")), 12));
}

void TagsEdit::mousePressEvent(QMouseEvent*) { m_field->setFocus(); }

bool TagsEdit::eventFilter(QObject* o, QEvent* e)
{
    if (o == m_field && e->type() == QEvent::FocusIn) mark(this, "focus", true);
    if (o == m_field && e->type() == QEvent::FocusOut) {
        mark(this, "focus", false);
        // What was typed counts, also without Enter.
        if (!m_field->text().trimmed().isEmpty()) {
            const QString t = m_field->text().simplified();
            m_field->clear();
            if (!m_tags.contains(t, Qt::CaseInsensitive)) {
                show(m_tags + QStringList{t});
                emit changed();
            }
        }
    }
    if (o == m_field && e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Backspace && m_field->text().isEmpty()) {
        if (!m_tags.isEmpty()) remove(m_tags.last());
        return true;                                              // (never the page's Back)
    }
    return QFrame::eventFilter(o, e);
}

}  // namespace jellyparts

using jellyparts::DotLabel;
using jellyparts::PictureTiles;
using jellyparts::TagsEdit;

// ---------------------------------------------------------------------------------------------------------------
// The place

DetailsPlace::DetailsPlace(P& c, Settings& s, JellyActions& a) : JellyPlace(c, s, a, q("jellyfin_details"), {{P::Libraries, 0}})
{
    m_foot = new QFrame;
    m_foot->setObjectName(q("bottomBar"));
    auto* f = new QHBoxLayout(m_foot);
    f->setContentsMargins(14, 8, 14, 8);
    f->setSpacing(10);
    m_said = jellyparts::text({}, "muted");
    m_said->setMinimumHeight(2 * m_said->fontMetrics().lineSpacing());      // two lines in a small window: the bar stays as high
    m_undoButton = new QPushButton(q("Undo"));
    m_save = new QPushButton(q("Save"));
    m_save->setObjectName(q("primary"));
    f->addWidget(m_said, 1);
    f->addWidget(m_undoButton);
    f->addWidget(m_save);
    m_foot->hide();
    connect(m_undoButton, &QPushButton::clicked, this, &DetailsPlace::undo);
    connect(m_save, &QPushButton::clicked, this, &DetailsPlace::save);
    askPicture = [this] {
        const QString folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        return QFileDialog::getOpenFileName(this, q("Own Picture"), folder.isEmpty() ? QDir::homePath() : folder, q("Pictures (*.jpg *.jpeg *.png *.webp);;All Files (*)"), nullptr, filedialogs::options());
    };
    askName = [this] {
        const auto name = asks::name(this, {.title = q("New Collection"), .label = q("Name"), .start = {}, .okText = q("Add"), .about = QStringLiteral("It is made when you press Save, with %1 in it.").arg(nameOf(m_item)), .problem = [this](const QString& t) {
            for (const Set& x : std::as_const(m_sets))
                if (x.name.compare(t.trimmed(), Qt::CaseInsensitive) == 0) return QStringLiteral("There is a collection %1 already.").arg(x.name);
            return t.trimmed().isEmpty() ? q("Type a name first.") : QString();
        }});
        return name ? name->trimmed() : QString();
    };

    DashGrid* g = m_board->grid();
    g->setFine(240, 740);
    g->setRowHeights(7.5 - DashGrid::kGap, 26 - DashGrid::kGap, 8);
    g->setWindowRows(60);
    m_board->add(DashGrid::Kind{.id = q("pictures"), .name = q("Pictures"), .usual = QRect(0, 0, 148, 60), .least = QSize(80, 34), .fill = [this](QVBoxLayout* l) { makePictures(l); },
                      .tip = q("The poster, the backdrop and the logo: those that Jellyfin finds, or your own."), .low = 62, .beside = [this] { return beside(q("pictures")); }});
    m_board->add(DashGrid::Kind{.id = q("details"), .name = q("Details"), .usual = QRect(148, 0, 92, 36), .least = QSize(70, 26), .fill = [this](QVBoxLayout* l) { makeDetails(l); },
                      .tip = q("Title, year, overview and tags."), .low = 62, .beside = [this] { return beside(q("details")); }});
    m_board->add(DashGrid::Kind{.id = q("collections"), .name = q("Collections"), .usual = QRect(148, 36, 92, 24), .least = QSize(60, 16), .fill = [this](QVBoxLayout* l) { makeSets(l); },
                      .tip = q("The collections it is in."), .low = 62, .beside = [this] { return beside(q("collections")); }});
    start();
    setAcceptDrops(true);
    connect(&ReadOnly::all(), &ReadOnly::changed, this, [this] { showChanges(); });
    connect(&c, &P::stateChanged, this, [this] { showChanges(); });
}

DetailsPlace::~DetailsPlace()
{
    m_far.disconnect(this);
    delete m_foot;                                                // (it lies in the page, not in this place)
}

void DetailsPlace::hideEvent(QHideEvent* e)
{
    JellyPlace::hideEvent(e);
    m_far.stop();                                                 // nobody looks at them: nothing more is asked of the web
}

void DetailsPlace::changeEvent(QEvent* e)
{
    JellyPlace::changeEvent(e);
    if (e->type() == QEvent::PaletteChange) showIcons();
}

void DetailsPlace::showIcons()
{
    const QColor ink = palette().color(QPalette::WindowText);
    if (m_own) m_own->setIcon(icons::icon(q("picture"), ink, 16));
    if (m_newSet) m_newSet->setIcon(icons::icon(q("plus"), ink, 16));
}

QWidget* DetailsPlace::beside(const QString& card)
{
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(6, 0, 8, 0);
    auto* l = new DotLabel({}, true);
    l->setObjectName(q("muted"));
    h->addWidget(l);
    h->addStretch(1);
    m_heads[card] = l;
    return w;
}

QString DetailsPlace::headText(const QString& card) const { return m_heads.value(card) ? m_heads.value(card)->text() : QString(); }

// ---- the cards ----

void DetailsPlace::makePictures(QVBoxLayout* l)
{
    auto* row = new WrapRow(8);
    m_tabs = new jellyparts::DotTabs;
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setUsesScrollButtons(false);
    m_tabs->setElideMode(Qt::ElideNone);
    m_tabs->setAccessibleName(q("Kind of Picture"));
    row->addWidget(m_tabs);
    auto* gap = new QWidget;                                      // the drop-downs stand at the right
    gap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    gap->setFixedHeight(1);
    row->addWidget(gap);
    m_language = new QComboBox;
    m_language->setAccessibleName(q("Language"));
    m_language->setToolTip(q("The language that is written on them"));
    m_language->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_language->setMinimumWidth(138);
    m_order = new QComboBox;
    m_order->setAccessibleName(q("Order"));
    m_order->setToolTip(q("Which of them come first"));
    m_order->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_order->addItem(q("Best First"), int(BestFirst));
    m_order->addItem(q("Largest First"), int(LargestFirst));
    row->addWidget(m_language);
    row->addWidget(m_order);
    l->addLayout(row);
    l->addSpacing(4);
    m_tiles = new PictureTiles(m_c, m_far);
    l->addWidget(m_tiles, 1);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(12);
    m_own = jellyparts::button(foot, q("Own Picture…"), [this] { ownPicture(); });
    m_from = jellyparts::text({}, "muted");
    foot->addWidget(m_from, 1);
    m_match = new QToolButton;
    m_match->setObjectName(q("link"));
    m_match->setText(q("Fix Match…"));
    m_match->setCursor(Qt::PointingHandCursor);
    m_match->setToolTip(q("Choose which title this is: then Jellyfin knows where to look for its pictures."));
    m_match->hide();
    connect(m_match, &QToolButton::clicked, this, [this] { m_do.fixMatch(m_item); });
    foot->addWidget(m_match);
    m_again = new QToolButton;
    m_again->setObjectName(q("link"));
    m_again->setText(q("Look Again"));
    m_again->setCursor(Qt::PointingHandCursor);
    m_again->setToolTip(q("Asks Jellyfin to look for pictures again."));
    foot->addWidget(m_again);
    showIcons();
    l->addSpacing(4);
    l->addLayout(foot);

    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        if (m_filling || i < 0) return;
        m_kind = m_tabs->tabData(i).toString();
        showTiles();
        showFrom();
    });
    connect(m_language, &QComboBox::currentIndexChanged, this, [this] {
        if (m_filling) return;
        side().language = m_language->currentData().toString();
        showTiles();
        m_tiles->scrollToTop();
    });
    connect(m_order, &QComboBox::currentIndexChanged, this, [this] {
        showTiles();
        m_tiles->scrollToTop();
    });
    connect(m_tiles, &PictureTiles::picked, this, [this](const QString& id) {
        for (const PictureTiles::Tile& t : m_tiles->tiles())
            if (t.id == id && t.away) return takeAway(id);        // (it stays after all)
        // (the one in use, or the chosen one again: it stays as it is)
        side().chosen = id == QLatin1String("now") || id == side().chosen ? QString() : id;
        if (m_kind != QLatin1String("Backdrop") && !side().chosen.isEmpty()) side().away.clear();      // (the new one takes its place)
        m_after.clear();
        showTiles();
        showChanges();
    });
    connect(m_tiles, &PictureTiles::awayWanted, this, &DetailsPlace::takeAway);
    connect(m_again, &QToolButton::clicked, this, [this] { askFound(m_kind); });
    showTabs();
    showTiles();
    showFrom();
}

void DetailsPlace::makeDetails(QVBoxLayout* l)
{
    auto* in = new QWidget;
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    l->addWidget(dash::scrolled(in), 1);
    auto* g = new QGridLayout;
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(4);
    g->setVerticalSpacing(8);
    g->setColumnStretch(1, 1);
    v->addLayout(g, 1);
    int row = 0;
    const auto line = [&](Fact f, QWidget* w, bool top = false) {
        auto* t = new DotLabel(label(f));
        t->setBuddy(w);
        w->setAccessibleName(label(f));
        if (top) t->setContentsMargins(0, 6, 15, 0);
        g->addWidget(t, row, 0, top ? Qt::AlignTop : Qt::AlignVCenter);
        g->addWidget(w, row++, 1);
        m_labels[f] = t;
    };
    for (const Fact f : {Title, Original, Sorting}) {
        auto* e = new QLineEdit;
        m_fields[f] = e;
        line(f, e);
        if (f == Title) {
            m_wrong = new QLabel;
            jellyparts::tint(m_wrong, q("err"));
            m_wrong->setWordWrap(true);
            m_wrong->hide();
            g->addWidget(m_wrong, row++, 1);
        }
        connect(e, &QLineEdit::textEdited, this, [this, f](const QString& t) {
            (f == Title ? m_facts.title : f == Original ? m_facts.original : m_facts.sorting) = t;
            m_after.clear();
            showChanges();
        });
    }
    m_fields[Sorting]->setToolTip(q("Where it stands in lists, such as “Alien 1979” for one that should come before its sequels. Empty: by its title."));
    m_fields[Sorting]->setPlaceholderText(q("By Its Title"));
    m_year = new QComboBox;
    m_year->setMaxVisibleItems(14);
    line(Year, m_year);
    connect(m_year, &QComboBox::activated, this, [this] { yearPicked(); });
    m_overview = new LinesField;
    m_overview->setObjectName(q("detailsText"));
    m_overview->setProperty("words", true);
    m_overview->setTabChangesFocus(true);
    line(Overview, m_overview, true);
    g->setRowStretch(row - 1, 1);
    connect(m_overview, &QPlainTextEdit::textChanged, this, [this] {
        if (m_filling) return;
        m_facts.overview = m_overview->toPlainText();
        m_after.clear();
        showChanges();
    });
    m_tags = new TagsEdit;
    line(Tags, m_tags, true);
    connect(m_tags, &TagsEdit::changed, this, [this] {
        m_facts.tags = m_tags->tags();
        m_after.clear();
        showChanges();
    });
    m_note = jellyparts::text({}, "muted");
    m_note->setMinimumHeight(2 * m_note->fontMetrics().lineSpacing());      // (it comes and goes: its room is there)
    m_note->setAlignment(Qt::AlignLeft | Qt::AlignBottom);
    v->addWidget(m_note);
    m_keep = new QCheckBox(q("Keep This When Jellyfin Refreshes"));
    m_keep->setChecked(true);
    m_keep->setToolTip(q("Locks what you change here, so that Jellyfin doesn't write over it when it looks for facts again. What you don't change stays unlocked."));
    connect(m_keep, &QCheckBox::toggled, this, [this] { showChanges(); });
    v->addWidget(m_keep);
    showFacts();
}

void DetailsPlace::makeSets(QVBoxLayout* l)
{
    auto* in = new QWidget;
    auto* v = new QVBoxLayout(in);
    v->setContentsMargins(0, 0, 4, 0);
    v->setSpacing(0);
    m_noSets = jellyparts::text({}, "muted");
    v->addWidget(m_noSets);
    m_rows = new QVBoxLayout;
    m_rows->setSpacing(4);
    v->addLayout(m_rows);
    v->addStretch(1);
    l->addWidget(dash::scrolled(in), 1);
    auto* foot = new QHBoxLayout;
    m_newSet = jellyparts::button(foot, q("New Collection…"), [this] { newSet(); });
    foot->addStretch(1);
    l->addSpacing(4);
    l->addLayout(foot);
    showIcons();
    showSets();
}

// ---------------------------------------------------------------------------------------------------------------
// What is shown

QString DetailsPlace::whyNot() const
{
    if (const QString why = m_do.whyNotEdit(); !why.isEmpty()) return why;
    return m_c.state() == P::Away ? q("Jellyfin doesn't answer right now.") : QString();
}

QLineEdit* DetailsPlace::field(Fact f) const { return m_fields.value(f); }

QCheckBox* DetailsPlace::collectionBox(const QString& name) const
{
    for (qsizetype i = 0; i < m_sets.size() && i < m_setRows.size(); ++i)
        if (m_sets.at(i).name == name) return m_setRows.at(i).box;
    return nullptr;
}

void DetailsPlace::showItem(const Item& i)
{
    if (i.id == m_item.id && m_known) return look();
    m_item = i;
    m_shown = {};
    m_facts = {};
    m_facts.title = i.name;
    m_facts.overview = i.overview;
    m_facts.year = i.year;
    m_known = false;
    m_problem.clear();
    m_after.clear();
    m_sizes.clear();
    m_files.clear();
    m_sides.clear();
    m_far.stop();
    m_kind = q("Primary");
    m_sets.clear();
    m_setsKnown = false;
    m_setsTodo.clear();
    ++m_setsRound;
    m_setsWaiting = 0;
    if (m_keep) m_keep->setChecked(true);
    m_board->grid()->setAway(q("collections"), !takesCollections(i.type));
    m_board->area()->verticalScrollBar()->setValue(0);
    showTabs();
    showFacts();
    showSets();
    showTiles();
    showFrom();
    showChanges();
    look();
    for (const QString& k : pictureKinds(i.type)) askFound(k);
}

void DetailsPlace::look()
{
    JellyPlace::look();
    if (m_item.id.isEmpty() || m_saving) return;
    if (!hasChanges()) askItem();                                 // (what is being changed isn't taken away: Save looks at it again)
    if (takesCollections(m_item.type)) askSets();
}

void DetailsPlace::refill() { showChanges(); }

void DetailsPlace::askItem()
{
    const auto mine = [self = QPointer<DetailsPlace>(this), id = m_item.id] { return self && self->m_item.id == id ? self.data() : nullptr; };
    m_c.get(q("/Items/") + m_item.id, {{q("userId"), m_c.userId()}}, [mine](const P::Answer& a) {
        DetailsPlace* me = mine();
        if (!me || me->m_saving) return;
        if (!a.ok()) {
            if (!me->m_known) me->m_problem = a.status == 404 ? q("It isn't in Jellyfin any more.") : a.status == 0 ? P::later() : a.error;
            return me->showChanges();
        }
        if (me->hasChanges()) return;                             // (typed meanwhile)
        me->takeItem(a.json().object(), 0);
    });
    askSizes();
}

void DetailsPlace::askSizes()
{
    m_c.get(QStringLiteral("/Items/%1/Images").arg(m_item.id), {}, [self = QPointer<DetailsPlace>(this), id = m_item.id](const P::Answer& a) {
        if (!self || self->m_item.id != id || !a.ok()) return;
        for (const QJsonValue& v : a.json().array()) {
            const QJsonObject o = v.toObject();
            const QString which = QStringLiteral("%1/%2").arg(o.value(q("ImageType")).toString()).arg(o.value(q("ImageIndex")).toInt());
            self->m_sizes.insert(which, QSize(o.value(q("Width")).toInt(), o.value(q("Height")).toInt()));
            self->m_files.insert(which, o.value(q("Path")).toString());
        }
        self->showTiles();
        self->showChanges();
    });
}

// mine: the facts that were changed here and aren't in Jellyfin: they stay in the fields.
void DetailsPlace::takeItem(const QJsonObject& o, int mine)
{
    if (o.value(q("Id")).toString().isEmpty()) return;
    Facts now = factsIn(o);
    take(now, m_facts, mine);
    // What was marked is still meant, wherever it stands now. What isn't there any more is forgotten.
    for (auto it = m_sides.begin(); it != m_sides.end(); ++it) {
        const QStringList there = tagsOf(o, it.key());
        it->away.removeIf([&there](const QString& tag) { return !there.contains(tag); });
        if (!it->chosen.startsWith(QLatin1String("there/"))) continue;
        const qsizetype k = there.indexOf(tagsOf(m_shown, it.key()).value(it->chosen.section(QLatin1Char('/'), 1).toInt(), q("none")));
        it->chosen = k > 0 ? QStringLiteral("there/%1").arg(k) : QString();
    }
    m_shown = o;
    m_facts = now;
    m_item = parseItem(o);
    m_known = true;
    m_problem.clear();
    emit titleChanged(heading(m_item));
    showFacts();
    showTabs();
    showTiles();
    showFrom();
    showChanges();
}

void DetailsPlace::fillYears(int year)
{
    if (!m_year) return;
    const QSignalBlocker quiet(m_year);
    if (m_year->count() == 0) {
        m_year->addItem(q("No Year"), 0);
        for (int y = QDate::currentDate().year() + 1; y >= 1888; --y) m_year->addItem(QString::number(y), y);
        m_year->addItem(q("Other…"), -1);
    }
    if (m_year->findData(year) < 0) {                             // (an old book, or one that comes in years)
        int at = 1;
        while (at < m_year->count() - 1 && m_year->itemData(at).toInt() > year) ++at;
        m_year->insertItem(at, QString::number(year), year);
    }
    m_year->setCurrentIndex(m_year->findData(year));
}

void DetailsPlace::yearPicked()
{
    int year = m_year->currentData().toInt();
    if (year < 0) {
        fillYears(m_facts.year);                                  // (until one was typed, nothing has changed)
        const auto typed = asks::name(this, {.title = q("Year"), .label = q("Year"), .start = m_facts.year > 0 ? QString::number(m_facts.year) : QString(), .okText = q("Use This Year"), .about = {}, .problem = yearProblem});
        if (!typed) return;
        year = typed->trimmed().toInt();
    }
    m_facts.year = year;
    m_after.clear();
    fillYears(year);
    showChanges();
}

void DetailsPlace::showFacts()
{
    if (!m_overview) return;
    m_filling = true;
    const int which = factsOf(m_item.type);
    const auto put = [](QLineEdit* e, const QString& t) {
        if (e->text() == t) return;
        e->setText(t);
        e->setCursorPosition(0);
    };
    put(m_fields.value(Title), m_facts.title);
    put(m_fields.value(Original), m_facts.original);
    put(m_fields.value(Sorting), m_facts.sorting);
    fillYears(m_facts.year);
    if (m_overview->toPlainText() != m_facts.overview) m_overview->setPlainText(m_facts.overview);
    m_tags->setTags(m_facts.tags);
    for (const Fact f : kFacts) {
        QWidget* w = f == Year ? static_cast<QWidget*>(m_year) : f == Overview ? static_cast<QWidget*>(m_overview) : f == Tags ? static_cast<QWidget*>(m_tags) : m_fields.value(f);
        w->setVisible(which & f);
        m_labels.value(f)->setVisible(which & f);
    }
    m_filling = false;
}

void DetailsPlace::showTabs()
{
    if (!m_tabs) return;
    m_filling = true;
    const QStringList kinds = pictureKinds(m_item.type);
    while (m_tabs->count() > kinds.size()) m_tabs->removeTab(m_tabs->count() - 1);
    while (m_tabs->count() < kinds.size()) m_tabs->addTab({});
    for (int i = 0; i < kinds.size(); ++i) {
        const Side& s = m_sides[kinds.at(i)];
        // As many as can be seen under it. Not known yet: no number.
        const qsizetype n = s.found.size() + s.own.size() + (kinds.at(i) == QLatin1String("Backdrop") ? backdropsOf(m_shown).size() : tagOf(m_shown, kinds.at(i)).isEmpty() ? 0 : 1);
        const QString name = pictureName(kinds.at(i), m_item.type);
        m_tabs->setTabData(i, kinds.at(i));
        m_tabs->setTabText(i, s.known && m_known ? QStringLiteral("%1 %2").arg(name).arg(n) : name);
    }
    m_tabs->setCurrentIndex(qMax(0, int(kinds.indexOf(m_kind))));
    m_filling = false;
}

void DetailsPlace::showTiles()
{
    if (!m_tiles) return;
    Side& s = side();
    m_filling = true;
    const QStringList languages = languagesIn(s.found);
    if (!languages.contains(s.language)) s.language.clear();
    QStringList had;
    for (int i = 1; i < m_language->count(); ++i) had << m_language->itemText(i);
    if (had != languages || m_language->count() == 0) {
        m_language->clear();
        m_language->addItem(q("Any Language"), QString());
        for (const QString& t : languages) m_language->addItem(t, t);
    }
    m_language->setCurrentIndex(qMax(0, m_language->findData(s.language)));
    m_filling = false;
    jellyparts::may(m_language, languages.size() < 2 ? q("There is only one kind of them.") : QString(), q("The language that is written on them"));
    jellyparts::may(m_order, s.found.size() < 2 ? q("There is nothing to sort.") : QString(), q("Which of them come first"));

    QList<PictureTiles::Tile> l;
    const QStringList backdrops = backdropsOf(m_shown);
    const bool many = m_kind == QLatin1String("Backdrop");
    const Shape shape = shapeOf(m_kind, m_item.type);
    const auto put = [&l, shape](PictureTiles::Tile t, const QSize& size) {
        if (const QString odd = misfit(size, shape); !odd.isEmpty()) {
            t.odd = true;
            t.second = odd + q(": ") + t.second;
            t.tip += QLatin1Char('\n') + misfitText(size, shape);
        }
        l << t;
    };
    if (const QString tag = tagOf(m_shown, m_kind); !tag.isEmpty()) {
        const QSize size = m_sizes.value(m_kind + q("/0"));
        const bool away = s.away.contains(tag);
        put({.id = q("now"), .first = q("In Use"), .second = sizeText(size.width(), size.height()), .tip = away ? q("Jellyfin deletes it when you press Save. A click keeps it.") : q("The one that Jellyfin shows now. A click keeps it, a right-click can take it away."), .picture = {m_item.id, many ? q("Backdrop/0") : m_kind, tag}, .now = true, .away = away, .size = size}, size);
    }
    for (const Own& o : std::as_const(s.own))
        put({.id = o.id, .first = q("Own Picture"), .second = sizeText(o.kind.size.width(), o.kind.size.height()), .tip = o.name + (o.small.isNull() ? q("\nPackrat can't show this kind of picture, Jellyfin can.") : QString()), .own = o.small, .note = o.small.isNull() ? QStringLiteral("%1: shown after Save").arg(o.kind.name) : QString()}, o.kind.size);
    for (qsizetype k = 1; many && k < backdrops.size(); ++k) {
        const QSize size = m_sizes.value(QStringLiteral("Backdrop/%1").arg(k));
        const bool away = s.away.contains(backdrops.at(k));
        put({.id = QStringLiteral("there/%1").arg(k), .first = q("Behind the First One"), .second = sizeText(size.width(), size.height()), .tip = away ? q("Jellyfin deletes it when you press Save. A click keeps it.") : q("Jellyfin has it for this title, too. A click makes it the first one, a right-click can take it away."), .picture = {m_item.id, QStringLiteral("Backdrop/%1").arg(k), backdrops.at(k)}, .away = away}, size);
    }
    QList<Found> found = chosen(s.found, s.language, Order(m_order->currentData().toInt()));
    if (s.chosen.startsWith(QLatin1String("found/")) && std::none_of(found.begin(), found.end(), [&s](const Found& f) { return q("found/") + f.url == s.chosen; }))
        for (const Found& f : std::as_const(s.found))             // (the chosen one is seen in every language)
            if (q("found/") + f.url == s.chosen) found.prepend(f);
    for (const Found& f : std::as_const(found)) {
        QString tip = QStringLiteral("From %1").arg(sourceName(f.provider));
        if (f.votes > 0) tip += QStringLiteral(", rated %1 of 10 by %2").arg(QLocale::system().toString(f.rating, 'f', 1), core::fmt::countOf(f.votes, q("person"), q("people")));
        put({.id = q("found/") + f.url, .first = languageText(f), .second = sizeText(f.width, f.height), .tip = tip, .address = smallAddress(f, m_kind)}, QSize(f.width, f.height));
    }
    m_tiles->setTiles(l, shape);
    m_tiles->setChosen(s.chosen);
    m_tiles->setEmpty(!m_known ? m_problem : s.asking ? q("Jellyfin is looking for pictures…") : QStringLiteral("There is no %1 yet. Own Picture… takes one from this computer.").arg(pictureName(m_kind, m_item.type).toLower()));
}

void DetailsPlace::showFrom()
{
    if (!m_from) return;
    const Side& s = m_sides.value(m_kind);
    const QString who = sources(s.providers), what = pictureName(m_kind, m_item.type).toLower();
    QString t, tip;
    bool again = false, match = false;
    if (s.asking) {
        t = s.slow ? QStringLiteral("%1 it takes longer than usual. Everything else can be used meanwhile.").arg(who.isEmpty() ? q("Jellyfin is looking for pictures;") : QStringLiteral("Jellyfin is asking %1;").arg(who)) : who.isEmpty() ? q("Jellyfin is looking for pictures…") : QStringLiteral("Jellyfin is asking %1…").arg(who);
    } else if (!s.problem.isEmpty()) {
        t = s.problem;
        again = true;
    } else if (s.known && !s.found.isEmpty()) {
        QStringList from, hosts;
        for (const Found& f : s.found) {
            if (!from.contains(f.provider)) from << f.provider;
            if (const QString h = hostOf(smallAddress(f, m_kind)); !h.isEmpty() && !hosts.contains(h)) hosts << h;
        }
        t = QStringLiteral("Found by Jellyfin at %1").arg(sources(from));
        if (!hosts.isEmpty()) tip = QStringLiteral("While this page is open, Packrat loads the small pictures from %1.").arg(details::list(hosts));
    } else if (s.known) {
        // (its sources look by the number that a title has there: without a match there is nothing to look for. Seasons and episodes
        // are found through their show)
        const bool unknown = m_known && JellyActions::canMatch(m_item) && m_shown.value(q("ProviderIds")).toObject().isEmpty();
        t = who.isEmpty() ? QStringLiteral("Jellyfin has no source for this kind of picture. Own Picture… always works.")
            : unknown     ? QStringLiteral("Jellyfin found no %1: it doesn't know yet which %2 this is.").arg(what, kindWord(m_item.type))
                          : QStringLiteral("Jellyfin found no %1 at %2. If that is so for every title, the server can't reach the internet.").arg(what, who);
        again = true;
        match = unknown && !who.isEmpty();
    }
    m_from->setText(t);
    m_from->setToolTip(tip);
    m_match->setVisible(match);
    m_again->setVisible(again);
}

void DetailsPlace::askFound(const QString& kind)
{
    Side& s = m_sides[kind];
    if (s.asking) return;
    s.asking = true;
    s.slow = false;
    s.problem.clear();
    const auto mine = [self = QPointer<DetailsPlace>(this), id = m_item.id] { return self && self->m_item.id == id ? self.data() : nullptr; };
    const QString path = QStringLiteral("/Items/%1/RemoteImages").arg(m_item.id);
    m_c.get(path + q("/Providers"), {}, [mine, kind](const P::Answer& a) {
        if (DetailsPlace* me = mine(); me && a.ok()) {
            me->m_sides[kind].providers = parseProviders(a.json(), kind);
            me->showFrom();
        }
    });
    QTimer::singleShot(9000, this, [mine, kind] {
        DetailsPlace* me = mine();
        if (!me || !me->m_sides[kind].asking) return;
        me->m_sides[kind].slow = true;
        me->showFrom();
    });
    // Jellyfin asks the others itself, and waits for the slowest.
    m_c.send("GET", path, {{q("type"), kind}, {q("includeAllLanguages"), q("true")}}, {}, [mine, kind](const P::Answer& a) {
        DetailsPlace* me = mine();
        if (!me) return;
        Side& now = me->m_sides[kind];
        now.asking = false;
        now.known = true;
        if (a.ok()) now.found = parseFound(a.json());
        else now.problem = a.status == 0 ? q("Jellyfin got no answer in time where it looks for pictures. What is here can be used, and so can your own.") : QStringLiteral("Jellyfin couldn't look for pictures. %1").arg(a.error);
        // (chosen before, and not among the new ones)
        if (now.chosen.startsWith(QLatin1String("found/")) && a.ok() && std::none_of(now.found.begin(), now.found.end(), [&now](const Found& f) { return q("found/") + f.url == now.chosen; })) now.chosen.clear();
        me->showTabs();
        me->showTiles();
        me->showFrom();
        me->showChanges();
    }, 90000, true);
    showFrom();
    showTiles();
}

// ---- collections ----

void DetailsPlace::askSets()
{
    const int round = ++m_setsRound;
    m_setsTodo.clear();
    m_setsWaiting = 0;
    m_c.get(q("/Items"), {{q("userId"), m_c.userId()}, {q("recursive"), q("true")}, {q("includeItemTypes"), q("BoxSet")}, {q("sortBy"), q("SortName")}, {q("limit"), q("2000")}, {q("enableImages"), q("false")}}, [self = QPointer<DetailsPlace>(this), round](const P::Answer& a) {
        if (!self || round != self->m_setsRound) return;
        if (!a.ok()) {
            if (self->m_noSets && self->m_sets.isEmpty()) self->m_noSets->setText(a.status == 0 ? P::later() : a.error);
            return;
        }
        QList<Set> l;
        for (const Item& i : parseItems(a.json()).items) {
            Set s;
            s.id = i.id;
            s.name = i.name;
            for (const Set& old : std::as_const(self->m_sets))
                if (old.id == i.id) s = old;                      // (its tick stays until it is known better)
            s.name = i.name;
            l << s;
        }
        for (const Set& old : std::as_const(self->m_sets))
            if (old.id.isEmpty()) l << old;                       // new ones, not saved yet
        self->m_coming = l;
        for (const Set& s : std::as_const(l))
            if (!s.id.isEmpty()) self->m_setsTodo << s.id;
        self->nextSets();
    });
}

void DetailsPlace::nextSets()
{
    while (m_setsWaiting < 4 && !m_setsTodo.isEmpty()) {
        const QString id = m_setsTodo.takeFirst();
        ++m_setsWaiting;
        m_c.get(q("/Items"), {{q("userId"), m_c.userId()}, {q("parentId"), id}, {q("enableImages"), q("false")}}, [self = QPointer<DetailsPlace>(this), round = m_setsRound, id](const P::Answer& a) {
            if (!self || round != self->m_setsRound) return;
            --self->m_setsWaiting;
            for (Set& s : self->m_coming) {
                if (s.id != id || !a.ok()) continue;
                const Items all = parseItems(a.json());
                const bool ticked = s.known && s.now != s.in;     // changed here
                const bool wanted = s.now;
                s.types.clear();
                s.in = false;
                for (const Item& i : all.items) {
                    if (!s.types.contains(i.type)) s.types << i.type;
                    if (plainId(i.id) == plainId(self->m_item.id)) s.in = true;
                }
                s.count = qMax(all.total, int(all.items.size()));
                s.known = true;
                s.now = ticked ? wanted : s.in;
            }
            self->nextSets();
        });
    }
    if (m_setsWaiting > 0 || !m_setsTodo.isEmpty()) return;
    // All are known: those it is in come first, the others behind them, each by its name.
    m_sets = m_coming;
    std::stable_sort(m_sets.begin(), m_sets.end(), [](const Set& a, const Set& b) {
        const bool x = a.in || a.id.isEmpty(), y = b.in || b.id.isEmpty();
        return x != y ? x : a.name.localeAwareCompare(b.name) < 0;
    });
    m_setsKnown = true;
    showSets();
    showChanges();
}

void DetailsPlace::showSets()
{
    if (!m_rows) return;
    while (m_setRows.size() > m_sets.size()) {
        const Row r = m_setRows.takeLast();
        r.line->hide();
        r.line->deleteLater();
    }
    while (m_setRows.size() < m_sets.size()) {
        Row r;
        r.line = new QWidget;
        auto* h = new QHBoxLayout(r.line);
        h->setContentsMargins(0, 3, 0, 3);
        h->setSpacing(4);
        r.box = new QCheckBox;
        r.dot = new DotLabel({});
        r.count = jellyparts::text({}, "muted");
        r.count->setWordWrap(false);
        h->addWidget(r.box);
        h->addWidget(r.dot);
        h->addStretch(1);
        h->addWidget(r.count);
        const qsizetype n = m_setRows.size();
        connect(r.box, &QCheckBox::toggled, this, [this, n](bool on) {
            if (m_filling || n >= m_sets.size()) return;
            m_sets[n].now = on;
            m_after.clear();
            showChanges();
        });
        m_rows->addWidget(r.line);
        m_setRows << r;
    }
    m_filling = true;
    for (qsizetype i = 0; i < m_sets.size(); ++i) {
        const Set& s = m_sets.at(i);
        QCheckBox* b = m_setRows.at(i).box;
        const QString name = b->fontMetrics().elidedText(s.name, Qt::ElideRight, 210);
        b->setText(QString(name).replace(QLatin1Char('&'), QLatin1String("&&")));
        b->setAccessibleName(s.name);
        b->setProperty("tip", name == s.name ? QString() : s.name);
        b->setChecked(s.now);
    }
    m_filling = false;
    m_noSets->setVisible(m_sets.isEmpty());
    m_noSets->setText(m_setsKnown ? q("There are no collections yet. New Collection… makes the first one.") : q("Looking which collections it is in…"));
}

void DetailsPlace::newSet()
{
    const QString name = askName();
    if (name.isEmpty()) return;
    Set s;
    s.name = name;
    s.now = s.known = true;
    s.types = {m_item.type};
    m_sets.prepend(s);
    m_after.clear();
    showSets();
    showChanges();
}

// ---- a picture of one's own ----

void DetailsPlace::ownPicture()
{
    if (const QString path = askPicture(); !path.isEmpty()) addOwn(path);
}

// Dragged here from Windows: the same as Own Picture….
bool DetailsPlace::isOverPictures(const QPoint& at) const
{
    const QWidget* card = m_tiles;
    while (card && card->parentWidget() != m_board->grid()) card = card->parentWidget();
    return card && card->isVisible() && card->rect().contains(card->mapFrom(this, at));
}

void DetailsPlace::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls()) e->accept();                    // (what can't be used is told when it is let go)
}

void DetailsPlace::dragMoveEvent(QDragMoveEvent* e)
{
    const bool here = isOverPictures(e->position().toPoint());
    if (m_tiles) m_tiles->setDropping(here ? QStringLiteral("Let It Go Here: a New %1").arg(pictureName(m_kind, m_item.type)) : QString());
    if (!here) return e->ignore();
    e->setDropAction(Qt::CopyAction);                             // (the file stays where it is)
    e->accept();
}

void DetailsPlace::dragLeaveEvent(QDragLeaveEvent*)
{
    if (m_tiles) m_tiles->setDropping({});
}

void DetailsPlace::dropEvent(QDropEvent* e)
{
    if (m_tiles) m_tiles->setDropping({});
    if (!isOverPictures(e->position().toPoint())) return e->ignore();
    const QList<QUrl> all = e->mimeData()->urls();
    e->setDropAction(Qt::CopyAction);
    e->accept();
    if (const QString why = whyNoPicture(); !why.isEmpty()) return emit said(why, true);
    if (all.size() != 1) return emit said(q("Drop one picture at a time: a title has one poster."), true);
    const QString path = all.first().toLocalFile();
    if (path.isEmpty() || !QFileInfo(path).isFile()) return emit said(q("Only a picture file of this computer can be dropped here: a JPG, PNG or WebP."), true);
    addOwn(path);
}

// One that Jellyfin has goes away with Save, or stays after all.
void DetailsPlace::takeAway(const QString& id)
{
    if (!whyNoPicture().isEmpty()) return;
    const QString tag = tagsOf(m_shown, m_kind).value(id == QLatin1String("now") ? 0 : id.startsWith(QLatin1String("there/")) ? id.section(QLatin1Char('/'), 1).toInt() : -1);
    if (tag.isEmpty()) return;
    Side& s = side();
    if (s.away.contains(tag)) {
        s.away.removeAll(tag);
    } else {
        s.away << tag;
        // (a poster that is taken away isn't replaced as well, and a backdrop that goes can't come first)
        if (m_kind != QLatin1String("Backdrop") || s.chosen == id) s.chosen.clear();
    }
    m_after.clear();
    showTiles();
    showChanges();
}

void DetailsPlace::addOwn(const QString& path)
{
    const QFileInfo file(path);
    if (file.size() > kMostBytes) return emit said(QStringLiteral("%1 has %2. Jellyfin takes at most 20 MB.").arg(file.fileName(), core::fmt::size(file.size())), true);
    QThreadPool::globalInstance()->start([self = QPointer<DetailsPlace>(this), path, name = file.fileName(), id = m_item.id, kind = m_kind] {
        QFile f(path);
        const bool open = f.open(QIODevice::ReadOnly);
        const QByteArray data = open ? f.read(kMostBytes + 1) : QByteArray();
        QString why = open ? ownProblem(data) : QStringLiteral("It couldn't be opened: %1").arg(f.errorString());
        QImage img;
        if (why.isEmpty()) img = small(data);
        // (WebP: this program may have no part that opens it, Jellyfin has one)
        if (why.isEmpty() && img.isNull() && (kindOf(data).name != QLatin1String("WebP") || QImageReader::supportedImageFormats().contains("webp"))) why = q("This picture can't be opened. It is damaged.");
        QMetaObject::invokeMethod(qApp, [self, why, data, img, name, id, kind] {
            if (!self || self->m_item.id != id || self->m_saving) return;
            if (!why.isEmpty()) return emit self->said(QStringLiteral("%1: %2").arg(name, why), true);
            Side& s = self->m_sides[kind];
            const Own own{QStringLiteral("own/%1").arg(++self->m_ownCount), name, data, kindOf(data), QPixmap::fromImage(img)};
            s.own.prepend(own);
            s.chosen = own.id;
            if (kind != QLatin1String("Backdrop")) s.away.clear();                                     // (it takes the old one's place)
            self->m_after.clear();
            self->showTabs();
            self->showTiles();
            if (self->m_tiles) self->m_tiles->scrollToTop();
            self->showChanges();
        }, Qt::QueuedConnection);
    });
}

// ---------------------------------------------------------------------------------------------------------------
// What was changed

int DetailsPlace::changedFacts() const { return m_known ? differing(tidy(factsIn(m_shown)), typed()) & factsOf(m_item.type) : 0; }

QStringList DetailsPlace::changedWords() const
{
    QStringList l;
    for (const QString& k : pictureKinds(m_item.type))
        if (!m_sides.value(k).chosen.isEmpty()) l << pictureName(k, m_item.type).toLower();
    const int facts = changedFacts();
    for (const Fact f : kFacts)
        if (facts & f) l << word(f);
    for (const Set& s : m_sets)
        if (s.now != s.in) {
            l << q("collections");
            break;
        }
    return l;
}

QStringList DetailsPlace::tagsOf(const QJsonObject& item, const QString& kind) const
{
    if (kind == QLatin1String("Backdrop")) return backdropsOf(item);
    const QString tag = tagOf(item, kind);
    return tag.isEmpty() ? QStringList() : QStringList{tag};
}

QStringList DetailsPlace::awayWords() const
{
    QStringList l;
    for (const QString& k : pictureKinds(m_item.type))
        if (const qsizetype n = m_sides.value(k).away.size(); n > 0) l << awayWord(k, m_item.type, int(n), int(tagsOf(m_shown, k).size()));
    return l;
}

QStringList DetailsPlace::goneFiles() const
{
    QStringList l;
    for (const QString& kind : pictureKinds(m_item.type)) {
        const QStringList tags = tagsOf(m_shown, kind);
        for (const QString& tag : m_sides.value(kind).away)
            if (const QString file = m_files.value(QStringLiteral("%1/%2").arg(kind).arg(tags.indexOf(tag))); inLibrary(m_c.libraries(), file)) l << file;
    }
    return l;
}

QString DetailsPlace::changes() const
{
    QStringList l{changedText(changedWords()), awayText(awayWords())};
    l.removeAll(QString());
    return l.join(QLatin1Char(' '));
}

QString DetailsPlace::whyNoPicture() const { return m_saving ? q("It is being saved.") : !m_known ? q("Jellyfin is being asked about this title.") : whyNot(); }

void DetailsPlace::drop()
{
    if (m_saving) return;
    for (Side& s : m_sides) {
        s.chosen.clear();
        s.away.clear();
    }
    m_facts = factsIn(m_shown);
    m_sets.removeIf([](const Set& s) { return s.id.isEmpty(); });
    for (Set& s : m_sets) s.now = s.in;
    showFacts();
    showSets();
    showTabs();
    showTiles();
    showChanges();
}

void DetailsPlace::showChanges()
{
    const QString why = whyNot();
    const bool may = why.isEmpty() && m_known && !m_saving;
    const int facts = changedFacts();
    const QStringList words = changedWords(), away = awayWords();
    const bool nothing = words.isEmpty() && away.isEmpty();
    // All three cards tell it in the same way: a dot and "Changed" in the head, and a dot at the tab or the line.
    const auto head = [this](const char* card, bool changed, const QString& also = {}) {
        if (DotLabel* l = m_heads.value(q(card))) {
            QStringList t{changed ? q("Changed") : QString(), also};
            t.removeAll(QString());
            l->setOn(changed);
            l->setText(t.join(q(" · ")));
        }
    };
    if (m_tiles) {
        QSet<int> dots;
        const QStringList kinds = pictureKinds(m_item.type);
        for (int k = 0; k < kinds.size(); ++k)
            if (const Side s = m_sides.value(kinds.at(k)); !s.chosen.isEmpty() || !s.away.isEmpty()) dots << k;
        m_tabs->setDots(dots);
        head("pictures", !dots.isEmpty());
        m_tiles->setMay(may);
        jellyparts::may(m_own, whyNoPicture(), q("A JPG, PNG or WebP picture from this computer. It can also be dragged here. Nothing is sent before Save."));
    }
    if (m_overview) {
        head("details", facts);
        for (const Fact f : kFacts) {
            QWidget* w = f == Year ? static_cast<QWidget*>(m_year) : f == Overview ? static_cast<QWidget*>(m_overview) : f == Tags ? static_cast<QWidget*>(m_tags) : m_fields.value(f);
            w->setEnabled(may);
            m_labels.value(f)->setOn(facts & f);
        }
        const QString wrong = m_known ? details::problem(typed()) : QString();
        m_wrong->setText(wrong);
        m_wrong->setVisible(!wrong.isEmpty());
        mark(m_fields.value(Title), "wrong", !wrong.isEmpty());
        m_keep->setEnabled(may);
        const Locks locks = locksIn(m_shown);
        m_note->setText(facts && m_keep->isChecked() ? lockNote(locks, m_item.type, facts) : QString());
    }
    if (m_rows) {
        int in = 0;
        bool changed = false;
        for (qsizetype i = 0; i < m_sets.size() && i < m_setRows.size(); ++i) {
            const Set& s = m_sets.at(i);
            const Row& r = m_setRows.at(i);
            in += s.now ? 1 : 0;
            changed = changed || s.now != s.in;
            r.box->setEnabled(may && s.known);
            r.box->setToolTip(!s.known ? q("Jellyfin didn't say what is in it.") : !why.isEmpty() ? why : r.box->property("tip").toString());
            r.dot->setOn(s.now != s.in);
            const int count = s.count + (s.now && !s.in ? 1 : !s.now && s.in ? -1 : 0);
            QStringList types = s.types;
            if (s.now && !types.contains(m_item.type)) types << m_item.type;
            r.count->setText(s.id.isEmpty() ? q("New") : s.known ? membersText(count, types) : QString());
        }
        head("collections", changed, m_sets.isEmpty() || !m_setsKnown ? QString() : QStringLiteral("In %1 of %2").arg(in).arg(m_sets.size()));
        jellyparts::may(m_newSet, m_saving ? q("It is being saved.") : !m_known || !m_setsKnown ? q("Jellyfin is being asked which collections there are.") : why, q("It is made when you press Save."));
    }

    // The row at the bottom.
    const bool undo = nothing && m_saved.id == m_item.id && m_saved.any();
    QStringList t;
    if (m_saving) {
        t << m_doing;
    } else if (!m_known) {
        t << (m_problem.isEmpty() ? q("Asking Jellyfin…") : m_problem);
    } else if (!why.isEmpty()) {
        t << why;
    } else if (!nothing) {
        bool pictures = false;
        for (const Side& s : std::as_const(m_sides)) pictures = pictures || !s.chosen.isEmpty();
        t << changes();
        t << goneFilesText(goneFiles(), m_item.type);
        if (m_c.has(P::Libraries)) t << besideText(besideOf(m_c.libraries(), m_shown.value(q("Path")).toString()), pictures, facts, m_item.type);
        t << fileStays(m_item.type);
    } else {
        t << (!m_after.isEmpty() ? m_after : undo ? q("Nothing is changed since the last Save. Undo brings back what was there before it.") : q("Nothing is changed yet."));
    }
    t.removeAll(QString());
    m_said->setText(t.join(QLatin1Char(' ')));
    const QString wrong = details::problem(typed());
    jellyparts::may(m_save, m_saving ? q("It is being saved.") : !m_known ? q("Jellyfin is being asked about this title.") : !why.isEmpty() ? why : nothing ? q("Nothing is changed yet.") : wrong, QStringLiteral("Sends this to Jellyfin (Ctrl+S). %1").arg(changes()));
    jellyparts::may(m_undoButton, m_saving ? q("It is being saved.") : nothing && !undo ? q("There is nothing to undo.") : nothing ? why : QString(),
                    nothing ? q("Brings back what was there before the last Save, the picture too.") : q("Takes back what was changed here. Nothing of it was sent yet."));
}

// ---------------------------------------------------------------------------------------------------------------
// Save

void DetailsPlace::begin(const QString& doing)
{
    m_focus = focusWidget();
    m_saving = true;
    m_doing = doing;
    m_after.clear();
    m_good.clear();
    m_bad.clear();
    showChanges();
}

void DetailsPlace::tellDoing(const QString& text)
{
    m_doing = text;
    showChanges();
}

void DetailsPlace::run(QList<Job> jobs, std::function<void()> end)
{
    if (jobs.isEmpty()) return end();
    const Job now = jobs.takeFirst();
    now.run([self = QPointer<DetailsPlace>(this), now, jobs, end](bool ok, const QString& why) {
        if (!self) return;
        if (ok) self->m_good << now.word;
        else self->m_bad << now.word + q(" (") + (why.isEmpty() ? q("Jellyfin didn't say why") : why.endsWith(QLatin1Char('.')) ? why.chopped(1) : why) + QLatin1Char(')');
        // (each part stands for itself: the others are still tried, unless the server is gone)
        if (self->m_c.state() == P::Ready) return self->run(jobs, end);
        for (const Job& j : jobs) self->m_bad << j.word;
        end();
    });
}

void DetailsPlace::save()
{
    if (m_saving || !m_known || !whyNot().isEmpty() || !hasChanges() || !details::problem(typed()).isEmpty()) return;
    begin(q("Asking Jellyfin how it is now…"));
    m_c.get(q("/Items/") + m_item.id, {{q("userId"), m_c.userId()}}, [self = QPointer<DetailsPlace>(this), id = m_item.id](const P::Answer& a) {
        if (!self || self->m_item.id != id) return;
        const QJsonObject fresh = a.json().object();
        if (!a.ok() || fresh.value(q("Id")).toString().isEmpty()) {
            self->m_saving = false;
            self->showChanges();
            return emit self->said(q("Nothing was saved. ") + (a.status == 404 ? q("It isn't in Jellyfin any more.") : a.ok() ? q("Jellyfin's answer couldn't be read.") : a.error), true);
        }
        QStringList kinds;
        for (const QString& k : pictureKinds(self->m_item.type))
            if (const Side s = self->m_sides.value(k); !s.chosen.isEmpty() || !s.away.isEmpty()) kinds << k;
        // (which backdrop is meant is known by its place: then none of them may have changed)
        const Side backs = self->m_sides.value(q("Backdrop"));
        if (const Differs d = differs(self->m_shown, fresh, kinds, factsOf(self->m_item.type), !backs.away.isEmpty() || backs.chosen.startsWith(QLatin1String("there/"))); d.any()) {
            self->m_saving = false;
            self->showChanges();
            return self->conflict(fresh, d);
        }
        self->send(fresh, kinds);
    });
}

void DetailsPlace::send(const QJsonObject& fresh, const QStringList& kinds)
{
    m_new = {};
    m_new.id = m_item.id;
    m_new.locksBefore = locksIn(fresh);
    QList<Job> jobs;
    if (const int facts = changedFacts()) {
        QStringList words;
        for (const Fact f : kFacts)
            if (facts & f) words << word(f);
        const Locks locks = m_keep && !m_keep->isChecked() ? m_new.locksBefore : locksFor(m_new.locksBefore, m_item.type, facts);
        m_new.before = factsIn(fresh);
        jobs << factsJob(fresh, facts, typed(), locks, details::list(words));
    }
    for (const QString& k : kinds) {
        if (!m_sides.value(k).away.isEmpty() && (k == QLatin1String("Backdrop") || m_sides.value(k).chosen.isEmpty())) jobs << awayJob(k, fresh);
        if (!m_sides.value(k).chosen.isEmpty()) jobs << pictureJob(k, fresh);
    }
    const QString id = m_item.id;
    for (const Set& s : std::as_const(m_sets)) {
        if (s.now == s.in) continue;
        const QString said = QStringLiteral("the collection %1").arg(s.name), doing = QStringLiteral("Saving the collection %1…").arg(s.name);
        if (s.id.isEmpty())
            jobs << Job{said, [this, s, id, doing](Done done) {
                tellDoing(doing);
                m_c.send("POST", q("/Collections"), {{q("name"), s.name}, {q("ids"), id}}, {}, [self = QPointer<DetailsPlace>(this), s, done](const P::Answer& a) {
                    const QString made = a.json().object().value(q("Id")).toString();
                    if (self && a.ok()) {
                        if (!made.isEmpty()) self->m_new.made << qMakePair(made, s.name);
                        for (Set& x : self->m_sets)
                            if (x.id.isEmpty() && x.name == s.name) {
                                x.id = made;
                                x.in = true;
                                x.count = 1;
                            }
                    }
                    done(a.ok(), a.error);
                }, 60000);
            }};
        else
            jobs << Job{said, [this, s, id, doing](Done done) {
                tellDoing(doing);
                m_c.change(s.now ? "POST" : "DELETE", QStringLiteral("/Collections/%1/Items").arg(s.id), {{q("ids"), id}}, {}, {}, [self = QPointer<DetailsPlace>(this), s, done](bool ok, const QString& why) {
                    if (self && ok) {
                        (s.now ? self->m_new.in : self->m_new.out) << qMakePair(s.id, s.name);
                        for (Set& x : self->m_sets)
                            if (x.id == s.id) {
                                x.count += s.now ? 1 : -1;
                                x.in = s.now;
                            }
                    }
                    done(ok, why);
                });
            }};
    }
    run(jobs, [self = QPointer<DetailsPlace>(this)] { if (self) self->finish(false); });
}

DetailsPlace::Job DetailsPlace::factsJob(const QJsonObject& fresh, int which, const Facts& to, const Locks& locks, const QString& words)
{
    const QJsonObject whole = withLocks(with(fresh, to, which), locks);
    m_factWords = words;
    return {words, [this, whole, which, id = m_item.id](Done done) {
        tellDoing(q("Saving the details…"));
        m_new.facts = which;
        m_c.send("POST", q("/Items/") + id, {}, bytes(whole), [done](const P::Answer& a) { done(a.ok(), a.error); }, 60000);
    }};
}

void DetailsPlace::swap(const QString& id, int from, int to, Done done)
{
    m_c.change("POST", QStringLiteral("/Items/%1/Images/Backdrop/%2/Index").arg(id).arg(from), {{q("newIndex"), QString::number(to)}}, {}, {}, std::move(done));
}

DetailsPlace::Job DetailsPlace::pictureJob(const QString& kind, const QJsonObject& fresh)
{
    const QString name = pictureName(kind, m_item.type).toLower(), id = m_item.id, choice = m_sides.value(kind).chosen, tag = tagOf(fresh, kind);
    const QStringList there = backdropsOf(fresh);
    const auto self = QPointer<DetailsPlace>(this);

    // The backdrops as they are when it is their turn: some may have been taken away a moment ago.
    const auto look = [this, self, id](Done done, std::function<void(const QStringList&)> then) {
        m_c.get(q("/Items/") + id, {{q("userId"), m_c.userId()}}, [self, done, then](const P::Answer& a) {
            if (!self) return;
            if (!a.ok() || a.json().object().isEmpty()) return done(false, a.error);
            then(backdropsOf(a.json().object()));
        });
    };

    // One of the backdrops that are there: it changes places with the first one.
    if (choice.startsWith(QLatin1String("there/")))
        return {name, [this, self, name, id, kind, look, mine = there.value(choice.section(QLatin1Char('/'), 1).toInt())](Done done) {
            tellDoing(QStringLiteral("Saving the %1…").arg(name));
            look(done, [this, id, kind, mine, done](const QStringList& now) {
                const int k = int(now.indexOf(mine));
                if (k < 0) return done(false, q("it isn't there any more"));
                if (k == 0) return done(true, {});                // (the ones before it are gone)
                m_new.pictures << Put{kind, Put::Swapped, {}, {}, k, now, {}};
                swap(id, k, 0, done);
            });
        }};

    // Sends the new one, or lets Jellyfin load it.
    const auto place = [this, name, id, kind, choice](Done done) {
        if (choice.startsWith(QLatin1String("own/"))) {
            for (const Own& o : m_sides.value(kind).own)
                if (o.id == choice) return m_c.sendPicture(id, kind, o.kind.type.toLatin1(), o.bytes, done);
            return done(false, q("The picture isn't here any more."));
        }
        const QString address = choice.section(QLatin1Char('/'), 1);
        m_c.send("POST", QStringLiteral("/Items/%1/RemoteImages/Download").arg(id), {{q("type"), kind}, {q("imageUrl"), address}}, {}, [done, address](const P::Answer& a) {
            done(a.ok(), a.ok() || a.status == 401 || a.status == 403 ? a.error : a.status == 0 ? QStringLiteral("Jellyfin didn't get it from %1 in time").arg(hostOf(address)) : QStringLiteral("Jellyfin couldn't load it from %1").arg(hostOf(address)));
        }, 120000, true);
    };

    if (kind == QLatin1String("Backdrop"))                        // it comes behind those that are there, and then to the front
        return {name, [this, self, name, id, kind, look, place](Done done) {
            tellDoing(QStringLiteral("Saving the %1…").arg(name));
            look(done, [this, self, id, kind, place, done](const QStringList& there) {
                m_new.pictures << Put{kind, Put::Added, {}, {}, int(there.size()), there, {}};
                place([self, id, there, done](bool ok, const QString& why) {
                    if (!self) return;
                    if (!ok || there.isEmpty()) return done(ok, why);
                    self->m_c.get(q("/Items/") + id, {{q("userId"), self->m_c.userId()}}, [self, id, there, done](const P::Answer& a) {
                        if (!self) return;
                        if (!a.ok() || backdropsOf(a.json().object()).size() != there.size() + 1) return done(false, q("Jellyfin has it, but not as the first one"));
                        self->swap(id, int(there.size()), 0, [done](bool swapped, const QString& no) { done(swapped, swapped ? QString() : q("Jellyfin has it, but not as the first one. ") + no); });
                    });
                });
            });
        }};

    return {name, [this, self, name, id, kind, tag, place](Done done) {
        tellDoing(QStringLiteral("Saving the %1…").arg(name));
        const auto go = [this, kind, tag, place, done](const QByteArray& was, const QByteArray& type) {
            m_new.pictures << Put{kind, Put::Replaced, was, type, 0, {tag}, {}};
            place(done);
        };
        if (tag.isEmpty()) return go({}, {});
        // The one that is there is fetched first: without it there would be no way back, so then it stays.
        m_c.pictureFile({id, kind, tag}, [self, go, done](const P::Answer& a, const QByteArray& type) {
            if (!self) return;
            if (!a.ok() || a.body.isEmpty()) return done(false, q("the one that is there couldn't be kept for Undo, so it stays. ") + a.error);
            go(a.body, type.isEmpty() ? QByteArray("image/jpeg") : type);
        });
    }};
}

// ---- a picture is taken away ----

// From the last to the first: so the others keep their numbers until it is their turn.
DetailsPlace::Job DetailsPlace::awayJob(const QString& kind, const QJsonObject& fresh)
{
    const QStringList there = tagsOf(fresh, kind), away = m_sides.value(kind).away;
    const QString what = awayWord(kind, m_item.type, int(away.size()), int(there.size()));
    QList<int> at;
    for (int k = int(there.size()) - 1; k >= 0; --k)
        if (away.contains(there.at(k))) at << k;
    return {QStringLiteral("taking away %1").arg(what.at(0).isDigit() || what.startsWith(QLatin1String("all ")) ? what : QStringLiteral("the ") + what), [this, kind, there, at](Done done) {
        tellDoing(QStringLiteral("Taking the %1 away…").arg(pictureName(kind, m_item.type).toLower()));
        m_new.pictures << Put{kind, Put::Removed, {}, {}, 0, there, {}};
        takeNext(kind, there, at, done);
    }};
}

void DetailsPlace::takeNext(const QString& kind, const QStringList& there, QList<int> at, Done done)
{
    if (at.isEmpty()) return done(true, {});
    const int k = at.takeFirst();
    const QString id = m_item.id, place = kind == QLatin1String("Backdrop") ? QStringLiteral("Backdrop/%1").arg(k) : kind, tag = there.at(k);
    const auto self = QPointer<DetailsPlace>(this);
    const auto put = [self, kind]() -> Put& {
        for (Put& p : self->m_new.pictures)
            if (p.kind == kind && p.how == Put::Removed) return p;
        self->m_new.pictures << Put{kind, Put::Removed, {}, {}, 0, {}, {}};
        return self->m_new.pictures.last();
    };
    // It is kept first: without it there would be no way back, so then it stays. And then it is looked whether it is still the one that
    // is meant: what is deleted is named only by its number.
    m_c.pictureFile({id, place, tag}, [self, kind, id, place, tag, there, at, k, put, done](const P::Answer& file, const QByteArray& type) {
        if (!self) return;
        if (!file.ok() || file.body.isEmpty()) return done(false, q("it couldn't be kept for Undo, so it stays. ") + file.error);
        self->m_c.get(q("/Items/") + id, {{q("userId"), self->m_c.userId()}}, [self, kind, id, place, tag, there, at, k, put, done, file, type](const P::Answer& a) {
            if (!self) return;
            if (!a.ok()) return done(false, a.error);
            const QStringList now = self->tagsOf(a.json().object(), kind);
            if (now.mid(0, k + 1) != there.mid(0, k + 1)) return done(false, q("the pictures there have changed meanwhile, so it stays"));
            put().gone.prepend(Gone{k, tag, file.body, type.isEmpty() ? QByteArray("image/jpeg") : type});
            self->m_c.change("DELETE", QStringLiteral("/Items/%1/Images/%2").arg(id, place), {}, {}, {}, [self, kind, id, tag, there, at, put, done](bool ok, const QString& why) {
                if (!self) return;
                if (ok) return self->takeNext(kind, there, at, done);
                // (an answer that got lost doesn't mean that it is still there)
                self->m_c.get(q("/Items/") + id, {{q("userId"), self->m_c.userId()}}, [self, kind, tag, there, at, put, done, why](const P::Answer& b) {
                    if (!self) return;
                    if (b.ok() && !self->tagsOf(b.json().object(), kind).contains(tag)) return self->takeNext(kind, there, at, done);
                    if (b.ok()) put().gone.removeFirst();
                    done(false, why);
                });
            });
        });
    });
}

// A backdrop comes back behind the others and is then moved up, one place at a time: so the others keep their order.
void DetailsPlace::moveUp(const QString& id, int from, int to, Done done)
{
    if (from <= to) return done(true, {});
    swap(id, from, from - 1, [self = QPointer<DetailsPlace>(this), id, from, to, done](bool ok, const QString& why) {
        if (!self) return;
        if (!ok) return done(false, q("it is back, but not at its old place. ") + why);
        self->moveUp(id, from - 1, to, done);
    });
}

void DetailsPlace::putBack(const QString& id, QList<Gone> all, Done done)
{
    if (all.isEmpty()) return done(true, {});
    const Gone g = all.takeFirst();
    const auto self = QPointer<DetailsPlace>(this);
    m_c.sendPicture(id, q("Backdrop"), g.type, g.bytes, [self, id, g, all, done](bool ok, const QString& why) {
        if (!self) return;
        if (!ok) return done(false, why);
        for (Put& p : self->m_saved.pictures)
            if (p.how == Put::Removed && p.kind == QLatin1String("Backdrop")) p.gone.removeIf([&g](const Gone& x) { return x.tag == g.tag && x.index == g.index; });
        self->m_c.get(q("/Items/") + id, {{q("userId"), self->m_c.userId()}}, [self, id, g, all, done](const P::Answer& a) {
            if (!self) return;
            if (!a.ok()) return done(false, q("it is back, but not at its old place. ") + a.error);
            self->moveUp(id, int(backdropsOf(a.json().object()).size()) - 1, g.index, [self, id, all, done](bool moved, const QString& no) {
                if (!self) return;
                if (!moved) return done(false, no);
                self->putBack(id, all, done);
            });
        });
    });
}

// What came of it is asked of Jellyfin itself: an answer that got lost doesn't mean that nothing was saved.
void DetailsPlace::finish(bool undoing)
{
    tellDoing(q("Looking how it is in Jellyfin now…"));
    m_c.get(q("/Items/") + m_item.id, {{q("userId"), m_c.userId()}}, [self = QPointer<DetailsPlace>(this), undoing, id = m_item.id](const P::Answer& a) {
        if (!self || self->m_item.id != id) return;
        DetailsPlace& me = *self;
        const QJsonObject now = a.json().object();
        const bool known = a.ok() && !now.value(q("Id")).toString().isEmpty();
        me.m_saving = false;
        if (!undoing) {
            // The facts that are there as they were typed are saved.
            const int left = known ? differing(tidy(factsIn(now)), me.typed()) & me.m_new.facts : 0;
            if (left && me.m_good.contains(me.m_factWords)) {     // Jellyfin said yes, and has something else
                QStringList words, others;
                for (const Fact f : kFacts)
                    if (me.m_new.facts & f) (left & f ? others : words) << word(f);
                me.m_good.removeOne(me.m_factWords);
                if (!words.isEmpty()) me.m_good.prepend(details::list(words));
                me.m_bad.prepend(details::list(others) + q(" (Jellyfin took it and still has something else)"));
            }
            if (known && me.m_new.facts) {
                me.m_new.facts &= differing(me.m_new.before, factsIn(now));
                me.m_new.after = factsIn(now);
                me.m_new.locksAfter = locksIn(now);
            }
            QList<Put> put;
            for (Put& p : me.m_new.pictures) {
                p.after = p.kind == QLatin1String("Backdrop") ? backdropsOf(now) : QStringList{tagOf(now, p.kind)};
                if (p.how == Put::Removed) {                      // each that is gone can be brought back, whatever became of the others
                    for (const Gone& g : std::as_const(p.gone)) me.m_sides[p.kind].away.removeAll(g.tag);
                    if (!p.gone.isEmpty()) put << p;
                } else if (known && p.after != p.before) {
                    put << p;
                }
            }
            for (const QString& k : pictureKinds(me.m_item.type))
                if (me.m_good.contains(pictureName(k, me.m_item.type).toLower())) me.m_sides[k].chosen.clear();
            me.m_new.pictures = put;
            if (me.m_new.any()) me.m_saved = me.m_new;
            if (known) me.takeItem(now, me.m_bad.isEmpty() ? 0 : left);
            if (me.m_bad.isEmpty()) me.m_after = me.m_new.any() ? q("Saved. Undo brings back what was there before.") : q("Saved.");      // (the sample keeps nothing)
            for (Side& s : me.m_sides)
                if (s.chosen.isEmpty()) s.own.clear();            // (it is the one in use now)
            emit me.said(me.m_bad.isEmpty() ? QStringLiteral("Saved for %1: %2.").arg(nameOf(me.m_item), details::list(me.m_good)) : (me.m_good.isEmpty() ? QString() : QStringLiteral("Saved: %1. ").arg(details::list(me.m_good))) + QStringLiteral("Not saved: %1.").arg(me.m_bad.join(q("; "))), !me.m_bad.isEmpty());
        } else {
            me.m_saved.pictures.removeIf([](const Put& p) { return p.how == Put::Removed && p.gone.isEmpty(); });
            if (known) me.takeItem(now, 0);
            if (me.m_bad.isEmpty()) me.m_after = q("What was there before the last Save is back.");
            emit me.said(me.m_bad.isEmpty() ? QStringLiteral("Brought back for %1: %2.").arg(nameOf(me.m_item), details::list(me.m_good)) : (me.m_good.isEmpty() ? QString() : QStringLiteral("Brought back: %1. ").arg(details::list(me.m_good))) + QStringLiteral("Not brought back: %1.").arg(me.m_bad.join(q("; "))), !me.m_bad.isEmpty());
        }
        me.showTabs();
        me.showTiles();
        me.showSets();
        me.showChanges();
        me.askSizes();
        if (takesCollections(me.m_item.type)) me.askSets();
        const QString sets = q("collection ");
        for (const QString& w : std::as_const(me.m_good))
            if (w.contains(sets)) {
                emit me.m_do.setsChanged();
                break;
            }
        if (me.m_focus) me.m_focus->setFocus();
        emit me.m_do.renewed(id);                                 // its page, and every list it is in
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Somebody else was faster

void DetailsPlace::conflict(const QJsonObject& now, const Differs& d)
{
    AskDialog* a = ask(QStringLiteral("%1 Was Changed Meanwhile").arg(nameOf(m_item)), q("Take the New Values"));
    a->setObjectName(q("detailsConflict"));
    a->setMinimumWidth(560);
    a->say(q("Somebody else, or Jellyfin itself, has changed it since you opened this page. Nothing was saved."));
    auto* box = new QWidget;
    auto* g = new QGridLayout(box);
    g->setContentsMargins(0, 4, 0, 4);
    g->setHorizontalSpacing(18);
    g->setVerticalSpacing(8);
    g->setColumnStretch(1, 1);
    g->setColumnStretch(2, 1);
    int row = 0;
    const auto put = [&](const QString& name, const QString& theirs, const QString& mine, const char* look) {
        int c = 0;
        for (const QString& t : {name, theirs, mine}) {
            auto* l = jellyparts::text(t, c == 0 ? "muted" : look);
            l->setTextInteractionFlags(Qt::TextSelectableByMouse);
            g->addWidget(l, row, c++, Qt::AlignTop);
        }
        ++row;
    };
    put({}, q("In Jellyfin Now"), q("On This Page"), "value");
    const Facts theirs = factsIn(now), mine = typed();
    for (const Fact f : kFacts)
        if (d.facts & f) put(label(f), valueText(theirs, f), valueText(mine, f), "");
    for (const QString& k : d.pictures) put(pictureName(k, m_item.type), tagOf(now, k).isEmpty() ? q("None any more") : q("Another one"), !m_sides.value(k).chosen.isEmpty() ? q("The one you chose") : q("One that goes away"), "");
    a->body()->addWidget(box);
    a->say(q("Either way nothing is sent before you press Save again."), true);
    auto* keep = new QPushButton(q("Go On With Mine"));
    keep->setAutoDefault(false);
    keep->setToolTip(q("What you typed stays in the fields. Save then writes it over the new values."));
    a->foot()->insertWidget(0, keep);
    connect(keep, &QPushButton::clicked, this, [this, a, now] {
        const int mineToo = changedFacts();
        a->reject();
        takeItem(now, mineToo);
        askSizes();
    });
    a->setWork([this, now, d](Done done) {
        done(true, {});
        const int mineOnly = changedFacts() & ~d.facts;           // what only you have changed stays
        for (const QString& k : d.pictures) {
            m_sides[k].chosen.clear();
            m_sides[k].away.clear();
        }
        takeItem(now, mineOnly);
        askSizes();
    });
    a->open();
}

// ---------------------------------------------------------------------------------------------------------------
// Undo

void DetailsPlace::undo()
{
    if (m_saving) return;
    if (hasChanges()) {
        drop();
        m_after = q("What you had changed is taken back. Nothing of it was sent.");
        return showChanges();
    }
    if (m_saved.id != m_item.id || !m_saved.any() || !whyNot().isEmpty() || !m_known) return;
    begin(q("Asking Jellyfin how it is now…"));
    m_c.get(q("/Items/") + m_item.id, {{q("userId"), m_c.userId()}}, [self = QPointer<DetailsPlace>(this), id = m_item.id](const P::Answer& a) {
        if (!self || self->m_item.id != id) return;
        const QJsonObject fresh = a.json().object();
        if (!a.ok() || fresh.value(q("Id")).toString().isEmpty()) {
            self->m_saving = false;
            self->showChanges();
            return emit self->said(q("Nothing was brought back. ") + (a.status == 404 ? q("It isn't in Jellyfin any more.") : a.error), true);
        }
        self->bringBack(fresh);
    });
}

void DetailsPlace::bringBack(const QJsonObject& fresh)
{
    const auto self = QPointer<DetailsPlace>(this);
    const QString id = m_item.id, since = q("changed again since, so it stays as it is now");
    const Saved was = m_saved;
    QList<Job> jobs;
    const auto stays = [&jobs, since](const QString& what) { jobs << Job{what, [since](Done done) { done(false, since); }}; };
    if (was.facts) {
        const int others = was.facts & differing(factsIn(fresh), was.after), mine = was.facts & ~others;
        QStringList words, no;
        for (const Fact f : kFacts) {
            if (mine & f) words << word(f);
            if (others & f) no << word(f);
        }
        // Only the locks that Save has set are taken off again.
        Locks locks = locksIn(fresh);
        for (const QString& f : was.locksAfter.fields)
            if (!was.locksBefore.fields.contains(f)) locks.fields.removeAll(f);
        if (was.locksAfter.whole && !was.locksBefore.whole) locks.whole = false;
        if (mine) {
            const QJsonObject whole = withLocks(with(fresh, was.before, mine), locks);
            jobs << Job{details::list(words), [this, self, whole, id](Done done) {
                tellDoing(q("Bringing back the details…"));
                m_c.send("POST", q("/Items/") + id, {}, bytes(whole), [self, done](const P::Answer& a) {
                    if (self && a.ok()) self->m_saved.facts = 0;
                    done(a.ok(), a.error);
                }, 60000);
            }};
        }
        if (!no.isEmpty()) {
            stays(details::list(no));
            if (!mine) m_saved.facts = 0;
        }
    }
    // It is back: nothing to undo of it any more.
    const auto gone = [self](const QString& kind) {
        if (self) self->m_saved.pictures.removeIf([&kind](const Put& p) { return p.kind == kind && p.how != Put::Removed; });
    };
    const auto back = [self](const QString& kind) {
        if (self) self->m_saved.pictures.removeIf([&kind](const Put& p) { return p.kind == kind && p.how == Put::Removed; });
    };
    // (the last step first: the backdrops stand again as they were when some of them were taken away)
    for (auto it = was.pictures.crbegin(); it != was.pictures.crend(); ++it) {
        const Put& p = *it;
        if (p.how == Put::Removed) {
            const QString what = awayWord(p.kind, m_item.type, int(p.gone.size()), int(p.before.size()));
            const Gone first = p.gone.value(0);
            if (p.kind == QLatin1String("Backdrop")) {
                jobs << Job{what, [this, id, p, back](Done done) {
                    tellDoing(q("Bringing back the backdrops…"));
                    putBack(id, p.gone, [p, back, done](bool ok, const QString& why) {
                        if (ok) back(p.kind);
                        done(ok, why);
                    });
                }};
            } else if (!tagOf(fresh, p.kind).isEmpty()) {         // (there is another one now)
                stays(what);
                back(p.kind);
            } else {
                jobs << Job{what, [this, id, p, first, back, what](Done done) {
                    tellDoing(QStringLiteral("Bringing back the %1…").arg(what));
                    m_c.sendPicture(id, p.kind, first.type, first.bytes, [p, back, done](bool ok, const QString& why) {
                        if (ok) back(p.kind);
                        done(ok, why);
                    });
                }};
            }
            continue;
        }
        const QString name = pictureName(p.kind, m_item.type).toLower(), doing = QStringLiteral("Bringing back the %1…").arg(name);
        const QStringList now = p.kind == QLatin1String("Backdrop") ? backdropsOf(fresh) : QStringList{tagOf(fresh, p.kind)};
        if (now != p.after) {
            stays(name);
            gone(p.kind);
            continue;
        }
        if (p.how == Put::Swapped) {
            jobs << Job{name, [this, id, p, gone, doing](Done done) {
                tellDoing(doing);
                swap(id, p.index, 0, [gone, p, done](bool ok, const QString& why) {
                    if (ok) gone(p.kind);
                    done(ok, why);
                });
            }};
        } else if (p.how == Put::Replaced && !p.bytes.isEmpty()) {
            jobs << Job{name, [this, id, p, gone, doing](Done done) {
                tellDoing(doing);
                m_c.sendPicture(id, p.kind, p.type, p.bytes, [gone, p, done](bool ok, const QString& why) {
                    if (ok) gone(p.kind);
                    done(ok, why);
                });
            }};
        } else {
            // There was none before: the one that Save has put there is taken away again. (Its tag says that it is still that one.)
            // Beside other backdrops it first goes back to its old place, and is taken away only if it really stands there: byte
            // for byte the one that was at the front.
            const auto remove = [this, id, p, gone](int index, Done done) {
                m_c.change("DELETE", QStringLiteral("/Items/%1/Images/%2%3").arg(id, p.kind, p.kind == QLatin1String("Backdrop") ? QStringLiteral("/%1").arg(index) : QString()), {}, {}, {}, [gone, p, done](bool ok, const QString& why) {
                    if (ok) gone(p.kind);
                    done(ok, why);
                });
            };
            jobs << Job{name, [this, self, id, p, doing, remove](Done done) {
                tellDoing(doing);
                if (p.how == Put::Replaced || p.index == 0) return remove(0, done);
                m_c.pictureFile({id, q("Backdrop/0"), p.after.value(0)}, [self, id, p, remove, done](const P::Answer& front, const QByteArray&) {
                    if (!self) return;
                    if (!front.ok()) return done(false, front.error);
                    self->swap(id, p.index, 0, [self, id, p, remove, done, mine = front.body](bool ok, const QString& why) {
                        if (!self) return;
                        if (!ok) return done(false, why);
                        self->m_c.pictureFile({id, QStringLiteral("Backdrop/%1").arg(p.index), QString::number(QDateTime::currentMSecsSinceEpoch())}, [self, p, remove, done, mine](const P::Answer& last, const QByteArray&) {
                            if (!self) return;
                            if (last.ok() && last.body == mine) return remove(p.index, done);
                            done(false, q("the old one is the first again, and the new one stays behind it"));
                        });
                    });
                });
            }};
        }
    }
    const auto set = [&](const QPair<QString, QString>& s, bool in, QList<QPair<QString, QString>> Saved::*from) {
        jobs << Job{QStringLiteral("the collection %1").arg(s.second), [this, self, s, id, in, from](Done done) {
            tellDoing(QStringLiteral("Bringing back the collection %1…").arg(s.second));
            m_c.change(in ? "POST" : "DELETE", QStringLiteral("/Collections/%1/Items").arg(s.first), {{q("ids"), id}}, {}, {}, [self, s, from, done](bool ok, const QString& why) {
                if (self && ok) (self->m_saved.*from).removeAll(s);
                done(ok, why);
            });
        }};
    };
    for (const auto& s : was.in) set(s, false, &Saved::in);
    for (const auto& s : was.out) set(s, true, &Saved::out);
    for (const auto& s : was.made) set(s, false, &Saved::made);   // (the new collection stays, empty: nothing of Jellyfin's is deleted here)
    run(jobs, [self] { if (self) self->finish(true); });
}
