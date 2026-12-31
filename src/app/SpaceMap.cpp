#include "SpaceMap.h"

#include "Themes.h"
#include "core/Format.h"

#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QPainterPath>
#include <QPointer>
#include <QThreadPool>

#include <algorithm>
#include <cmath>

using namespace core::space;

// ---------------------------------------------------------------------------------------------------------------
// The colors

namespace {
constexpr QRgb kColors[] = {0xff338ced, 0xffe76624, 0xff00a888, 0xffe24d8b, 0xffd28e05, 0xff0aac23, 0xff9887ef, 0xffeb6263};
// The endings that people know by a color of their own take it if it is free.
int usualColor(const QString& ending)
{
    static const QHash<QString, int> all = [] {
        QHash<QString, int> h;
        const char* const groups[] = {"mkv ts m2ts", "mp4 m4v mov", "iso img vob", "avi wmv mpg webm", "flac mp3 m4a wav ogg opus", "zst gz tar xz bz2", "zip rar 7z", "part !qb crdownload"};
        for (int i = 0; i < 8; ++i)
            for (const QByteArray& e : QByteArray(groups[i]).split(' ')) h.insert(QString::fromLatin1(e), i);
        return h;
    }();
    return all.value(ending, -1);
}

QColor mixed(const QColor& a, const QColor& b, double t)
{
    return QColor(qRound(a.red() + (b.red() - a.red()) * t), qRound(a.green() + (b.green() - a.green()) * t), qRound(a.blue() + (b.blue() - a.blue()) * t));
}
}  // namespace

SpaceColors::SpaceColors(const Tree& t) : m_of(t.types().size(), gray().rgb())
{
    bool used[8] = {};
    int left = 8;
    for (const quint16 type : t.typesBySize()) {
        if (!left) break;
        const QString& ending = t.types()[type].ending;
        if (ending.isEmpty() || t.types()[type].size <= 0) continue;
        int color = usualColor(ending);
        if (color < 0 || used[color]) color = int(std::find(used, used + 8, false) - used);
        used[color] = true;
        --left;
        m_of[type] = kColors[color];
    }
}

QColor SpaceColors::of(int type) const { return type >= 0 && type < int(m_of.size()) ? QColor::fromRgb(m_of[size_t(type)]) : gray(); }
QColor SpaceColors::shade(const QColor& c) { return mixed(Qt::black, c, 0.84); }

// ---------------------------------------------------------------------------------------------------------------
// The picture

Look SpaceMap::sizes(const QFont& font)
{
    QFont small = font;
    small.setPointSizeF(font.pointSizeF() - 1);
    const int high = QFontMetrics(small).height();
    Look l;
    l.top = high + 5;
    l.title = high + 2;
    l.edge = 3;
    l.titledHeight = l.title + 16;
    l.titledWidth = 46;
    return l;
}

namespace {
struct Canvas {
    QImage& image;
    qreal dpr;
    int width, height;

    Canvas(QImage& i, qreal d) : image(i), dpr(d), width(i.width()), height(i.height()) {}
    QRgb* line(int y) { return reinterpret_cast<QRgb*>(image.scanLine(y)); }
    QRect px(const QRectF& r) const   // whole pixels: neighbours share an edge
    {
        const int x = qRound(r.left() * dpr), y = qRound(r.top() * dpr);
        return QRect(QPoint(qMax(0, x), qMax(0, y)), QPoint(qMin(width, qRound(r.right() * dpr)) - 1, qMin(height, qRound(r.bottom() * dpr)) - 1));
    }
    // How much of the pixel is inside a corner rounded by r (0 to 256): dx, dy from the corner.
    static int cover(int dx, int dy, double r)
    {
        const double x = r - dx - 0.5, y = r - dy - 0.5;
        if (x <= 0 || y <= 0) return 256;
        return int(256 * std::clamp(r - std::sqrt(x * x + y * y) + 0.5, 0.0, 1.0));
    }
    static QRgb blend(QRgb under, QRgb over, int part)
    {
        const auto one = [&](int shift) { return (((under >> shift) & 0xff) * uint(256 - part) + ((over >> shift) & 0xff) * uint(part)) >> 8; };
        return 0xff000000u | one(16) << 16 | one(8) << 8 | one(0);
    }
    // shades: 256 of them, from the upper left corner to the lower right one.
    void fill(const QRect& r, const QRgb* shades, double radius)
    {
        const int w = r.width(), h = r.height();
        if (w <= 0 || h <= 0) return;
        const int stepX = (128 << 16) / w, stepY = (128 << 16) / h;
        const int corner = radius > 0 ? int(std::ceil(radius)) : 0;
        for (int y = 0; y < h; ++y) {
            QRgb* to = line(r.top() + y) + r.left();
            int t = y * stepY;
            const int dy = std::min(y, h - 1 - y);
            for (int x = 0; x < w; ++x, t += stepX) {
                const QRgb c = shades[std::min(t >> 16, 255)];
                if (dy < corner && std::min(x, w - 1 - x) < corner) to[x] = blend(to[x], c, cover(std::min(x, w - 1 - x), dy, radius));
                else to[x] = c;
            }
        }
    }
};

// Light from the upper left, as on WizTree's blocks: a soft highlight, the color itself, and darker towards the lower right.
std::array<QRgb, 256> shades(const QColor& c, double strength)
{
    std::array<QRgb, 256> out;
    for (int i = 0; i < 256; ++i) {
        const double t = i / 255.0;
        const double light = t < 0.42 ? 0.15 * (1 - t / 0.42) : 0, band = std::exp(-std::pow((t - 0.58) / 0.07, 2)) * 0.035, dark = t > 0.6 ? 0.26 * (t - 0.6) / 0.4 : 0;
        QColor s = mixed(c, Qt::white, (light + band) * strength);
        s = mixed(s, Qt::black, dark * strength);
        out[size_t(i)] = s.rgb();
    }
    return out;
}
std::array<QRgb, 256> flat(const QColor& c)
{
    std::array<QRgb, 256> out;
    out.fill(c.rgb());
    return out;
}
}  // namespace

QImage SpaceMap::draw(const Tree& t, const Map& m, const SpaceColors& colors, const QSize& size, qreal dpr, int lit, const QFont& font, const QHash<QString, QColor>& look)
{
    QImage image((QSizeF(size) * dpr).toSize(), QImage::Format_RGB32);
    if (image.isNull()) return image;
    image.fill(look.value(QStringLiteral("gap")));
    if (m.blocks.empty()) {
        image.setDevicePixelRatio(dpr);
        return image;
    }
    Canvas c(image, dpr);
    const QColor gap = look.value(QStringLiteral("gap"));
    const auto top = flat(look.value(QStringLiteral("top"))), title = flat(look.value(QStringLiteral("title"))), inside = flat(gap);
    // One table of shades for each color there is.
    QHash<QRgb, std::array<QRgb, 256>> tables;
    std::vector<const QRgb*> ofType(t.types().size());
    for (size_t i = 0; i < ofType.size(); ++i) {
        QColor color = SpaceColors::shade(colors.of(int(i)));
        if (lit >= 0 && int(i) != lit) color = mixed(color, gap, 0.8);
        if (!tables.contains(color.rgb())) tables.insert(color.rgb(), shades(color, lit >= 0 && int(i) != lit ? 0.4 : 1));
    }
    for (size_t i = 0; i < ofType.size(); ++i) {
        QColor color = SpaceColors::shade(colors.of(int(i)));
        if (lit >= 0 && int(i) != lit) color = mixed(color, gap, 0.8);
        ofType[i] = tables.constFind(color.rgb())->data();
    }
    const Look sizes = SpaceMap::sizes(font);
    const double round = 3 * dpr;
    const int line = std::max(1, qRound(dpr));
    std::vector<quint32> words;                            // the blocks with something written in them
    for (size_t i = 1; i < m.blocks.size(); ++i) {
        const Block& b = m.blocks[i];
        QRect r = c.px(b.rect());
        if (b.kind == Block::Plain) continue;
        if (b.kind == Block::Titled) {
            r.adjust(0, 0, -line, -line);
            c.fill(r, b.depth == 1 ? top.data() : title.data(), round);
            const double strip = b.depth == 1 ? sizes.top : sizes.title;
            if (b.end > i + 1) c.fill(c.px(b.rect().adjusted(sizes.edge, strip, -sizes.edge, -sizes.edge)).adjusted(-line, -line, 0, 0), inside.data(), round);
            words.push_back(quint32(i));
            continue;
        }
        if (r.width() > 2 * line) r.adjust(0, 0, -line, 0);
        if (r.height() > 2 * line) r.adjust(0, 0, 0, -line);
        if (r.width() <= 0 || r.height() <= 0) continue;
        const int least = std::min(r.width(), r.height());
        c.fill(r, ofType[b.type < ofType.size() ? b.type : 0], least >= 14 * dpr ? round : least >= 6 * dpr ? 1.6 * dpr : 0);
        if (b.w >= 52 && b.h >= 26) words.push_back(quint32(i));
    }
    image.setDevicePixelRatio(dpr);

    QPainter p(&image);
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont small = font, bold = font, number = font;
    small.setPointSizeF(font.pointSizeF() - 1);
    bold.setPointSizeF(font.pointSizeF() - 1);
    bold.setWeight(QFont::DemiBold);
    number.setPointSizeF(font.pointSizeF() - 1.5);
    const QFontMetricsF fs(small, &image), fb(bold, &image), fn(number, &image);
    const QColor text = look.value(QStringLiteral("text")), muted = look.value(QStringLiteral("muted"));
    for (const quint32 i : words) {
        const Block& b = m.blocks[i];
        const QString bytes = core::fmt::size(t.at(b.node).size);
        if (b.kind != Block::Titled) {
            if (b.kind != Block::File) continue;
            const double w = fn.horizontalAdvance(bytes);
            if (w + 10 > b.w || fn.height() + 6 > b.h) continue;
            p.setFont(number);
            p.setPen(lit >= 0 && b.type != lit ? QColor(255, 255, 255, 90) : QColor(255, 255, 255, 235));
            p.drawText(QPointF(b.x + 6, b.y + 4 + fn.ascent()), bytes);
            continue;
        }
        const bool first = b.depth == 1;
        const QFontMetricsF& fm = first ? fb : fs;
        const double strip = first ? sizes.top : sizes.title, room = b.w - 10, base = b.y + (strip - fm.height()) / 2 + fm.ascent();
        QString name = t.name(b.node);
        for (QChar& ch : name)
            if (ch < QLatin1Char(' ')) ch = QLatin1Char(' ');
        static const QRegularExpression trash(QStringLiteral("^\\.Trash-\\d+$")), year(QStringLiteral(" \\(\\d{4}\\)$"));
        if (trash.match(name).hasMatch()) name = QStringLiteral("Trash");
        if (fm.horizontalAdvance(name) > room) name.remove(year);   // "The Kid" says more than "The Kid (…"
        const double w = fm.horizontalAdvance(name), wb = fs.horizontalAdvance(bytes);
        p.setFont(first ? bold : small);
        p.setPen(text);
        p.drawText(QPointF(b.x + 5, base), w <= room ? name : fm.elidedText(name, Qt::ElideRight, room));
        if (w + 7 + wb > room) continue;
        p.setFont(small);
        p.setPen(muted);
        p.drawText(QPointF(b.x + 5 + w + 7, base), bytes);
    }
    return image;
}

// ---------------------------------------------------------------------------------------------------------------
// The widget

SpaceMap::SpaceMap(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(60);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAccessibleName(QStringLiteral("Tree Map"));
}

SpaceMap::~SpaceMap()
{
    if (m_stop) *m_stop = true;
}

QHash<QString, QColor> SpaceMap::look() const
{
    const themes::Theme* t = themes::now();
    const QPalette pal = palette();
    const auto c = [&](const char* key, QPalette::ColorRole role) { return t && !t->c(QLatin1String(key)).isEmpty() ? QColor(t->c(QLatin1String(key))) : pal.color(role); };
    const QColor card = c("card", QPalette::Base), text = c("text", QPalette::Text), bg = c("bg", QPalette::Window);
    const bool dark = card.lightness() < 128;
    return {{QStringLiteral("gap"), dark ? mixed(bg, Qt::black, 0.12) : mixed(card, text, 0.30)},
            {QStringLiteral("top"), mixed(card, text, dark ? 0.075 : 0.10)},
            {QStringLiteral("title"), mixed(card, text, dark ? 0.045 : 0.045)},
            {QStringLiteral("text"), text},
            {QStringLiteral("muted"), c("muted", QPalette::PlaceholderText)}};
}

void SpaceMap::setTree(const TreePtr& t, const SpaceColors& colors, quint32 root)
{
    if (m_stop) *m_stop = true;
    m_tree = t;
    m_colors = colors;
    m_root = t && root < t->size() ? root : 0;
    m_chosen = kNone;
    if (!t) {
        m_map = {};
        m_image = {};
    }
    setHover(-1);
    again();
}

void SpaceMap::setRoot(quint32 folder)
{
    if (!m_tree || folder == m_root || folder >= m_tree->size() || !m_tree->at(folder).isFolder()) return;
    m_root = folder;
    setHover(-1);
    again();
}

void SpaceMap::setChosen(quint32 node)
{
    if (node == m_chosen) return;
    m_chosen = node;
    update();
}

void SpaceMap::setLit(int type)
{
    if (type == m_lit) return;
    m_lit = type;
    again();
}

void SpaceMap::applyLook() { again(); }

void SpaceMap::again()
{
    ++m_wanted;
    update();
    if (!m_drawing) start();
}

// One picture at a time: the last one that was wanted meanwhile comes next, so that a dragged edge is followed closely.
void SpaceMap::start()
{
    if (!m_tree || !isVisible() || width() < 2 || height() < 2 || m_shown == m_wanted) return;
    m_drawing = true;
    m_stop = std::make_shared<std::atomic_bool>(false);
    const qreal dpr = devicePixelRatioF();
    QThreadPool::globalInstance()->start([self = QPointer<SpaceMap>(this), tree = m_tree, colors = m_colors, root = m_root, size = size(), dpr, lit = m_lit, font = font(), look = look(),
                                          stop = m_stop, number = m_wanted] {
        Map m = layOut(*tree, root, QRectF(QPointF(0, 0), QSizeF(size)), sizes(font), stop.get());
        QImage image = *stop ? QImage() : draw(*tree, m, colors, size, dpr, lit, font, look);
        QMetaObject::invokeMethod(qApp, [self, m = std::move(m), image, stop, number, tree] {
            if (!self) return;
            self->m_drawing = false;
            if (!*stop && !image.isNull()) {
                self->m_shown = number;
                self->m_map = m;
                self->m_image = image;
                self->m_hover = -1;
                if (self->underMouse()) self->setHover(self->m_map.at(self->mapFromGlobal(QCursor::pos()).x(), self->mapFromGlobal(QCursor::pos()).y()));
                self->update();
                emit self->drawn();
            }
            self->start();
        }, Qt::QueuedConnection);
    });
}

int SpaceMap::shownBlock(quint32 node) const
{
    if (!m_tree || node == kNone || node >= m_tree->size() || m_map.blocks.empty()) return -1;
    for (quint32 n = node;; n = m_tree->at(n).parent) {
        if (n == m_map.root) return n == node ? 0 : -1;    // (too small to be seen: only its folder can be framed)
        if (const int b = m_map.of(n); b >= 0) return b;
        if (!n) return -1;
    }
}

void SpaceMap::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    if (m_image.isNull() || !m_tree) {
        p.fillRect(rect(), look().value(QStringLiteral("gap")));
        return;
    }
    const QSizeF had = QSizeF(m_image.size()) / m_image.devicePixelRatio();
    const bool same = (m_image.size() - (QSizeF(size()) * devicePixelRatioF()).toSize()).isNull();
    if (same) p.drawImage(QPointF(0, 0), m_image);
    else p.drawImage(QRectF(rect()), m_image, QRectF(QPointF(0, 0), QSizeF(m_image.size())));
    if (m_map.root != m_root) return;                      // the picture of another folder, for a moment
    if (m_map.blocks.size() < 2 && !isDrawing()) {
        p.setPen(look().value(QStringLiteral("muted")));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Nothing in here takes up space."));
        return;
    }
    p.scale(width() / had.width(), height() / had.height());
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(Qt::NoBrush);
    const bool light = look().value(QStringLiteral("text")).lightness() < 128;   // white on a light page wouldn't be seen
    const auto frame = [&](int block, const QColor& c, double w) {
        const Block* b = this->block(block);
        if (!b) return;
        QRectF r = b->rect().adjusted(0, 0, -1, -1).adjusted(w / 2, w / 2, -w / 2, -w / 2);
        if (r.width() < 6 || r.height() < 6) r = b->rect().adjusted(-1.5, -1.5, 0.5, 0.5);   // a tiny one: around it
        r = r.intersected(QRectF(QPointF(w / 2, w / 2), had - QSizeF(w, w)));
        p.setPen(QPen(light ? QColor(255, 255, 255, 200) : QColor(0, 0, 0, 110), w + 2));
        p.drawRoundedRect(r, 3, 3);
        p.setPen(QPen(c, w));
        p.drawRoundedRect(r, 3, 3);
    };
    const int chosen = shownBlock(m_chosen);
    if (chosen > 0) frame(chosen, light ? QColor(0x11, 0x18, 0x27) : QColor(Qt::white), 2.4);
    if (m_hover > 0 && m_hover != chosen) frame(m_hover, light ? QColor(0x1e, 0x3a, 0x6e) : QColor(0xd6, 0xe6, 0xff), 1.8);
}

void SpaceMap::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    again();
}

bool SpaceMap::event(QEvent* e)
{
    if (e->type() == QEvent::Show || e->type() == QEvent::DevicePixelRatioChange) again();
    return QWidget::event(e);
}

void SpaceMap::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::PaletteChange) again();
}

void SpaceMap::setHover(int block)
{
    if (block == m_hover) return;
    m_hover = block;
    update();
    emit hoverChanged();
}

quint32 SpaceMap::nodeAt(const QPointF& pos) const
{
    const Block* b = m_map.root == m_root ? block(m_map.at(pos.x(), pos.y())) : nullptr;
    return b ? b->node : kNone;
}

void SpaceMap::mouseMoveEvent(QMouseEvent* e) { setHover(m_map.root == m_root ? m_map.at(e->position().x(), e->position().y()) : -1); }
void SpaceMap::leaveEvent(QEvent*) { setHover(-1); }

void SpaceMap::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) return;
    if (const quint32 n = nodeAt(e->position()); n != kNone) emit clicked(n);
}

// Into the folder whose strip it is; on a file into the folder around it.
void SpaceMap::mouseDoubleClickEvent(QMouseEvent* e)
{
    const quint32 n = nodeAt(e->position());
    if (e->button() != Qt::LeftButton || n == kNone) return;
    const quint32 folder = m_tree->at(n).isFolder() ? n : m_tree->at(n).parent;
    if (folder != m_root) emit into(folder);
}

void SpaceMap::contextMenuEvent(QContextMenuEvent* e)
{
    quint32 n = m_chosen;
    QPoint at = e->globalPos();
    if (e->reason() == QContextMenuEvent::Keyboard) {
        if (const Block* b = block(shownBlock(n)); b && b->node == n) at = mapToGlobal(b->rect().center().toPoint());
    } else {
        n = nodeAt(e->pos());
        if (n != kNone) emit clicked(n);
    }
    if (n != kNone) emit menuWanted(n, at);
}

// To the nearest block that way: among its neighbours in the same folder first, then anywhere.
void SpaceMap::go(int dx, int dy)
{
    if (m_map.blocks.size() < 2 || m_map.root != m_root) return;
    int from = shownBlock(m_chosen);
    if (from <= 0) {
        emit clicked(m_map.blocks[1].node);
        return;
    }
    const QPointF c = m_map.blocks[size_t(from)].rect().center();
    const quint32 parent = m_tree->at(m_map.blocks[size_t(from)].node).parent;
    int best = -1;
    double least = 1e300;
    for (const bool near : {true, false}) {
        for (size_t i = 1; i < m_map.blocks.size(); ++i) {
            const Block& b = m_map.blocks[i];
            if (int(i) == from || b.kind == Block::Small || b.kind == Block::Plain) continue;
            if (near != (m_tree->at(b.node).parent == parent)) continue;
            if (!near && (b.kind != m_map.blocks[size_t(from)].kind)) continue;
            const QRectF r = b.rect(), me = m_map.blocks[size_t(from)].rect();
            const double ahead = dx > 0 ? r.left() - me.right() : dx < 0 ? me.left() - r.right() : dy > 0 ? r.top() - me.bottom() : me.top() - r.bottom();
            if (ahead < -1) continue;
            const double side = dx ? std::max({0.0, r.top() - c.y(), c.y() - r.bottom()}) : std::max({0.0, r.left() - c.x(), c.x() - r.right()});
            const double far = ahead + 3 * side;
            if (far < least) {
                least = far;
                best = int(i);
            }
        }
        if (best >= 0) break;
    }
    if (best >= 0) emit clicked(m_map.blocks[size_t(best)].node);
}

void SpaceMap::keyPressEvent(QKeyEvent* e)
{
    switch (e->key()) {
    case Qt::Key_Left: go(-1, 0); break;
    case Qt::Key_Right: go(1, 0); break;
    case Qt::Key_Up: go(0, -1); break;
    case Qt::Key_Down: go(0, 1); break;
    case Qt::Key_Backspace: emit up(); break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (m_tree && m_chosen != kNone && m_chosen < m_tree->size() && m_tree->at(m_chosen).isFolder() && m_chosen != m_root) emit into(m_chosen);
        break;
    default: QWidget::keyPressEvent(e);
    }
}
