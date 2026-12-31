#include "GoMatch.h"

#include <QChar>
#include <QStringView>

#include <algorithm>
#include <bit>

namespace core::go {

namespace {

constexpr int kLongest = 400;          // of a name, in letters: what is behind that isn't looked at
constexpr int kMostLetters = 48;       // of one typed word

// What Unicode doesn't take apart by itself.
QStringView special(char16_t c)
{
    switch (c) {
    case u'ß': return u"ss";
    case u'æ': return u"ae";
    case u'œ': return u"oe";
    case u'ø': return u"o";
    case u'đ': case u'ð': return u"d";
    case u'ł': return u"l";
    case u'þ': return u"th";
    case u'ı': return u"i";
    case u'\u2019': case u'\u2018': case u'`': return u"'";
    case u'\u2010': case u'\u2011': case u'\u2013': case u'\u2014': return u"-";
    case u'\u00a0': case u'\u202f': return u" ";
    default: return {};
    }
}

// One letter without its accent, in lower case; several for "ß". Marks that stand alone are left out.
void foldInto(QChar c, QString& to)
{
    if (c.unicode() < 128) {
        to += c.toLower();
        return;
    }
    const QChar low = c.toLower();
    if (const QStringView s = special(low.unicode()); !s.isEmpty()) {
        to += s;
        return;
    }
    if (c.isMark()) return;
    if (c.decompositionTag() == QChar::Canonical) {
        const QString parts = c.decomposition();
        for (const QChar p : parts)
            if (p != c) foldInto(p, to);
        return;
    }
    to += low;
}

bool isWordy(QChar c) { return c.isLetterOrNumber(); }

quint64 bitOf(char16_t c)
{
    if (c >= u'a' && c <= u'z') return quint64(1) << (c - u'a');
    if (c >= u'0' && c <= u'9') return quint64(1) << (26 + c - u'0');
    return quint64(1) << (36 + c % 27);
}

quint64 lettersOf(QStringView s)
{
    quint64 l = 0;
    for (const QChar c : s)
        if (c != u' ') l |= bitOf(c.unicode());
    return l;
}

// "Käfer" is found by "kaefer" too, and "Ålesund" by "aalesund".
QString spelledOut(const QString& title)
{
    if (std::all_of(title.cbegin(), title.cend(), [](QChar c) { return c.unicode() < 0xc0; })) return {};
    static const QString from = QStringLiteral("äöüåø");
    QString out;
    bool any = false;
    for (const QChar c : title) {
        switch (from.indexOf(c.toLower())) {
        case 0: out += QStringLiteral("ae"); break;
        case 1: out += QStringLiteral("oe"); break;
        case 2: out += QStringLiteral("ue"); break;
        case 3: out += QStringLiteral("aa"); break;
        case 4: out += QStringLiteral("oe"); break;
        default: out += c; continue;
        }
        any = true;
    }
    return any ? out : QString();
}

struct Text {
    const char16_t* s = nullptr;
    const char* starts = nullptr;
    int size = 0;
};

using Marks = QList<QPair<int, int>>;

// Does the word's letter i and all after it fit from the text's place `from` on, each run of letters beginning at a word?
struct Runs {
    const Text& t;
    QStringView w;
    std::vector<char> dead;            // (letter, place) tried already without luck
    Marks* marks;

    bool go(int i, int from)
    {
        if (i == w.size()) return true;
        for (int p = from; p < t.size; ++p) {
            if (!t.starts[p] || t.s[p] != w[i].unicode()) continue;
            char& gone = dead[size_t(i) * size_t(t.size + 1) + size_t(p)];
            if (gone) continue;
            int n = 1;
            while (i + n < w.size() && p + n < t.size && t.s[p + n] == w[i + n].unicode()) ++n;
            for (; n > 0; --n) {
                if (!go(i + n, p + n)) continue;
                if (marks) marks->prepend({p, n});
                return true;
            }
            gone = 1;
        }
        return false;
    }
};

bool beginsAt(const Text& t, int p, QStringView w)
{
    if (p + w.size() > t.size) return false;
    for (int i = 0; i < w.size(); ++i)
        if (t.s[p + i] != w[i].unicode()) return false;
    return true;
}

// The word but for one letter too many, too few or wrong, or two of them the wrong way round, at this place: how many letters of
// the text it takes there; 0: no.
int withOneMistake(const Text& t, int p, QStringView w)
{
    const int m = int(w.size()), room = t.size - p;
    int i = 0;
    while (i < m && i < room && t.s[p + i] == w[i].unicode()) ++i;
    const auto rest = [&](int inText, int inWord) {            // all that follows fits
        const int left = m - inWord;
        if (inText + left > room) return false;
        for (int k = 0; k < left; ++k)
            if (t.s[p + inText + k] != w[inWord + k].unicode()) return false;
        return true;
    };
    if (i == m) return m;
    if (i + 1 < m && i + 1 < room && t.s[p + i] == w[i + 1].unicode() && t.s[p + i + 1] == w[i].unicode() && rest(i + 2, i + 2)) return m;
    if (rest(i + 1, i)) return m + 1;                          // one left out
    if (i == m - 1 && m < 6) return 0;                         // (three letters that fit and another one after them are no mistake)
    if (i < room && rest(i + 1, i + 1)) return m;              // a wrong one
    if (rest(i, i + 1)) return m - 1;                          // one too many
    return 0;
}

// The letters in their order, near each other, the first one at the beginning of a word.
bool scattered(const Text& t, QStringView w, Marks* marks)
{
    const int most = int(w.size()) * 3;
    for (int p = 0; p < t.size; ++p) {
        if (!t.starts[p] || t.s[p] != w[0].unicode()) continue;
        Marks m{{p, 1}};
        int i = 1;
        for (int q = p + 1; q < t.size && q - p < most && i < w.size(); ++q) {
            if (t.s[q] != w[i].unicode()) continue;
            if (m.last().first + m.last().second == q) ++m.last().second;
            else m << QPair<int, int>{q, 1};
            ++i;
        }
        if (i < w.size()) continue;
        if (marks) *marks = m;
        return true;
    }
    return false;
}

// How one typed word fits a text. guess: a mistake and scattered letters count, too.
int fitIn(const Text& t, QStringView w, quint64 wanted, quint64 there, bool guess, Marks* marks)
{
    if (!t.size) return None;
    const quint64 missing = wanted & ~there;
    if (!missing) {
        int inside = -1;
        for (int p = 0; p + w.size() <= t.size; ++p) {
            if (t.s[p] != w[0].unicode() || !beginsAt(t, p, w)) continue;
            if (t.starts[p]) {
                if (marks) *marks = {{p, int(w.size())}};
                if (p > 0) return WordStart;
                return w.size() == t.size ? Whole : Beginning;
            }
            if (inside < 0) inside = p;
        }
        if (w.size() > 1) {
            Runs r{t, w, std::vector<char>(size_t(w.size() + 1) * size_t(t.size + 1), 0), marks};
            if (marks) marks->clear();
            if (r.go(0, 0)) return Letters;
        }
        if (inside >= 0) {
            if (marks) *marks = {{inside, int(w.size())}};
            return Inside;
        }
    }
    if (!guess) return None;
    if (w.size() >= 4 && std::popcount(missing) <= 1)
        for (int p = 0; p < t.size; ++p) {
            if (!t.starts[p]) continue;
            // (its first two letters can't both be wrong)
            if (t.s[p] != w[0].unicode() && (p + 1 >= t.size || (t.s[p + 1] != w[1].unicode() && t.s[p] != w[1].unicode() && t.s[p + 1] != w[0].unicode()))) continue;
            if (const int n = withOneMistake(t, p, w)) {
                if (marks) *marks = {{p, n}};
                return Typo;
            }
        }
    if (!missing && w.size() >= 3 && scattered(t, w, marks)) return Scattered;
    return None;
}

}  // namespace

// Each letter of the folded text: to(letter, its place in the text, whether a word begins there).
template <typename To>
void eachFolded(const QString& text, To&& to)
{
    const int n = int(std::min<qsizetype>(text.size(), kLongest));
    const QChar* s = text.constData();
    QString one;
    QChar before(u' ');
    for (int i = 0; i < n; ++i) {
        const QChar c = s[i];
        bool start = false;
        if (isWordy(c)) {
            start = !isWordy(before) && !before.isMark();
            start = start || (before.isLower() && c.isUpper());                      // YouTube
            start = start || (before.isLetter() != c.isLetter() && isWordy(before)); // Movies2024
        }
        before = c;
        if (const char16_t u = c.unicode(); u < 128) {                               // (nearly all of them)
            to(u >= u'A' && u <= u'Z' ? char16_t(u + 32) : u, i, start);
            continue;
        }
        one.clear();
        foldInto(c, one);
        for (int k = 0; k < one.size(); ++k) to(one.at(k).unicode(), i, start && k == 0);
    }
}

Folded fold(const QString& text)
{
    Folded f;
    eachFolded(text, [&f](char16_t c, int at, bool start) {
        f.text += QChar(c);
        f.at << at;
        f.starts << start;
    });
    return f;
}

struct Index::Word {
    QString text;
    quint64 letters = 0;
};
struct Index::Scored {
    int name = 0;
    int fit = 0;
    qint64 score = 0;
};

void Index::clear()
{
    m_text.clear();
    m_starts.clear();
    m_rows.clear();
    m_titles.clear();
}

void Index::reserve(int names)
{
    m_rows.reserve(size_t(names));
    m_titles.reserve(size_t(names));
    m_text.reserve(size_t(names) * 40);
    m_starts.reserve(size_t(names) * 40);
}

int Index::add(const Name& n)
{
    Row r;
    const auto put = [this](const QString& text, quint32* at, quint16* size) {
        *at = quint32(m_text.size());
        quint64 letters = 0;
        eachFolded(text, [&](char16_t c, int, bool start) {
            m_text.push_back(c);
            m_starts.push_back(char(start));
            if (c != u' ') letters |= bitOf(c);
        });
        *size = quint16(m_text.size() - *at);
        return letters;
    };
    r.letters = put(n.title, &r.title, &r.titleSize);
    const QString spelled = spelledOut(n.title);
    r.letters |= put(spelled.isEmpty() ? n.also : n.also + QLatin1Char(' ') + spelled, &r.also, &r.alsoSize);
    r.more = put(n.detail, &r.detail, &r.detailSize);
    r.group = n.group;
    r.likely = std::clamp(n.likely, -1, 99);
    r.off = n.off;
    r.chief = n.chief;
    m_rows.push_back(r);
    m_titles.push_back(n.title);
    return int(m_rows.size()) - 1;
}

// The worst fit of the words, and in sum how well they fit together. At least one of them has to be in the title or in `also`.
int Index::fitOf(const Row& r, const QList<Word>& words, const QString& whole, int* sum) const
{
    const Text title{m_text.data() + r.title, m_starts.data() + r.title, r.titleSize};
    const Text also{m_text.data() + r.also, m_starts.data() + r.also, r.alsoSize};
    const Text detail{m_text.data() + r.detail, m_starts.data() + r.detail, r.detailSize};
    // All that was typed, as it stands there.
    if (words.size() > 1 && beginsAt(title, 0, whole)) {
        *sum = Whole * int(words.size());
        return whole.size() == title.size ? Whole : Beginning;
    }
    int worst = Whole;
    bool own = false;
    *sum = 0;
    for (const Word& w : words) {
        const int missing = std::popcount(w.letters & ~(r.letters | r.more));
        if (missing > 1) return None;
        int fit = fitIn(title, w.text, w.letters, r.letters, true, nullptr);
        if (fit == Whole && words.size() > 1) fit = Beginning;
        // Words that aren't shown count less than those that are: a hit is to be understood by looking at it.
        if (fit < Inside)
            if (const int f = fitIn(also, w.text, w.letters, r.letters, false, nullptr); f >= Letters) fit = Inside;
        if (fit > None) own = true;
        if (fit < Inside)
            if (const int f = fitIn(detail, w.text, w.letters, r.more, false, nullptr); f >= WordStart) fit = Inside;
        if (fit == None) return None;
        worst = std::min(worst, fit);
        *sum += fit;
    }
    return own ? worst : None;
}

QList<Group> Index::find(const QString& typed, int most, int alone, int only) const
{
    QList<Word> words;
    const QString whole = fold(typed).text.simplified();
    for (const QString& w : whole.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        words << Word{w.left(kMostLetters), lettersOf(QStringView(w).left(kMostLetters))};
    if (words.isEmpty()) return {};

    QList<Group> groups;
    std::vector<std::vector<Scored>> found;
    int good = 0;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const Row& r = m_rows[i];
        if (only >= 0 && r.group != only) continue;
        int sum = 0;
        const int fit = fitOf(r, words, whole, &sum);
        if (fit == None) continue;
        size_t g = 0;
        while (g < size_t(groups.size()) && groups.at(int(g)).group != r.group) ++g;
        if (g == size_t(groups.size())) {
            groups << Group{r.group, 0, {}};
            found.emplace_back();
        }
        Scored s{int(i), fit, 0};
        // What can't be used now counts as if it fitted one step less well.
        s.score = (fit >= Inside ? 1 : 0);
        s.score = s.score * 16 + (r.off ? std::max(0, fit - 1) : r.chief && fit >= Inside ? std::min(int(Whole), fit + 1) : fit);
        s.score = s.score * 2 + (r.off ? 0 : 1);
        s.score = s.score * 512 + std::min(511, sum * 8 / int(words.size()) + (r.chief && fit < Whole ? 8 : 0));
        s.score = s.score * 100 + std::max(0, r.likely);
        s.score = s.score * 512 + (511 - std::min<int>(511, r.titleSize));   // the shorter name is the likelier one
        found[g].push_back(s);
        if (fit >= Inside) ++good;
    }
    // Guesses help when there is little else; beside many real hits they are only in the way.
    const bool guesses = good < 6;
    const int letters = int(whole.size());
    const auto classOf = [&](int fit) { return fit < Inside ? 2 : fit == Inside && letters > 2 ? 1 : 0; };
    struct Sorted {
        Group group;
        int cls;
    };
    std::vector<Sorted> out;
    int kinds = 0;
    for (size_t g = 0; g < found.size(); ++g) {
        auto& l = found[g];
        if (!guesses) std::erase_if(l, [](const Scored& s) { return s.fit < Inside; });
        if (!l.empty()) ++kinds;
    }
    const size_t each = size_t(std::max(1, kinds == 1 ? alone : most));
    for (size_t g = 0; g < found.size(); ++g) {
        auto& l = found[g];
        if (l.empty()) continue;
        Group group = groups.at(int(g));
        group.total = int(l.size());
        const size_t n = l.size() == each + 1 ? l.size() : std::min(each, l.size());   // (not "5 of 6")
        std::partial_sort(l.begin(), l.begin() + std::ptrdiff_t(n), l.end(), [](const Scored& a, const Scored& b) { return a.score != b.score ? a.score > b.score : a.name < b.name; });
        int best = None;
        for (size_t i = 0; i < n; ++i) {
            const Row& r = m_rows[size_t(l[i].name)];
            Hit h{l[i].name, l[i].fit, {}};
            best = std::max(best, r.likely < 0 ? std::min(h.fit, int(Inside)) : h.fit);
            // Its letters, now that it is one of the few that are shown.
            const Text title{m_text.data() + r.title, m_starts.data() + r.title, r.titleSize};
            QList<int> on;
            for (const Word& w : words) {
                Marks m;
                if (fitIn(title, w.text, w.letters, r.letters, h.fit < Inside, &m) == None) continue;
                for (const auto& [from, count] : std::as_const(m))
                    for (int k = from; k < from + count; ++k) on << k;
            }
            std::sort(on.begin(), on.end());
            on.erase(std::unique(on.begin(), on.end()), on.end());
            const Folded f = fold(m_titles[size_t(h.name)]);
            for (const int k : std::as_const(on)) {
                const int at = f.at.value(k, -1);
                if (at < 0) continue;
                if (!h.marks.isEmpty() && h.marks.last().first + h.marks.last().second > at) continue;     // ("ß" is two letters)
                if (!h.marks.isEmpty() && h.marks.last().first + h.marks.last().second == at) ++h.marks.last().second;
                else h.marks << QPair<int, int>{at, 1};
            }
            group.hits << h;
        }
        out.push_back({group, classOf(best)});
    }
    std::stable_sort(out.begin(), out.end(), [](const Sorted& a, const Sorted& b) { return a.cls != b.cls ? a.cls < b.cls : a.group.group < b.group.group; });
    QList<Group> result;
    for (const Sorted& s : out) result << s.group;
    return result;
}

}  // namespace core::go
