// Go to Anything (Ctrl+K): one box over the window. A few letters find pages, commands, films, folders, settings ... (what there
// is: GoSource.h; how it is found: core/GoMatch.h). Enter does it. It lies in the window itself, so the page behind it stays as it
// is, and the keyboard goes back to where it was when it closes.
#pragma once

#include "GoSource.h"
#include "core/GoMatch.h"

#include <QImage>
#include <QKeySequence>
#include <QList>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QStringList>
#include <QWidget>

#include <functional>

class GoField;
class GoList;
class QLabel;

class GoBox : public QWidget {
    Q_OBJECT
public:
    // recent: the ids of what was used last, the latest first (the settings' own list).
    GoBox(QWidget* window, QStringList& recent);

    void addSource(GoSource* s, const QString& page = {});          // page: shown before one of its entries is done
    std::function<void(const QString& page)> showPage;
    std::function<QList<QKeySequence>()> openKeys;                  // pressed again they close it
    std::function<void()> used;                                     // the list of the last used changed

    void open();
    void close();
    bool isOpen() const { return m_open; }

    // Tests
    void type(const QString& text);
    QString typed() const;
    struct Line {
        bool head = false;
        QString text, detail, keys;
        bool off = false;
        int entry = -1;
    };
    QList<Line> lines() const;
    int current() const;                                            // the marked line; -1: none
    QRect panel() const { return m_panel; }
    const QList<GoEntry>& entries() const { return m_entries; }

    static QString heading(int group);
    static constexpr int kWidth = 640, kKept = 30;

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void changeEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void gather();
    // What fits now. keep: something came in while the box is open; `was`, the entry marked before, stays marked.
    void look(bool keep = false, const QString& was = {});
    void place();
    void step(int by);
    void turn(int pages);
    void start(int entry, bool inFiles);
    void showKeys();                                                // which of the keys at the bottom do something now
    bool key(QKeyEvent* e);

    struct Source {
        GoSource* source = nullptr;
        QString page;
    };
    QStringList& m_recent;
    QList<Source> m_sources;
    QList<GoEntry> m_entries;
    core::go::Index m_index;
    QStringList m_lastShown;                                        // of the last used, since the box was opened
    bool m_moved = false;                            // a row was chosen by hand since the last letter
    QPointer<QWidget> m_before;                                     // had the keyboard
    GoField* m_field;
    GoList* m_list;
    QLabel *m_esc, *m_up, *m_down, *m_choose, *m_enter, *m_does, *m_ctrlEnter, *m_inFiles, *m_type, *m_mark, *m_only;
    QRect m_panel;
    QSize m_shadowOf;                                               // the panel's size the shadow was made for
    QImage m_shadow;
    bool m_open = false, m_gathering = false;
};
