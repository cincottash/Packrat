#include "Guide.h"

#include <QFile>
#include <QRegularExpression>

#include <algorithm>

namespace core::guide {

const Section* Article::steps() const
{
    for (const Section& s : sections)
        if (s.kind == Section::Steps) return &s;
    return nullptr;
}

const Article* Guide::find(const QString& id) const
{
    for (const Article& a : articles)
        if (a.id == id) return &a;
    return nullptr;
}

QString Guide::forPage(const QString& page) const
{
    for (const QString& p : pages)
        if (p.section(QLatin1Char('='), 0, 0) == page) return p.section(QLatin1Char('='), 1);
    return {};
}

namespace {

// Takes "key: " off the line's start.
bool take(QString& line, const char* key)
{
    const QLatin1String k(key);
    if (!line.startsWith(k) || line.size() <= k.size() || line.at(k.size()) != QLatin1Char(':')) return false;
    line = line.mid(k.size() + 1).trimmed();
    return true;
}

// "pc: ..." or "phone: ...": false when the line is for the other one.
bool isFor(QString& line, Device d)
{
    if (take(line, "pc")) return d == Device::Pc;
    if (take(line, "phone")) return d == Device::Phone;
    return true;
}

Article article(const QString& id, const QString& group, const QString& text, Device d)
{
    Article a;
    a.id = id;
    a.group = group;
    bool head = true, skipSection = false, skipPart = false;
    Section* s = nullptr;
    Part* p = nullptr;
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        QString line = raw.trimmed();
        if (line.isEmpty()) continue;
        if (line.startsWith(QLatin1String("## "))) {
            head = false;
            line = line.mid(3).trimmed();
            skipSection = !isFor(line, d);
            skipPart = false;
            p = nullptr;
            if (skipSection) continue;
            Section n;
            n.title = line;
            n.kind = line == QLatin1String("Before You Begin")      ? Section::Before
                   : line == QLatin1String("Steps")                 ? Section::Steps
                   : line == QLatin1String("If It Doesn't Work")    ? Section::Trouble
                   : line == QLatin1String("Next Steps")            ? Section::Next
                                                                    : Section::Plain;
            a.sections << n;
            s = &a.sections.last();
            continue;
        }
        if (skipSection) continue;
        if (line.startsWith(QLatin1String("### "))) {
            line = line.mid(4).trimmed();
            skipPart = !isFor(line, d) || !s;
            if (skipPart) continue;
            s->parts << Part{line, {}, {}};
            p = &s->parts.last();
            continue;
        }
        if (skipPart || !isFor(line, d)) continue;
        if (head) {
            if (take(line, "title")) { a.title = line; continue; }
            if (take(line, "name")) { a.name = line; continue; }
            if (take(line, "info")) { a.info = line; continue; }
            if (take(line, "intro")) { a.intro = line; continue; }
            if (take(line, "minutes")) { a.minutes = line.toInt(); continue; }
            if (take(line, "chips")) { a.chips = line.split(QStringLiteral(", ")); continue; }
            if (take(line, "for")) {
                a.pc = line.contains(QLatin1String("pc"));
                a.phone = line.contains(QLatin1String("phone"));
                continue;
            }
        }
        if (take(line, "done")) {
            if (p) p->done = line;
            continue;
        }
        Block b;
        if (line.startsWith(QLatin1String("- "))) {
            line = line.mid(2).trimmed();
            if (!isFor(line, d)) continue;
            if (s && s->kind == Section::Next) {
                s->links << line;
                continue;
            }
            b.kind = Block::Bullet;
        }
        else if (take(line, "command")) b.kind = Block::Command;
        else if (take(line, "copy")) b.kind = Block::Copy;
        else if (take(line, "note")) b.kind = Block::Note;
        else if (take(line, "tip")) b.kind = Block::Tip;
        else if (take(line, "important")) b.kind = Block::Important;
        else if (take(line, "open")) b.kind = Block::Open;
        else if (take(line, "web")) {
            b.kind = Block::Web;
            b.label = line.section(QLatin1Char('|'), 1).trimmed();
            line = line.section(QLatin1Char('|'), 0, 0).trimmed();
        }
        b.text = line;
        (p ? p->blocks : s ? s->blocks : a.blocks) << b;
    }
    if (a.name.isEmpty()) a.name = a.title;
    if (a.info.isEmpty()) a.info = a.intro;
    return a;
}

QString resource(const QString& name)
{
    QFile f(QStringLiteral(":/guide/") + name);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString wordsOf(const QList<Block>& blocks)
{
    QStringList l;
    for (const Block& b : blocks)
        if (b.kind != Block::Open) l << (b.kind == Block::Web ? b.label : plain(b.text));
    return l.join(QLatin1Char(' '));
}

}  // namespace

Guide read(const QString& contents, const std::function<QString(const QString&)>& file, Device d)
{
    Guide g;
    bool skipGroup = false;
    for (const QString& raw : contents.split(QLatin1Char('\n'))) {
        QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        const bool mine = isFor(line, d);
        const auto part = [&line](int i) { return line.section(QLatin1Char('|'), i, i).trimmed(); };
        if (take(line, "group")) {
            skipGroup = !mine;
            if (mine) g.groups << Group{part(0), part(1), part(2), {}};
        } else if (take(line, "problem")) {
            const QString to = part(0);
            if (mine) g.problems << Problem{to.section(QLatin1Char('#'), 0, 0), to.section(QLatin1Char('#'), 1), part(1)};
        } else if (take(line, "page")) {
            if (mine) g.pages << part(0) + QLatin1Char('=') + part(1);
        } else if (mine && !skipGroup && !g.groups.isEmpty()) {
            const Article a = article(line, g.groups.last().name, file(line), d);
            if (d == Device::Pc ? !a.pc : !a.phone) continue;
            g.groups.last().articles << a.id;
            g.articles << a;
        }
    }
    g.groups.removeIf([](const Group& x) { return x.articles.isEmpty(); });
    g.problems.removeIf([&g](const Problem& p) { return !g.find(p.article); });
    // What leads to an article that isn't there on this device isn't shown.
    for (Article& a : g.articles)
        for (Section& s : a.sections) s.links.removeIf([&g](const QString& id) { return !g.find(id); });
    for (Article& a : g.articles)
        a.sections.removeIf([](const Section& s) { return s.kind == Section::Next && s.links.isEmpty(); });
    return g;
}

const Guide& guide(Device d)
{
    static const auto load = [](Device x) { return read(resource(QStringLiteral("contents.txt")), [](const QString& id) { return resource(id + QStringLiteral(".md")); }, x); };
    static const Guide pc = load(Device::Pc), phone = load(Device::Phone);
    return d == Device::Pc ? pc : phone;
}

QList<Found> search(const Guide& g, const QString& words)
{
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    const QStringList want = words.split(spaces, Qt::SkipEmptyParts);
    if (want.isEmpty()) return {};
    const auto has = [&want](const QString& text) {
        return std::all_of(want.begin(), want.end(), [&text](const QString& w) { return text.contains(w, Qt::CaseInsensitive); });
    };
    // A line round the first of the words.
    const auto line = [&want](const QString& text) {
        qsizetype at = -1;
        for (const QString& w : want) {
            const qsizetype i = text.indexOf(w, 0, Qt::CaseInsensitive);
            if (i >= 0 && (at < 0 || i < at)) at = i;
        }
        if (at < 0 || at < 60) return text.left(140) + (text.size() > 140 ? QStringLiteral("…") : QString());
        const qsizetype from = text.indexOf(QLatin1Char(' '), at - 45) + 1;
        return QStringLiteral("…") + text.mid(from, 140) + (text.size() > from + 140 ? QStringLiteral("…") : QString());
    };
    struct Hit {
        int rank;
        Found f;
    };
    QList<Hit> hits;
    for (const Article& a : g.articles) {
        // The article by its title first; else the headings and texts in it, two at most.
        if (has(a.title + QLatin1Char(' ') + a.name)) {
            hits << Hit{0, {a.id, {}, a.title, a.intro}};
            continue;
        }
        QList<Hit> inside;
        if (has(a.intro + QLatin1Char(' ') + a.info + QLatin1Char(' ') + a.group)) inside << Hit{2, {a.id, {}, a.title, a.intro}};
        for (const Section& s : a.sections) {
            if (s.kind == Section::Next) continue;
            const QString text = wordsOf(s.blocks);
            if (s.kind == Section::Plain && has(s.title)) inside << Hit{1, {a.id, s.title, a.title, s.title}};
            else if (has(s.title + QLatin1Char(' ') + text)) inside << Hit{3, {a.id, s.kind == Section::Plain ? s.title : QString(), a.title, line(text)}};
            for (const Part& p : s.parts) {
                const QString t = wordsOf(p.blocks);
                if (has(p.title)) inside << Hit{1, {a.id, p.title, a.title, p.title}};
                else if (has(p.title + QLatin1Char(' ') + t)) inside << Hit{3, {a.id, p.title, a.title, line(t)}};
            }
        }
        // Words spread over the whole article
        if (inside.isEmpty()) {
            QString all = a.title + QLatin1Char(' ') + a.intro + QLatin1Char(' ') + wordsOf(a.blocks);
            for (const Section& s : a.sections) {
                all += QLatin1Char(' ') + s.title + QLatin1Char(' ') + wordsOf(s.blocks);
                for (const Part& p : s.parts) all += QLatin1Char(' ') + p.title + QLatin1Char(' ') + wordsOf(p.blocks);
            }
            if (has(all)) inside << Hit{4, {a.id, {}, a.title, a.intro}};
        }
        std::stable_sort(inside.begin(), inside.end(), [](const Hit& x, const Hit& y) { return x.rank < y.rank; });
        hits << inside.mid(0, 2);
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.rank < y.rank; });
    QList<Found> found;
    for (const Hit& h : hits) found << h.f;
    return found;
}

QString html(const QString& text, const QString& linkColor, const QString& codeColor)
{
    static const QRegularExpression bold(QStringLiteral("\\*\\*(.+?)\\*\\*")), link(QStringLiteral("\\[([^\\]]+)\\]\\(#([a-z0-9-]+)\\)"));
    // What stands between ` is left as it is.
    const QStringList pieces = text.split(QLatin1Char('`'));
    QString out;
    for (int i = 0; i < pieces.size(); ++i) {
        QString t = pieces.at(i).toHtmlEscaped().replace(QStringLiteral("Wi-Fi"), QStringLiteral("Wi&#8209;Fi"));     // in one line
        if (i % 2) {
            // A short one stays in one piece; a path may go on in the next line.
            if (t.size() < 30) t.replace(QLatin1Char(' '), QStringLiteral("&nbsp;")).replace(QLatin1Char('-'), QStringLiteral("&#8209;"));
            else t.replace(QLatin1Char('/'), QStringLiteral("/&#8203;"));
            out += QStringLiteral("<span style=\"font-family:'Cascadia Mono','JetBrains Mono',Consolas,monospace; background-color:%1;\">&nbsp;%2&nbsp;</span>").arg(codeColor, t);
            continue;
        }
        t.replace(bold, QStringLiteral("<b>\\1</b>"));
        t.replace(link, QStringLiteral("<a href=\"guide:\\2\" style=\"color:%1; text-decoration:none;\">\\1</a>").arg(linkColor));
        out += t;
    }
    return out;
}

QString plain(const QString& text)
{
    static const QRegularExpression link(QStringLiteral("\\[([^\\]]+)\\]\\(#[a-z0-9-]+\\)"));
    QString t = text;
    t.replace(link, QStringLiteral("\\1"));
    return t.remove(QStringLiteral("**")).remove(QLatin1Char('`'));
}

QByteArray drawing(const QString& id, bool dark)
{
    // Each thing has its color, a dark and a light pair of line and fill.
    struct Ink {
        const char *line, *fill;
    };
    const Ink pc = dark ? Ink{"#9CC4FF", "#1B2B4A"} : Ink{"#2F6BD8", "#DCE8FD"}, server = dark ? Ink{"#6EE7B7", "#17433A"} : Ink{"#0E8F63", "#D3F3E5"},
              phone = dark ? Ink{"#C4A1FF", "#3A2A5C"} : Ink{"#7A45D1", "#EADFFC"}, lock = dark ? Ink{"#FCD34D", "#3A2E12"} : Ink{"#B27A07", "#FCEFC7"};
    const char* const dots = dark ? "#9BA3AF" : "#7A8493";
    const auto stroke = [](const Ink& i) { return QStringLiteral("fill='%1' stroke='%2' stroke-width='2.5'").arg(QLatin1String(i.fill), QLatin1String(i.line)); };
    const auto line = [](const char* color, const QString& more = {}) {
        return QStringLiteral("fill='none' stroke='%1' stroke-width='2.5' stroke-linecap='round' %2").arg(QLatin1String(color), more);
    };
    const QString dash = QStringLiteral("stroke-dasharray='0.1 7'");
    const auto thePc = [&](int x) {
        return QStringLiteral("<g transform='translate(%1 0)'><rect x='0' y='34' width='70' height='46' rx='5' %2/><path d='M35 80v12M20 94h30' %3/></g>").arg(QString::number(x), stroke(pc), line(pc.line));
    };
    const auto theServer = [&](int x) {
        return QStringLiteral("<g transform='translate(%1 0)'><rect x='0' y='34' width='56' height='25' rx='5' %2/><rect x='0' y='65' width='56' height='25' rx='5' %2/>"
                              "<circle cx='11' cy='46.5' r='3' fill='%3'/><circle cx='11' cy='77.5' r='3' fill='%3'/></g>").arg(QString::number(x), stroke(server), QLatin1String(server.line));
    };
    const auto thePhone = [&](int x) {
        return QStringLiteral("<g transform='translate(%1 0)'><rect x='0' y='26' width='38' height='70' rx='7' %2/><path d='M14 87h10' %3/></g>").arg(QString::number(x), stroke(phone), line(phone.line));
    };
    QString in;
    if (id == QLatin1String("server")) {
        in = thePc(26) + QStringLiteral("<path d='M107 62h36' %1/>").arg(line(dots, dash)) + theServer(152);
    } else if (id == QLatin1String("anywhere")) {
        in = thePhone(22) + QStringLiteral("<path d='M72 60C86 26 132 26 146 60' %1/>").arg(line(lock.line, dash))
           + QStringLiteral("<circle cx='109' cy='34' r='13' %1/><path d='M109 28v7M104.500 35h9' %2/>").arg(stroke(lock), line(lock.line)) + theServer(158);
    } else if (id == QLatin1String("phone")) {
        in = thePc(26);
        for (const auto& [x, y, w] : {std::tuple{44, 44, 8}, {58, 44, 5}, {69, 44, 8}, {44, 62, 8}, {58, 55, 7}, {70, 63, 6}})
            in += QStringLiteral("<rect x='%1' y='%2' width='%3' height='%3' fill='%4'/>").arg(x).arg(y).arg(w).arg(QLatin1String(dark ? "#E6E8EB" : "#24407A"));
        in += QStringLiteral("<path d='M107 62h40' %1/>").arg(line(dots, dash)) + thePhone(156);
    } else {
        return {};
    }
    return QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 234 122'>%1</svg>").arg(in).toUtf8();
}

}  // namespace core::guide
