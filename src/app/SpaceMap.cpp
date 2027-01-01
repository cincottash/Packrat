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
#include <array>
#include <cmath>

using namespace core::space;

// ---------------------------------------------------------------------------------------------------------------
// The colors

namespace {
constexpr QRgb kColors[] = {0xff1c96ff, 0xfff07818, 0xff14c6a6, 0xffe63ad2, 0xffd6ca00, 0xff22b234, 0xffa044f0, 0xfff82828};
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
    void fill(const QRect& r, QRgb color)
    {
        for (int y = r.top(); y <= r.bottom(); ++y) std::fill_n(line(y) + r.left(), std::max(0, r.width()), color);
    }
};

// The cushions of a tree map (van Wijk and van de Wetering, 1999): every folder is an arch over its blocks and every block
// an arch of its own on top of that, and light from the upper right shades their sum. So a folder's blocks belong together
// at a glance, without a line between them.
struct Cushion {
    double xx = 0, x = 0, yy = 0, y = 0;                   // the surface: xx*px*px + x*px, and the same downwards

    void arch(const QRect& r, double height)
    {
        if (r.width() <= 0 || r.height() <= 0) return;
        const double across = 4 * height / r.width(), down = 4 * height / r.height();
        x += across * (2 * r.left() + r.width());
        xx -= across;
        y += down * (2 * r.top() + r.height());
        yy -= down;
    }
};
constexpr double kBlock = 0.30, kFolder = 0.12, kFlatter = 0.8;   // the height of a block's arch, of a folder's, and of each folder inside it
constexpr double kLight[] = {0.2702, -0.7105, 0.6505}, kDark = 0.28;

void cushion(Canvas& to, const QRect& r, const Cushion& c, const QColor& color, double strength)
{
    const double red = color.red(), green = color.green(), blue = color.blue();
    for (int y = r.top(); y <= r.bottom(); ++y) {
        QRgb* line = to.line(y);
        const double ny = -(2 * c.yy * (y + 0.5) + c.y), ly = ny * kLight[1] + kLight[2], yy = ny * ny + 1;
        double nx = -(2 * c.xx * (r.left() + 0.5) + c.x);
        for (int x = r.left(); x <= r.right(); ++x, nx -= 2 * c.xx) {
            const double lit = (nx * kLight[0] + ly) / std::sqrt(nx * nx + yy), light = std::min(1.0, (lit + std::sqrt(lit * lit + 0.02)) / 2);   // (no edge where the light ends)
            const double s = 1 - strength * (1 - (kDark + (1 - kDark) * light));
            line[x] = qRgb(int(red * s), int(green * s), int(blue * s));
        }
    }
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
    const QRgb frame = look.value(QStringLiteral("frame")).rgb();
    const Look sizes = SpaceMap::sizes(font);
    const int line = std::max(1, qRound(dpr));
    std::vector<QColor> ofType(t.types().size());
    for (size_t i = 0; i < ofType.size(); ++i) {
        ofType[i] = colors.of(int(i));
        if (lit >= 0 && int(i) != lit) ofType[i] = mixed(ofType[i], gap, 0.8);
    }
    std::vector<quint32> words;                            // the blocks with something written in them
    std::array<Cushion, 256> under;                        // the arches around the blocks of a depth
    const auto high = [](int depth) { return kFolder * std::pow(kFlatter, std::min(depth, 12)); };
    std::array<int, 256> arches{};                         // how many those are
    under[1].arch(c.px(m.blocks[0].rect()), high(0));
    arches[1] = 1;
    for (size_t i = 1; i < m.blocks.size(); ++i) {
        const Block& b = m.blocks[i];
        QRect r = c.px(b.rect());
        const int inner = std::min(b.depth + 1, 255);
        if (b.kind == Block::Plain) {
            under[size_t(inner)] = under[b.depth];
            under[size_t(inner)].arch(r, high(arches[b.depth]));
            arches[size_t(inner)] = arches[b.depth] + 1;
            continue;
        }
        if (b.kind == Block::Titled) {                     // a frame: the light begins anew in it
            r.adjust(0, 0, -line, -line);
            c.fill(r, frame);
            under[size_t(inner)] = {};
            under[size_t(inner)].arch(c.px(b.rect().adjusted(sizes.edge, b.depth == 1 ? sizes.top : sizes.title, -sizes.edge, -sizes.edge)), high(0));
            arches[size_t(inner)] = 1;
            words.push_back(quint32(i));
            continue;
        }
        if (r.width() <= 0 || r.height() <= 0) continue;
        Cushion own = under[b.depth];
        own.arch(r, kBlock);
        const int type = b.type < ofType.size() ? b.type : 0;
        cushion(c, r, own, ofType[size_t(type)], lit >= 0 && type != lit ? 0.45 : 1);
        if (b.w >= 40 && b.h >= 20) words.push_back(quint32(i));
    }
    image.setDevicePixelRatio(dpr);

    QPainter p(&image);
    p.setRenderHint(QPainter::TextAntialiasing);
    QFont small = font;
    small.setPointSizeF(font.pointSizeF() - 1);
    const QFontMetricsF fm(small, &image);
    const QColor text = look.value(QStringLiteral("text"));
    p.setFont(small);
    for (const quint32 i : words) {
        const Block& b = m.blocks[i];
        const bool folder = b.kind == Block::Titled;
        if (!folder && b.kind != Block::File) continue;
        const QString bytes = QStringLiteral("(%1)").arg(core::fmt::size(t.at(b.node).size));
        const double strip = b.depth == 1 ? sizes.top : sizes.title, room = b.w - 10, space = fm.horizontalAdvance(QLatin1Char(' ')), wb = fm.horizontalAdvance(bytes);
        if (!folder && fm.height() + 6 > b.h) continue;
        QString name = t.name(b.node);
        for (QChar& ch : name)
            if (ch < QLatin1Char(' ')) ch = QLatin1Char(' ');
        static const QRegularExpression trash(QStringLiteral("^\\.Trash-\\d+$")), year(QStringLiteral(" \\(\\d{4}\\)$"));
        if (trash.match(name).hasMatch()) name = QStringLiteral("Trash");
        if (folder && fm.horizontalAdvance(name) + space + wb > room) name.remove(year);   // "The Kid" says more than "The Kid (…"
        // The size stays as long as there's room for a bit of the name beside it: "Movi… (1.2 TB)".
        const double w = fm.horizontalAdvance(name), forName = room - space - wb;
        QString words;
        if (w <= forName) words = name + QLatin1Char(' ') + bytes;
        else if (forName >= (folder ? 34 : 60)) words = fm.elidedText(name, Qt::ElideRight, forName) + QLatin1Char(' ') + bytes;
        else if (folder) words = fm.elidedText(name, Qt::ElideRight, room);
        else if (wb <= room) words = bytes.mid(1, bytes.size() - 2);
        else continue;
        const QPointF at(b.x + 5, folder ? b.y + (strip - fm.height()) / 2 + fm.ascent() : b.y + 3 + fm.ascent());
        if (folder) {
            p.setPen(text);
        } else {
            const bool dim = lit >= 0 && b.type != lit;
            p.setPen(QColor(0, 0, 0, dim ? 40 : 150));     // (a yellow block is as light as the letters)
            p.drawText(at + QPointF(0.8, 0.8), words);
            p.setPen(QColor(255, 255, 255, dim ? 90 : 245));
        }
        p.drawText(at, words);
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
            {QStringLiteral("frame"), mixed(card, text, dark ? 0.11 : 0.08)},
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
