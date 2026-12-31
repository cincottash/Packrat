// A terminal's screen without a window around it: libvterm turns what the server sends into characters with colours (so
// full-screen programs such as htop, nano and less work), and keys into what the server expects. The PC app's Console
// (TerminalWidget) and the phone app's (TerminalItem) both show one of these.
#pragma once

#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QList>
#include <QPoint>
#include <QRectF>
#include <QString>
#include <QVector>
#include <functional>
#include <optional>

extern "C" {
#include <vterm.h>
}

class QPainter;

class TerminalScreen {
public:
    TerminalScreen();
    ~TerminalScreen();
    TerminalScreen(const TerminalScreen&) = delete;
    TerminalScreen& operator=(const TerminalScreen&) = delete;

    std::function<void()> changed;                       // something to draw again
    std::function<void(const QByteArray&)> send;         // keys typed, for the server
    std::function<void(const QString&)> titleChanged;
    std::function<void()> bell;

    void feed(const QByteArray& data);                   // what the server sent
    void paste(const QString& text);
    // A key press (Qt's key, its modifiers, its text). False: not for the terminal.
    bool key(int key, Qt::KeyboardModifiers m, const QString& text);

    // exact: the cells as wide as the font's letters are, to a fraction of a point (a phone's screen); else whole ones.
    void setFont(const QFont& f, bool exact = false);
    qreal cellWidth() const { return m_cw; }
    qreal cellHeight() const { return m_ch; }
    void setColors(const QColor& text, const QColor& background, const QColor& selection);
    // The rows and columns that fit into this size (at least 20 x 5). True: they changed.
    bool fitInto(const QSizeF& size);
    int columnsIn(const QSizeF& size) const;             // how many fitInto would make of it
    int columns() const { return m_cols; }
    int rows() const { return m_rows; }

    void paint(QPainter& p, const QRectF& area, bool focused) const;
    static double contrast(const QColor& a, const QColor& b);              // 1 (the same) to 21 (black on white)
    static QColor readable(const QColor& text, const QColor& on);          // the text's color, moved until it can be read there

    void scrollBy(int lines);                            // > 0: back, into what has gone off the top
    void scrollToBottom();
    // Lines longer than the screen (it was wider when they came): how many columns the longest one in view has, and the
    // first column shown.
    int widest() const;
    int side() const { return m_side; }
    void setSide(int column);
    void forgetScrollback();
    int scrolledBack() const { return m_scroll; }
    int canScrollBack() const { return int(m_scrollback.size()); }
    bool usesWholeScreen() const { return m_altScreen; } // nano, htop, less: no scrolling back in them

    QPoint cellAtPoint(const QPointF& p) const;          // (col, line) with line counting from the screen's top
    void select(const QPoint& from, const QPoint& to);   // cells, as cellAtPoint gives them
    void selectWord(const QPoint& at);
    void selectNothing();
    bool hasSelection() const { return m_selA.x() >= 0; }
    QString selectedText() const;
    QString lineText(int line) const;                    // line < 0: scrolled off the top
    QString allText() const;                             // everything there is, scrolled off or not
    // Chooses the newest place with this text (step 0), the next older (1) or newer (-1) one, and scrolls to it.
    struct Found {
        int at = 0, of = 0;                              // the "at"th of "of", counted from the newest; 0: nowhere
    };
    Found find(const QString& text, int step);
    // The shell waits for a command, as far as the line with the cursor tells ("sam@media:~$ "). False: something runs.
    bool atPrompt() const;
    // What is typed after the prompt and not entered yet; none: there is no prompt to be seen, something runs.
    std::optional<QString> typed() const;

private:
    static int onDamage(VTermRect rect, void* user);
    static int onMoveCursor(VTermPos pos, VTermPos old, int visible, void* user);
    static int onSetTermProp(VTermProp prop, VTermValue* val, void* user);
    static int onBell(void* user);
    static int onPushLine(int cols, const VTermScreenCell* cells, void* user);
    static int onPopLine(int cols, VTermScreenCell* cells, void* user);
    static void onOutput(const char* s, size_t len, void* user);

    // A line that was longer than the screen is now. The library cuts it off for good; its rest is kept here and shown
    // again when there is room for it, as long as the line itself wasn't changed.
    struct Cut {
        QVector<VTermScreenCell> whole;
        int at = 0;                                      // so many cells of it are on the library's screen
    };
    void keepLongLines(int columns);                     // before the screen gets narrower
    bool stillThere(int row, const Cut& c) const;
    void forgetChanged();
    void moveLines(int by);                              // the screen's lines went up (-1) or down (1)

    VTermScreenCell cellAt(int line, int col) const;     // line < 0: scrollback
    int lengthOf(int line) const;                        // its columns: the screen's, or more
    QColor color(const VTermColor& c, bool fg) const;
    bool selected(int line, int col) const;
    void update() { if (changed) changed(); }

    VTerm* m_vt = nullptr;
    VTermScreen* m_screen = nullptr;
    int m_rows = 24, m_cols = 80;
    QFont m_font;
    bool ownLetter(char32_t c) const;                     // in the console's font, and exactly one column wide
    mutable QHash<char32_t, bool> m_own;                  // what was found out about it
    qreal m_cw = 8, m_ch = 16, m_ascent = 12;
    VTermPos m_cursor{0, 0};
    bool m_cursorVisible = true;
    bool m_altScreen = false;
    QList<QVector<VTermScreenCell>> m_scrollback;
    QHash<int, Cut> m_cut;                               // by the row they are on (not of a full-screen program)
    int m_scroll = 0;                                    // lines scrolled back
    int m_side = 0;                                      // columns scrolled to the right
    QColor m_fg = Qt::white, m_bg = Qt::black, m_sel = QColor(80, 120, 200);
    QPoint m_selA{-1, -1}, m_selB{-1, -1};               // (col, line), line as in cellAtPoint
};
