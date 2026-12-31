// Go to Anything's matching (Ctrl+K): a few letters find a page, a command, a film... A word typed fits a name when it begins one
// of its words ("ch": Library Check), when its letters begin its words in order ("ltc": Lock The Cards), when it is somewhere in
// it, or when all of it fits but for one typing mistake ("dokcer"). Several words fit in any order. Accents don't matter.
// No windows here, and quick: 20,000 names are gone through for every letter typed.
#pragma once

#include <QList>
#include <QPair>
#include <QString>

#include <vector>

namespace core::go {

// Lower case, without accents. at: for each letter of it, the place in `text` it comes from. starts: whether a word begins there.
struct Folded {
    QString text;
    QList<int> at;
    QList<bool> starts;
};
Folded fold(const QString& text);

// How well a name fits, the worst of the typed words counting.
enum Fit { None, Scattered, Typo, Inside, Letters, WordStart, Beginning, Whole };

struct Name {
    int group = 0;            // hits are given by group, the groups in this order
    QString title;            // what is shown; the letters that fit are marked in it
    QString also;             // other words it is found by; never shown
    QString detail;           // shown beside it: a further word may be from here ("refresh docker")
    int likely = 0;           // 0 to 99: used lately, or on the page shown; decides between two that fit alike.
                              // -1: one of many (a theme): its group doesn't come first because of it
    bool off = false;         // can't be used now: after those that can
    bool chief = false;        // one that is meant more often than the others of its group: counts as if it fitted one step better
};

struct Hit {
    int name = -1;            // its number, in the order they were added
    int fit = None;
    QList<QPair<int, int>> marks;   // the letters of the title that fit: from, how many
};
struct Group {
    int group = 0;
    int total = 0;            // how many fit; hits has the best of them
    QList<Hit> hits;
};

class Index {
public:
    void clear();
    void reserve(int names);
    int add(const Name& n);
    int count() const { return int(m_rows.size()); }
    // The best of each group (at most `most` of one, or one more if that is all; `alone`, when there is only one group). only: of
    // this group; -1: of all. Groups keep their order, but for one: with three letters or more, those that only have the letters
    // somewhere inside come later.
    QList<Group> find(const QString& typed, int most, int alone, int only = -1) const;

private:
    struct Row {
        quint32 title = 0, also = 0, detail = 0;   // where each begins in m_text ...
        quint16 titleSize = 0, alsoSize = 0, detailSize = 0;
        quint64 letters = 0;                       // which ones the title and `also` have: most names are passed over by this alone
        quint64 more = 0;                          // ... and the detail
        int group = 0, likely = 0;
        bool off = false, chief = false;
    };
    struct Word;
    struct Scored;
    int fitOf(const Row& r, const QList<Word>& words, const QString& whole, int* sum) const;
    std::vector<char16_t> m_text;
    std::vector<char> m_starts;
    std::vector<Row> m_rows;
    std::vector<QString> m_titles;
};

}  // namespace core::go
