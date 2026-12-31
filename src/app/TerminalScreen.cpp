#include "TerminalScreen.h"

#include <QFontMetrics>
#include <QFontMetricsF>
#include <QPainter>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace {
constexpr int kScrollbackLines = 5000;
constexpr int kPad = 4;
constexpr double kReadable = 4.5;   // the least contrast of a text on its background (WCAG AA)

// A cell past the end of a line: the theme's colors. An all-zero cell would be black on black.
VTermScreenCell emptyCell()
{
    VTermScreenCell c{};
    c.width = 1;
    c.fg.type = VTERM_COLOR_RGB | VTERM_COLOR_DEFAULT_FG;
    c.bg.type = VTERM_COLOR_RGB | VTERM_COLOR_DEFAULT_BG;
    return c;
}

bool isBlank(const VTermScreenCell& c) { return c.chars[0] == 0 || c.chars[0] == ' '; }
bool sameLetter(const VTermScreenCell& a, const VTermScreenCell& b) { return isBlank(a) ? isBlank(b) : a.chars[0] == b.chars[0]; }
}

TerminalScreen::TerminalScreen()
{
    m_vt = vterm_new(m_rows, m_cols);
    vterm_set_utf8(m_vt, 1);
    vterm_output_set_callback(m_vt, &TerminalScreen::onOutput, this);
    m_screen = vterm_obtain_screen(m_vt);
    static VTermScreenCallbacks cb = [] {
        VTermScreenCallbacks c{};
        c.damage = &TerminalScreen::onDamage;
        c.movecursor = &TerminalScreen::onMoveCursor;
        c.settermprop = &TerminalScreen::onSetTermProp;
        c.bell = &TerminalScreen::onBell;
        c.sb_pushline = &TerminalScreen::onPushLine;
        c.sb_popline = &TerminalScreen::onPopLine;
        return c;
    }();
    vterm_screen_set_callbacks(m_screen, &cb, this);
    vterm_screen_set_damage_merge(m_screen, VTERM_DAMAGE_SCROLL);
    vterm_screen_enable_altscreen(m_screen, 1);
    vterm_screen_reset(m_screen, 1);
}

TerminalScreen::~TerminalScreen()
{
    if (m_vt) vterm_free(m_vt);
}

void TerminalScreen::setFont(const QFont& f, bool exact)
{
    m_font = f;
    m_own.clear();
    if (exact) {
        const QFontMetricsF fm(m_font);
        m_cw = qMax(1.0, fm.horizontalAdvance(QLatin1Char('M')));
        m_ch = qMax(1.0, fm.height());
        m_ascent = fm.ascent();
    } else {
        const QFontMetrics fm(m_font);
        m_cw = qMax(1, fm.horizontalAdvance(QLatin1Char('M')));
        m_ch = qMax(1, fm.height());
        m_ascent = fm.ascent();
    }
    update();
}

void TerminalScreen::setColors(const QColor& text, const QColor& background, const QColor& selection)
{
    m_fg = text;
    m_bg = background;
    m_sel = selection;
    VTermColor fg, bg;
    vterm_color_rgb(&fg, uint8_t(text.red()), uint8_t(text.green()), uint8_t(text.blue()));
    vterm_color_rgb(&bg, uint8_t(background.red()), uint8_t(background.green()), uint8_t(background.blue()));
    vterm_screen_set_default_colors(m_screen, &fg, &bg);
    // The 16 named colors: libvterm's own blue can't be read on a dark background, nor its yellow on a light one.
    static const uint32_t kDark[16] = {0x3B4048, 0xF1605D, 0x3FCF8E, 0xE5C07B, 0x5AA2F7, 0xD27FE0, 0x3FC1D9, 0xD0D4DA,
                                       0x858B98, 0xFF8A80, 0x5EE0A0, 0xF5DC7A, 0x8ABEFF, 0xE6A3F0, 0x6FDDEB, 0xFFFFFF};
    static const uint32_t kLight[16] = {0x24292F, 0xB3261E, 0x1A7F37, 0x855B00, 0x0A56B3, 0x7A3FC4, 0x14717A, 0x57606A,
                                        0x6E7781, 0xC62828, 0x176E30, 0x7A5200, 0x0B62CC, 0x8A4FD6, 0x0F6A74, 0x111418};
    VTermState* state = vterm_obtain_state(m_vt);
    for (int i = 0; i < 16; ++i) {
        const uint32_t c = background.lightnessF() < 0.5 ? kDark[i] : kLight[i];
        VTermColor v;
        vterm_color_rgb(&v, uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c));
        vterm_state_set_palette_color(state, i, &v);
    }
    update();
}

int TerminalScreen::columnsIn(const QSizeF& size) const
{
    return qMax(20, int((size.width() - 2 * kPad) / m_cw));
}

bool TerminalScreen::fitInto(const QSizeF& size)
{
    const int cols = columnsIn(size);
    // A phone held sideways has room for three lines above its keyboard: with more, the prompt would be cut off.
    const int rows = qMax(2, int((size.height() - 2 * kPad) / m_ch));
    if (cols == m_cols && rows == m_rows) return false;
    if (cols < m_cols && !m_altScreen) keepLongLines(cols);
    m_cols = cols;
    m_rows = rows;
    vterm_set_size(m_vt, rows, cols);
    vterm_screen_flush_damage(m_screen);
    forgetChanged();
    update();
    return true;
}

void TerminalScreen::keepLongLines(int columns)
{
    for (int row = 0; row < m_rows; ++row) {
        if (const auto it = m_cut.find(row); it != m_cut.end()) {
            it->at = qMin(it->at, columns);
            continue;
        }
        if (row == m_cursor.row) continue;               // the shell writes its own line again
        Cut c;
        c.at = columns;
        int used = 0;
        bool before = false;
        for (int col = 0; col < m_cols; ++col) {
            c.whole << cellAt(row, col);
            if (isBlank(c.whole.last())) continue;
            used = col + 1;
            before = before || col < columns;
        }
        if (used <= columns || !before) continue;        // (nothing left to know the line by)
        c.whole.resize(used);
        m_cut.insert(row, c);
    }
}

bool TerminalScreen::stillThere(int row, const Cut& c) const
{
    if (row < 0 || row >= m_rows) return false;
    for (int col = 0; col < m_cols; ++col) {
        VTermScreenCell now = emptyCell();
        vterm_screen_get_cell(m_screen, VTermPos{row, col}, &now);
        if (!sameLetter(now, col < c.at && col < c.whole.size() ? c.whole.at(col) : emptyCell())) return false;
    }
    return true;
}

void TerminalScreen::forgetChanged()
{
    if (m_altScreen) return;                             // (the lines are under a full-screen program: looked at after it)
    m_cut.removeIf([this](const QHash<int, Cut>::iterator& it) { return !stillThere(it.key(), it.value()); });
}

void TerminalScreen::moveLines(int by)
{
    if (hasSelection()) {                                // what is chosen goes with them
        m_selA.ry() += by;
        m_selB.ry() += by;
    }
    if (m_cut.isEmpty()) return;
    QHash<int, Cut> moved;
    for (auto it = m_cut.cbegin(); it != m_cut.cend(); ++it)
        if (it.key() + by >= 0) moved.insert(it.key() + by, it.value());
    m_cut = moved;
}

void TerminalScreen::feed(const QByteArray& data)
{
    vterm_input_write(m_vt, data.constData(), size_t(data.size()));
    vterm_screen_flush_damage(m_screen);
    if (!m_cut.isEmpty()) forgetChanged();
}

void TerminalScreen::paste(const QString& text)
{
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    t.replace(QLatin1Char('\n'), QLatin1Char('\r'));
    vterm_keyboard_start_paste(m_vt);
    for (const uint c : t.toUcs4()) vterm_keyboard_unichar(m_vt, c, VTERM_MOD_NONE);
    vterm_keyboard_end_paste(m_vt);
}

// ---------------------------------------------------------------------------------------------------------------
// libvterm's callbacks

int TerminalScreen::onDamage(VTermRect, void* user)
{
    static_cast<TerminalScreen*>(user)->update();
    return 1;
}

int TerminalScreen::onMoveCursor(VTermPos pos, VTermPos, int visible, void* user)
{
    auto* t = static_cast<TerminalScreen*>(user);
    t->m_cursor = pos;
    t->m_cursorVisible = visible;
    t->update();
    return 1;
}

int TerminalScreen::onSetTermProp(VTermProp prop, VTermValue* val, void* user)
{
    auto* t = static_cast<TerminalScreen*>(user);
    if (prop == VTERM_PROP_TITLE && val->string.str && t->titleChanged) t->titleChanged(QString::fromUtf8(val->string.str, int(val->string.len)));
    if (prop == VTERM_PROP_CURSORVISIBLE) t->m_cursorVisible = val->boolean;
    if (prop == VTERM_PROP_ALTSCREEN) t->m_altScreen = val->boolean;
    return 1;
}

int TerminalScreen::onBell(void* user)
{
    auto* t = static_cast<TerminalScreen*>(user);
    if (t->bell) t->bell();
    return 1;
}

int TerminalScreen::onPushLine(int cols, const VTermScreenCell* cells, void* user)
{
    auto* t = static_cast<TerminalScreen*>(user);
    QVector<VTermScreenCell> line(cells, cells + cols);
    if (const auto cut = t->m_cut.constFind(0); cut != t->m_cut.cend()) {
        bool same = true;
        for (int i = 0; same && i < cols; ++i) same = sameLetter(line.at(i), i < cut->at && i < cut->whole.size() ? cut->whole.at(i) : emptyCell());
        if (same || std::equal(line.cbegin(), line.cbegin() + qMin(line.size(), cut->whole.size()), cut->whole.cbegin(), sameLetter)) line = cut->whole;
    }
    t->moveLines(-1);
    t->m_scrollback.append(line);
    while (t->m_scrollback.size() > kScrollbackLines) t->m_scrollback.removeFirst();
    if (t->m_scroll > 0) t->m_scroll = qMin(t->m_scroll + 1, int(t->m_scrollback.size()));   // what's shown stays put
    return 1;
}

int TerminalScreen::onPopLine(int cols, VTermScreenCell* cells, void* user)
{
    auto* t = static_cast<TerminalScreen*>(user);
    if (t->m_scrollback.isEmpty()) return 0;
    const QVector<VTermScreenCell> line = t->m_scrollback.takeLast();
    for (int i = 0; i < cols; ++i) {
        cells[i] = i < line.size() ? line.at(i) : emptyCell();
    }
    t->m_scroll = qMin(t->m_scroll, int(t->m_scrollback.size()));
    t->moveLines(1);
    if (std::any_of(line.cbegin() + qMin(line.size(), qsizetype(cols)), line.cend(), [](const VTermScreenCell& c) { return !isBlank(c); }) &&
        std::any_of(line.cbegin(), line.cbegin() + qMin(line.size(), qsizetype(cols)), [](const VTermScreenCell& c) { return !isBlank(c); }))
        t->m_cut.insert(0, Cut{line, cols});
    return 1;
}

void TerminalScreen::onOutput(const char* s, size_t len, void* user)
{
    auto* t = static_cast<TerminalScreen*>(user);
    if (t->send) t->send(QByteArray(s, qsizetype(len)));
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

VTermScreenCell TerminalScreen::cellAt(int line, int col) const
{
    VTermScreenCell c = emptyCell();
    if (line < 0) {
        const int i = int(m_scrollback.size()) + line;
        if (i >= 0 && i < m_scrollback.size() && col < m_scrollback.at(i).size()) c = m_scrollback.at(i).at(col);
        return c;
    }
    if (!m_cut.isEmpty() && !m_altScreen)
        if (const auto it = m_cut.constFind(line); it != m_cut.cend() && col >= it->at && col < it->whole.size()) return it->whole.at(col);
    vterm_screen_get_cell(m_screen, VTermPos{line, col}, &c);
    return c;
}

int TerminalScreen::lengthOf(int line) const
{
    if (m_altScreen) return m_cols;
    const QVector<VTermScreenCell>* cells = nullptr;
    if (line < 0) {
        const qsizetype i = m_scrollback.size() + line;
        if (i >= 0) cells = &m_scrollback.at(i);
    } else if (const auto it = m_cut.constFind(line); it != m_cut.cend()) {
        cells = &it->whole;
    }
    int n = cells ? int(cells->size()) : 0;
    while (n > m_cols && isBlank(cells->at(n - 1))) --n;
    return qMax(n, m_cols);
}

int TerminalScreen::widest() const
{
    int most = m_cols;
    for (int row = 0; row < m_rows; ++row) most = qMax(most, lengthOf(row - m_scroll));
    return most;
}

void TerminalScreen::setSide(int column)
{
    const int to = qBound(0, column, widest() - m_cols);
    if (to == m_side) return;
    m_side = to;
    update();
}

QColor TerminalScreen::color(const VTermColor& c, bool fg) const
{
    if (fg && VTERM_COLOR_IS_DEFAULT_FG(&c)) return m_fg;
    if (!fg && VTERM_COLOR_IS_DEFAULT_BG(&c)) return m_bg;
    VTermColor rgb = c;
    vterm_screen_convert_color_to_rgb(m_screen, &rgb);
    return QColor(rgb.rgb.red, rgb.rgb.green, rgb.rgb.blue);
}

double TerminalScreen::contrast(const QColor& a, const QColor& b)
{
    const auto light = [](const QColor& c) {
        const auto part = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
        return 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF());
    };
    const double x = light(a), y = light(b);
    return (qMax(x, y) + 0.05) / (qMin(x, y) + 0.05);
}

// The named colors can be read on the theme's background, not on each other: nano's title is white on blue, and a light
// theme's white is a dark gray.
QColor TerminalScreen::readable(const QColor& text, const QColor& on)
{
    if (text == on || contrast(text, on) >= kReadable) return text;   // the same color: hidden on purpose
    const QColor end = contrast(Qt::white, on) >= contrast(Qt::black, on) ? QColor(Qt::white) : QColor(Qt::black);
    for (double k = 0.2; k < 0.9; k += 0.2) {
        const QColor c = QColor::fromRgbF(float(text.redF() + (end.redF() - text.redF()) * k), float(text.greenF() + (end.greenF() - text.greenF()) * k),
                                          float(text.blueF() + (end.blueF() - text.blueF()) * k));
        if (contrast(c, on) >= kReadable) return c;
    }
    return end;
}

bool TerminalScreen::ownLetter(char32_t c) const
{
    if (c == 0 || (c >= 0x20 && c < 0x7F)) return true;
    const auto known = m_own.constFind(c);
    if (known != m_own.cend()) return *known;
    const QFontMetricsF fm(m_font);
    const bool own = fm.inFontUcs4(c) && qAbs(fm.horizontalAdvance(QString::fromUcs4(&c, 1)) - fm.horizontalAdvance(QLatin1Char('M'))) < 0.01;
    m_own.insert(c, own);
    return own;
}

bool TerminalScreen::selected(int line, int col) const
{
    if (m_selA.x() < 0) return false;
    QPoint a = m_selA, b = m_selB;
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) std::swap(a, b);
    if (line < a.y() || line > b.y()) return false;
    if (line == a.y() && col < a.x()) return false;
    if (line == b.y() && col > b.x()) return false;
    return true;
}

void TerminalScreen::paint(QPainter& p, const QRectF& area, bool focused) const
{
    p.fillRect(area, m_bg);
    QFont bold = m_font;
    bold.setBold(true);
    for (int row = 0; row < m_rows; ++row) {
        const int line = row - m_scroll;   // < 0: scrollback
        const qreal y = kPad + row * m_ch;
        int col = m_side;
        const int end = m_side + m_cols;
        while (col < end) {
            // A run of cells with the same look is drawn as one piece of text.
            const VTermScreenCell first = cellAt(line, col);
            const bool sel = selected(line, col);
            QColor fg = color(first.fg, true), bg = color(first.bg, false);
            if (first.attrs.reverse) std::swap(fg, bg);
            if (sel) {   // as it is seen: the color laid over the ground, so the letters are made readable on that
                const double a = m_sel.alphaF();
                bg = QColor::fromRgbF(float(m_sel.redF() * a + bg.redF() * (1 - a)), float(m_sel.greenF() * a + bg.greenF() * (1 - a)), float(m_sel.blueF() * a + bg.blueF() * (1 - a)));
            }
            QString text;
            const int start = col;
            // Letters of another font (Japanese, emoji, symbols) are wider or narrower than a column: each of them is a piece of its
            // own at its column, and so is what comes after it.
            struct Piece {
                int col, wide;
                QString text;
                bool own;
            };
            QList<Piece> pieces;
            while (col < end) {
                const VTermScreenCell c = cellAt(line, col);
                if (c.attrs.bold != first.attrs.bold || c.attrs.underline != first.attrs.underline || c.attrs.reverse != first.attrs.reverse ||
                    c.attrs.italic != first.attrs.italic || selected(line, col) != sel || !vterm_color_is_equal(&c.fg, &first.fg) ||
                    !vterm_color_is_equal(&c.bg, &first.bg))
                    break;
                QString cell;
                if (c.chars[0] == 0) cell = QLatin1Char(' ');
                else
                    for (int k = 0; k < VTERM_MAX_CHARS_PER_CELL && c.chars[k]; ++k) cell += QString::fromUcs4(reinterpret_cast<const char32_t*>(&c.chars[k]), 1);
                const int wide = qMax(1, int(c.width));
                const bool own = wide > 1 || (c.chars[0] >= 0x2591 && c.chars[0] <= 0x2593) || !ownLetter(c.chars[0]);
                if (own || pieces.isEmpty() || pieces.last().own) pieces << Piece{col, wide, cell, own};
                else pieces.last().text += cell;
                text += cell;
                col += wide;
            }
            const QRectF r(kPad + (start - m_side) * m_cw, y, (col - start) * m_cw, m_ch);
            if (bg != m_bg) p.fillRect(r, bg);
            if (text.trimmed().isEmpty() && !first.attrs.underline) continue;   // nothing to draw but the background
            QFont f = first.attrs.bold ? bold : m_font;
            f.setItalic(first.attrs.italic);
            f.setUnderline(first.attrs.underline);
            p.setFont(f);
            // Lines, blocks and the arrows of a prompt are pictures: they keep the color they were given.
            const bool words = std::any_of(text.cbegin(), text.cend(), [](QChar c) {
                return !c.isSpace() && !(c.unicode() >= 0x2500 && c.unicode() <= 0x259F) && !(c.unicode() >= 0xE0A0 && c.unicode() <= 0xE0D7);
            });
            p.setPen(words ? readable(fg, bg) : fg);
            for (const Piece& one : std::as_const(pieces)) {
                const QRectF at(kPad + (one.col - m_side) * m_cw, y, one.wide * m_cw, m_ch);
                const char16_t c = one.text.at(0).unicode();
                if (one.own && c >= 0x2591 && c <= 0x2593) {              // the shades of a progress bar: another font's are two rows high
                    QColor shade = p.pen().color();
                    shade.setAlphaF(float(c - 0x2590) / 4);
                    p.fillRect(at, shade);
                } else {
                    p.drawText(QPointF(at.left(), y + m_ascent), one.text);
                }
            }
        }
    }
    if (m_scroll == 0 && m_cursorVisible && m_cursor.row < m_rows && m_cursor.col >= m_side) {
        const QRectF c(kPad + (m_cursor.col - m_side) * m_cw, kPad + m_cursor.row * m_ch, m_cw, m_ch);
        if (focused) {
            QColor k = m_fg;
            k.setAlpha(160);
            p.fillRect(c, k);
        } else {
            p.setPen(m_fg);
            p.drawRect(c.adjusted(0, 0, -1, -1));
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Keys, scrolling, selecting

bool TerminalScreen::key(int k, Qt::KeyboardModifiers m, const QString& text)
{
    // Ctrl, Shift, Alt... alone type nothing: what is chosen stays chosen (Ctrl+Shift+C begins with them), and so does
    // the place scrolled back to.
    if (k == Qt::Key_Control || k == Qt::Key_Shift || k == Qt::Key_Alt || k == Qt::Key_AltGr || k == Qt::Key_Meta || k == Qt::Key_CapsLock || k == Qt::Key_NumLock || k == Qt::Key_ScrollLock)
        return false;
    int mod = VTERM_MOD_NONE;
    if (m & Qt::ShiftModifier) mod |= VTERM_MOD_SHIFT;
    if (m & Qt::AltModifier) mod |= VTERM_MOD_ALT;
    if (m & Qt::ControlModifier) mod |= VTERM_MOD_CTRL;
    const VTermModifier vm = VTermModifier(mod);
    VTermKey key = VTERM_KEY_NONE;
    switch (k) {
    case Qt::Key_Return:
    case Qt::Key_Enter: key = VTERM_KEY_ENTER; break;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: key = VTERM_KEY_TAB; break;
    case Qt::Key_Backspace: key = VTERM_KEY_BACKSPACE; break;
    case Qt::Key_Escape: key = VTERM_KEY_ESCAPE; break;
    case Qt::Key_Up: key = VTERM_KEY_UP; break;
    case Qt::Key_Down: key = VTERM_KEY_DOWN; break;
    case Qt::Key_Left: key = VTERM_KEY_LEFT; break;
    case Qt::Key_Right: key = VTERM_KEY_RIGHT; break;
    case Qt::Key_Insert: key = VTERM_KEY_INS; break;
    case Qt::Key_Delete: key = VTERM_KEY_DEL; break;
    case Qt::Key_Home: key = VTERM_KEY_HOME; break;
    case Qt::Key_End: key = VTERM_KEY_END; break;
    case Qt::Key_PageUp:
        if (m & Qt::ShiftModifier) {   // Shift+Page Up scrolls back, as in most terminals
            scrollBy(qMax(1, m_rows - 1));
            return true;
        }
        key = VTERM_KEY_PAGEUP;
        break;
    case Qt::Key_PageDown:
        if (m & Qt::ShiftModifier) {
            scrollBy(-qMax(1, m_rows - 1));
            return true;
        }
        key = VTERM_KEY_PAGEDOWN;
        break;
    default:
        if (k >= Qt::Key_F1 && k <= Qt::Key_F12) key = VTermKey(VTERM_KEY_FUNCTION(k - Qt::Key_F1 + 1));
    }
    m_scroll = 0;   // typing shows the bottom again
    m_selA = m_selB = QPoint(-1, -1);
    if (key != VTERM_KEY_NONE) {
        if (key == VTERM_KEY_TAB && k == Qt::Key_Backtab) vterm_keyboard_key(m_vt, key, VTermModifier(mod | VTERM_MOD_SHIFT));
        else vterm_keyboard_key(m_vt, key, vm);
        update();
        return true;
    }
    if ((m & Qt::ControlModifier) && k >= Qt::Key_A && k <= Qt::Key_Z) {
        vterm_keyboard_unichar(m_vt, uint32_t('a' + (k - Qt::Key_A)), VTermModifier(mod & ~VTERM_MOD_SHIFT));
        update();
        return true;
    }
    if (text.isEmpty()) return false;
    for (const uint c : text.toUcs4())
        if (c >= 0x20 && c != 0x7F) vterm_keyboard_unichar(m_vt, c, VTermModifier(mod & ~VTERM_MOD_SHIFT));
    update();
    return true;
}

void TerminalScreen::scrollBy(int lines)
{
    const int to = qBound(0, m_scroll + lines, int(m_scrollback.size()));
    if (to == m_scroll) return;
    m_scroll = to;
    update();
}

void TerminalScreen::scrollToBottom()
{
    scrollBy(-m_scroll);
    setSide(0);
}

void TerminalScreen::forgetScrollback()
{
    m_scrollback.clear();
    m_scroll = 0;
    update();
}

QPoint TerminalScreen::cellAtPoint(const QPointF& p) const
{
    const int col = m_side + qBound(0, int((p.x() - kPad) / m_cw), m_cols - 1);
    const int row = qBound(0, int((p.y() - kPad) / m_ch), m_rows - 1);
    return QPoint(col, row - m_scroll);
}

void TerminalScreen::select(const QPoint& from, const QPoint& to)
{
    m_selA = from;
    m_selB = to;
    update();
}

void TerminalScreen::selectWord(const QPoint& at)
{
    auto isWord = [this, &at](int col) {
        const VTermScreenCell c = cellAt(at.y(), col);
        return c.chars[0] != 0 && c.chars[0] != ' ';
    };
    if (!isWord(at.x())) return selectNothing();
    int a = at.x(), b = at.x();
    while (a > 0 && isWord(a - 1)) --a;
    while (b < lengthOf(at.y()) - 1 && isWord(b + 1)) ++b;
    select(QPoint(a, at.y()), QPoint(b, at.y()));
}

void TerminalScreen::selectNothing()
{
    if (m_selA.x() < 0) return;
    m_selA = m_selB = QPoint(-1, -1);
    update();
}

QString TerminalScreen::lineText(int line) const
{
    QString s;
    for (int col = 0, end = lengthOf(line); col < end;) {
        const VTermScreenCell c = cellAt(line, col);
        if (c.chars[0] == 0) s += QLatin1Char(' ');
        else
            for (int k = 0; k < VTERM_MAX_CHARS_PER_CELL && c.chars[k]; ++k) s += QString::fromUcs4(reinterpret_cast<const char32_t*>(&c.chars[k]), 1);
        col += qMax(1, int(c.width));
    }
    while (s.endsWith(QLatin1Char(' '))) s.chop(1);
    return s;
}

QString TerminalScreen::selectedText() const
{
    if (m_selA.x() < 0) return {};
    QPoint a = m_selA, b = m_selB;
    if (b.y() < a.y() || (b.y() == a.y() && b.x() < a.x())) std::swap(a, b);
    QStringList lines;
    for (int line = a.y(); line <= b.y(); ++line) {
        const QString full = lineText(line);
        const int from = line == a.y() ? a.x() : 0;
        const int to = line == b.y() ? b.x() + 1 : int(full.size());
        lines << full.mid(from, qMax(0, to - from));
    }
    return lines.join(QLatin1Char('\n'));
}

TerminalScreen::Found TerminalScreen::find(const QString& text, int step)
{
    struct Place {
        int line, from, to;
    };
    QList<Place> all;                                    // the newest first
    if (!text.isEmpty()) {
        QList<int> cells;                                // the cell each letter of a line stands in
        for (int line = m_rows - 1; line >= -int(m_scrollback.size()); --line) {
            QString s;
            cells.clear();
            for (int col = 0, end = lengthOf(line); col < end;) {
                const VTermScreenCell c = cellAt(line, col);
                const qsizetype was = s.size();
                if (isBlank(c)) s += QLatin1Char(' ');
                else
                    for (int k = 0; k < VTERM_MAX_CHARS_PER_CELL && c.chars[k]; ++k) s += QString::fromUcs4(reinterpret_cast<const char32_t*>(&c.chars[k]), 1);
                for (qsizetype i = was; i < s.size(); ++i) cells << col;
                col += qMax(1, int(c.width));
            }
            for (qsizetype i = s.size(); i > 0 && (i = s.lastIndexOf(text, i - 1, Qt::CaseInsensitive)) >= 0;)
                all << Place{line, cells.at(i), cells.at(i + text.size() - 1)};
        }
    }
    if (all.isEmpty()) {
        selectNothing();
        return {};
    }
    qsizetype at = 0;
    if (step != 0)
        for (qsizetype i = 0; i < all.size(); ++i)
            if (all.at(i).line == m_selA.y() && all.at(i).from == m_selA.x()) at = (i + step + all.size()) % all.size();
    const Place& p = all.at(at);
    if (p.line < -m_scroll || p.line >= m_rows - m_scroll) m_scroll = qBound(0, m_rows / 2 - p.line, int(m_scrollback.size()));
    if (p.to < m_cols) setSide(0);
    else if (p.from < m_side || p.to >= m_side + m_cols) setSide(p.to - m_cols * 2 / 3);
    select(QPoint(p.from, p.line), QPoint(p.to, p.line));
    return {int(at) + 1, int(all.size())};
}

bool TerminalScreen::atPrompt() const
{
    if (m_altScreen) return false;
    static const QRegularExpression prompt(QStringLiteral(R"(^\S[^$#>❯»]{0,80}[$#>❯»](\s|$)|^[$#>%❯»](\s|$)|%$)"));
    return prompt.match(lineText(m_cursor.row)).hasMatch();
}

std::optional<QString> TerminalScreen::typed() const
{
    if (m_altScreen) return std::nullopt;
    // Its last sign is the prompt's: "$", "#"... (Not those of programs that wait for something else than a command.)
    static const QRegularExpression prompt(QStringLiteral(R"(^(?:\S[^$#>❯»]{0,80}[$#>❯»]|[$#>%❯»]|\S[^$#>❯»%]{0,80}%)(?:\s+(.*))?$)"));
    static const QRegularExpression program(QStringLiteral(R"(^(?:mysql|mariadb|sqlite|psql|ftp|sftp|redis|mongo|irb|node)\b[^$#]*>|^>>)"), QRegularExpression::CaseInsensitiveOption);
    QString line;
    for (int row = m_cursor.row, n = 0; row >= -int(m_scrollback.size()) && n < 12; --row, ++n) {
        const QString one = lineText(row);
        if (n && one.size() < m_cols) break;                 // not one long line over several rows
        line.prepend(one);
        if (const auto m = prompt.match(line); m.hasMatch()) return program.match(line).hasMatch() ? std::nullopt : std::optional<QString>(m.captured(1).trimmed());
    }
    return std::nullopt;
}

QString TerminalScreen::allText() const
{
    QStringList lines;
    for (int line = -int(m_scrollback.size()); line < m_rows; ++line) lines << lineText(line);
    while (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
    return lines.join(QLatin1Char('\n'));
}
