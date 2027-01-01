#include "Commands.h"

#include "Ssh.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonValue>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <functional>
#include <utility>

namespace core::commands {

// ---------------------------------------------------------------------------------------------------------------
// What is kept

QString newId() { return QStringLiteral("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QLatin1Char('0')); }

static QString spaced(const QStringList& folders)
{
    QStringList l;
    for (const QString& f : folders) l << quoted(f);
    return l.join(QLatin1Char(' '));
}

QList<Command> starters(const QStringList& media)
{
    const QString updates = QStringLiteral("Updates"), docker = QStringLiteral("Docker"), drives = QStringLiteral("Drives");
    const auto one = [](const char* id, const QString& name, const QString& line, const QString& folder, bool asks) {
        return Command{QString::fromLatin1(id), name, line, folder, asks, std::nullopt};
    };
    return {one("00000001", QStringLiteral("Install Updates"), QStringLiteral("sudo apt update && sudo apt upgrade"), updates, true),
            one("00000002", QStringLiteral("Show What Is Waiting"), QStringLiteral("apt list --upgradable"), updates, false),
            one("00000003", QStringLiteral("Show a Container’s Log"), QStringLiteral("docker logs --tail {Lines} {Container}"), docker, false),
            one("00000004", QStringLiteral("Start Everything Again"), QStringLiteral("docker compose up -d"), docker, true),
            one("00000005", QStringLiteral("Free Up Space"), QStringLiteral("docker image prune -f"), docker, true),
            one("00000006", QStringLiteral("Free Space"), media.isEmpty() ? QStringLiteral("df -h") : QStringLiteral("df -h ") + spaced(media), drives, false),
            one("00000007", QStringLiteral("Health of a Drive"), QStringLiteral("sudo smartctl -H {Drive}"), drives, false)};
}

int missingStarters(const Store& s)
{
    const QList<Command> all = starters({});
    return int(std::count_if(all.cbegin(), all.cend(), [&s](const Command& c) { return !s.find(c.id); }));
}

void bringBack(Store* s, const QStringList& media)
{
    for (const Command& c : starters(media)) {
        if (s->find(c.id)) continue;
        if (!s->folders.contains(c.folder)) s->folders << c.folder;
        s->commands << c;
    }
}

QJsonObject Store::toJson() const
{
    QJsonArray list;
    for (const Command& c : commands) {
        QJsonObject o{{QStringLiteral("id"), c.id}, {QStringLiteral("name"), c.name}, {QStringLiteral("command"), c.line}, {QStringLiteral("folder"), c.folder}, {QStringLiteral("asks"), c.asks}};
        if (c.plan) {
            QJsonObject values;
            for (auto i = c.plan->values.cbegin(); i != c.plan->values.cend(); ++i) values.insert(i.key(), i.value());
            o.insert(QStringLiteral("schedule"), QJsonObject{{QStringLiteral("on"), c.plan->on}, {QStringLiteral("server"), c.plan->server}, {QStringLiteral("when"), c.plan->when},
                                                             {QStringLiteral("tell"), c.plan->tell}, {QStringLiteral("values"), values}, {QStringLiteral("command"), c.plan->line},
                                                             {QStringLiteral("told"), double(c.plan->told)}});
        }
        list << o;
    }
    return {{QStringLiteral("folders"), QJsonArray::fromStringList(folders)}, {QStringLiteral("folded"), QJsonArray::fromStringList(folded)}, {QStringLiteral("commands"), list}};
}

Store Store::fromJson(const QJsonObject& o, const QStringList& media)
{
    Store s;
    if (!o.contains(QLatin1String("commands"))) {
        bringBack(&s, media);
        return s;
    }
    const auto strings = [&o](const char* key) {
        QStringList l;
        for (const QJsonValue& v : o.value(QLatin1String(key)).toArray())
            if (const QString one = v.toString().trimmed(); !one.isEmpty() && !l.contains(one)) l << one;
        return l;
    };
    s.folders = strings("folders");
    static const QRegularExpression eight(QStringLiteral("^[0-9a-f]{8}$"));
    for (const QJsonValue& v : o.value(QLatin1String("commands")).toArray()) {
        const QJsonObject c = v.toObject();
        Command one;
        one.id = c.value(QLatin1String("id")).toString();
        if (!eight.match(one.id).hasMatch() || s.find(one.id)) one.id = newId();
        one.name = c.value(QLatin1String("name")).toString().trimmed();
        one.line = tidy(c.value(QLatin1String("command")).toString());
        if (one.line.isEmpty()) continue;
        if (one.name.isEmpty()) one.name = one.line;
        one.folder = c.value(QLatin1String("folder")).toString().trimmed();
        if (!one.folder.isEmpty() && !s.folders.contains(one.folder)) s.folders << one.folder;
        const QJsonValue asks = c.value(QLatin1String("asks"));
        one.asks = asks.isBool() ? asks.toBool() : !onlyReads(one.line);
        if (!lineProblem(one.line).isEmpty()) one.asks = true;       // (a file somebody changed by hand)
        if (const QJsonObject p = c.value(QLatin1String("schedule")).toObject(); !p.isEmpty()) {
            Plan plan;
            plan.on = p.value(QLatin1String("on")).toBool();
            plan.server = p.value(QLatin1String("server")).toString();
            plan.when = p.value(QLatin1String("when")).toString();
            plan.tell = p.value(QLatin1String("tell")).toString(plan.tell);
            const QJsonObject values = p.value(QLatin1String("values")).toObject();
            for (auto i = values.begin(); i != values.end(); ++i) plan.values.insert(i.key(), i.value().toString());
            plan.line = p.value(QLatin1String("command")).toString();
            plan.told = qint64(p.value(QLatin1String("told")).toDouble());
            if (!plan.server.isEmpty() && !plan.when.isEmpty()) one.plan = plan;
        }
        s.commands << one;
    }
    for (const QString& f : strings("folded"))
        if (s.folders.contains(f)) s.folded << f;
    return s;
}

Command* Store::find(const QString& id)
{
    for (Command& c : commands)
        if (c.id == id) return &c;
    return nullptr;
}

const Command* Store::find(const QString& id) const
{
    for (const Command& c : commands)
        if (c.id == id) return &c;
    return nullptr;
}

QList<Command> Store::in(const QString& folder) const
{
    QList<Command> l;
    for (const Command& c : commands)
        if (c.folder == folder) l << c;
    return l;
}

void Store::move(const QString& id, const QString& folder, const QString& before)
{
    const auto i = std::find_if(commands.cbegin(), commands.cend(), [&id](const Command& c) { return c.id == id; });
    if (i == commands.cend() || id == before || (!folder.isEmpty() && !folders.contains(folder))) return;
    Command c = commands.takeAt(int(i - commands.cbegin()));
    c.folder = folder;
    int at = int(commands.size());
    if (!before.isEmpty())
        for (int n = 0; n < commands.size(); ++n)
            if (commands.at(n).id == before) at = n;
    commands.insert(at, c);
}

void Store::moveFolder(const QString& name, const QString& before)
{
    if (!folders.contains(name) || name == before) return;
    folders.removeAll(name);
    const int at = before.isEmpty() ? -1 : int(folders.indexOf(before));
    folders.insert(at < 0 ? folders.size() : at, name);
}

void Store::renameFolder(const QString& from, const QString& to)
{
    if (from == to || to.isEmpty() || folders.contains(to) || !folders.contains(from)) return;
    folders[folders.indexOf(from)] = to;
    if (const int f = int(folded.indexOf(from)); f >= 0) folded[f] = to;
    for (Command& c : commands)
        if (c.folder == from) c.folder = to;
}

void Store::removeFolder(const QString& name)
{
    folders.removeAll(name);
    folded.removeAll(name);
    for (Command& c : commands)
        if (c.folder == name) c.folder.clear();
}

// ---------------------------------------------------------------------------------------------------------------
// A line of the shell, read letter by letter

namespace {

enum class In { Plain, Single, Double, Ansi, Back, Param, Sub, Round, Sum, Comment };

bool isSpace(QChar c) { return c == QLatin1Char(' ') || c == QLatin1Char('\t'); }

// Letters a terminal would take for a key, and those that turn the line around when it is shown.
bool isHidden(QChar c)
{
    const ushort u = c.unicode();
    return u < 0x20 || (u >= 0x7f && u < 0xa0) || u == 0x2028 || u == 0x2029 || (u >= 0x202a && u <= 0x202e) || (u >= 0x2066 && u <= 0x2069);
}

// Goes along a line and tells for every letter what it stands in. step(i, in, length): `length` letters from i on belong
// together ("\x", "$(").
struct Walk {
    QList<In> in{In::Plain};
    bool wordStart = true;

    int at(const QString& s, int i)                  // how many letters are taken; `in` is what comes after them
    {
        const QChar c = s.at(i), next = i + 1 < s.size() ? s.at(i + 1) : QChar();
        const auto open = [this](In what) { in << what; };
        const auto shut = [this] { if (in.size() > 1) in.removeLast(); };
        const bool start = std::exchange(wordStart, false);
        switch (in.last()) {
        case In::Comment: return 1;
        case In::Single:
            if (c == QLatin1Char('\'')) shut();
            return 1;
        case In::Ansi:
            if (c == QLatin1Char('\\') && !next.isNull()) return 2;
            if (c == QLatin1Char('\'')) shut();
            return 1;
        case In::Back:
            if (c == QLatin1Char('\\') && !next.isNull()) return 2;
            if (c == QLatin1Char('`')) shut();
            return 1;
        case In::Double:
        case In::Sum:
        case In::Param:
        case In::Plain:
        case In::Sub:
        case In::Round: break;
        }
        const bool words = in.last() == In::Plain || in.last() == In::Sub || in.last() == In::Round;
        if (c == QLatin1Char('\\') && !next.isNull()) return 2;
        if (c == QLatin1Char('`')) return open(In::Back), 1;
        if (c == QLatin1Char('$') && next == QLatin1Char('(')) {
            if (i + 2 < s.size() && s.at(i + 2) == QLatin1Char('(')) return open(In::Sum), open(In::Sum), 3;
            open(In::Sub);
            wordStart = true;
            return 2;
        }
        if (c == QLatin1Char('$') && next == QLatin1Char('{')) return open(In::Param), 2;
        if (in.last() == In::Double) {
            if (c == QLatin1Char('"')) shut();
            return 1;
        }
        if (in.last() == In::Sum) {
            if (c == QLatin1Char('(')) open(In::Sum);
            if (c == QLatin1Char(')')) shut();
            return 1;
        }
        if (c == QLatin1Char('$') && next == QLatin1Char('\'') && words) return open(In::Ansi), 2;
        if (c == QLatin1Char('$') && next == QLatin1Char('"')) return open(In::Double), 2;
        if (c == QLatin1Char('\'')) return open(In::Single), 1;
        if (c == QLatin1Char('"')) return open(In::Double), 1;
        if (in.last() == In::Param) {
            if (c == QLatin1Char('}')) shut();
            return 1;
        }
        if (c == QLatin1Char('#') && start) return open(In::Comment), 1;
        if (c == QLatin1Char('(')) open(In::Round);
        if (c == QLatin1Char(')')) shut();
        wordStart = isSpace(c) || QStringLiteral(";|&()<>\n").contains(c);
        return 1;
    }
    bool open() const { return in.last() != In::Plain && in.last() != In::Comment; }
};

// "{Container}" at this place: its name, or nothing. A capital letter first, so that the shell's own braces ({1..9}, ${HOME},
// {{.Names}}, awk's {print}) stay what they are.
QString blankAt(const QString& s, int i)
{
    if (s.at(i) != QLatin1Char('{') || (i > 0 && (s.at(i - 1) == QLatin1Char('$') || s.at(i - 1) == QLatin1Char('{') || s.at(i - 1) == QLatin1Char('\\')))) return {};
    const int end = int(s.indexOf(QLatin1Char('}'), i));
    if (end < 0 || end - i > 32 || end - i < 2) return {};
    const QString name = s.mid(i + 1, end - i - 1);
    if (!name.at(0).isUpper() || name.endsWith(QLatin1Char(' '))) return {};
    for (const QChar c : name)
        if (!c.isLetterOrNumber() && c != QLatin1Char(' ') && c != QLatin1Char('-') && c != QLatin1Char('_')) return {};
    return name;
}

bool isPlainWord(const QString& v)
{
    static const QRegularExpression ok(QStringLiteral(R"(^[A-Za-z0-9_@%+:,./-]+$)"));
    return ok.match(v).hasMatch();
}

}  // namespace

QString tidy(const QString& pasted)
{
    QString s = pasted;
    s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    s.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    s.replace(QChar(0xa0), QLatin1Char(' '));                        // (from a web page: the shell takes it for a letter)
    s = s.trimmed();
    if (s.startsWith(QLatin1String("$ "))) s = s.mid(2).trimmed();
    QString out;
    Walk w;
    for (int i = 0; i < s.size();) {
        const In in = w.in.last();
        const int n = w.at(s, i);
        const QStringView part = QStringView(s).mid(i, n);
        i += n;
        if (part == QLatin1String("\\\n") && in != In::Ansi) {
            while (i < s.size() && isSpace(s.at(i)) && !out.isEmpty() && isSpace(out.back())) ++i;   // (the next line's own spaces)
            w.wordStart = out.isEmpty() || isSpace(out.back());
            continue;
        }
        if (part == QLatin1String("\t") && (in == In::Plain || in == In::Sub || in == In::Round)) out += QLatin1Char(' ');
        else out += part;
    }
    return out;
}

QString lineProblem(const QString& line)
{
    if (line.trimmed().isEmpty()) return QStringLiteral("There is no command yet.");
    if (line.contains(QLatin1Char('\n')) || line.contains(QLatin1Char('\r'))) return QStringLiteral("One line only, so that nothing runs automatically: put “&&” or “;” between its parts.");
    if (std::any_of(line.cbegin(), line.cend(), isHidden)) return QStringLiteral("There is a letter in it that can't be seen or typed. Type the line instead of pasting it.");
    if (line.size() > 8000) return QStringLiteral("It is too long for one line: save it as a script on the server and run that.");
    Walk w;
    int i = 0, last = 1;
    while (i < line.size()) i += last = w.at(line, i);
    if (last == 1 && line.endsWith(QLatin1Char('\\')) && w.in.last() != In::Single && w.in.last() != In::Comment) return QStringLiteral("It ends with a “\\”: the shell would wait for another line.");
    if (!w.open()) return {};
    switch (w.in.last()) {
    case In::Single:
    case In::Double:
    case In::Ansi: return QStringLiteral("A quotation mark in it isn't closed.");
    case In::Back: return QStringLiteral("A “`” in it isn't closed.");
    default: return QStringLiteral("A bracket in it isn't closed.");
    }
}

Pieces taken(const QString& line)
{
    Pieces r;
    Piece now;
    QString word;
    bool have = false;
    const auto endWord = [&] {
        if (have) now.words << word;
        word.clear();
        have = false;
    };
    const auto endPiece = [&] {
        endWord();
        if (!now.words.isEmpty()) r.all << now;
        now = {};
    };
    Walk w;
    for (int i = 0; i < line.size();) {
        const In in = w.in.last();
        if (in != In::Comment && !blankAt(line, i).isEmpty()) {      // stands for one word, whatever comes in
            const int n = int(blankAt(line, i).size()) + 2;
            word += line.mid(i, n);
            have = true;
            w.wordStart = false;
            i += n;
            continue;
        }
        const int n = w.at(line, i);
        const QString part = line.mid(i, n);
        const QChar c = part.at(0);
        i += n;
        if (w.in.last() == In::Comment) {
            continue;
        }
        switch (in) {
        case In::Single:
            if (c != QLatin1Char('\'')) word += part;
            continue;
        case In::Double:
            if (n == 2 && c == QLatin1Char('\\')) word += QStringLiteral("\"\\$`").contains(part.at(1)) ? part.mid(1) : part;
            else if (c == QLatin1Char('$') || c == QLatin1Char('`')) now.open = true, word += part;
            else if (c != QLatin1Char('"')) word += part;
            if (w.in.last() == In::Sub || w.in.last() == In::Sum || w.in.last() == In::Back) r.plain = false;
            continue;
        case In::Plain: break;
        default:                                                     // in $( ), ` `, ${ }: not looked into
            now.open = true;
            word += part;
            continue;
        }
        if (n == 2 && c == QLatin1Char('\\')) {
            word += part.mid(1);
            have = true;
        } else if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            have = true;
        } else if (c == QLatin1Char('$') || c == QLatin1Char('`')) {
            now.open = true;
            have = true;
            word += part;
            if (w.in.last() == In::Sub || w.in.last() == In::Sum || w.in.last() == In::Back) r.plain = false;
        } else if (isSpace(c)) {
            endWord();
        } else if (c == QLatin1Char(';') || c == QLatin1Char('|') || c == QLatin1Char('\n')) {
            if (i < line.size() && c == QLatin1Char('|') && line.at(i) == QLatin1Char('|')) ++i;
            if (i < line.size() && c == QLatin1Char('|') && line.at(i) == QLatin1Char('&')) ++i;
            endPiece();
        } else if (c == QLatin1Char('&')) {
            if (i < line.size() && line.at(i) == QLatin1Char('&')) ++i;
            else r.plain = false;                                    // goes on in the background
            endPiece();
        } else if (c == QLatin1Char('>') || c == QLatin1Char('<')) {
            // Only "2>&1" and ">/dev/null" (with 1, 2 or & before it) write nothing.
            static const QRegularExpression nowhere(QStringLiteral(R"(\G(>>?&[12]|>>?\s*/dev/null|<\s*/dev/null)(?=$|[\s;|&)]))"));
            const auto m = nowhere.match(line, i - 1, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
            if (!m.hasMatch()) {
                r.plain = false;
                endWord();
                continue;
            }
            if (word == QLatin1String("1") || word == QLatin1String("2")) have = false;
            endWord();
            i = int(m.capturedEnd());
            w.wordStart = true;
        } else if (c == QLatin1Char('(') || c == QLatin1Char(')')) {
            r.plain = false;
            endPiece();
        } else {
            if (c == QLatin1Char('*') || c == QLatin1Char('?') || c == QLatin1Char('[') || c == QLatin1Char('~') || c == QLatin1Char('{')) now.open = true;
            word += part;
            have = true;
        }
    }
    endPiece();
    return r;
}

// ---------------------------------------------------------------------------------------------------------------
// Only reading?

namespace {

using Words = QStringList;
bool readsOnly(Words w, bool open);

bool isOption(const QString& w) { return w.startsWith(QLatin1Char('-')) && w.size() > 1; }

// No word of these, also with a value behind it ("--output=x"), nor a short one among others ("-xo").
bool without(const Words& w, const QStringList& longOnes, const QString& letters)
{
    for (const QString& one : w) {
        if (one.startsWith(QLatin1String("--"))) {
            const QString name = one.section(QLatin1Char('='), 0, 0);
            for (const QString& l : longOnes)
                if (name.size() > 2 && l.startsWith(name)) return false;                   // (GNU takes shortened ones too)
        } else if (isOption(one)) {
            for (const QChar c : letters)
                if (one.contains(c)) return false;
        }
    }
    return true;
}

// The first word that isn't an option, if every option before it is one of these.
QString verb(const Words& w, int* at, const QStringList& options = {})
{
    for (int i = 1; i < w.size(); ++i) {
        if (!isOption(w.at(i))) return *at = i, w.at(i);
        if (!options.contains(w.at(i))) return QStringLiteral("?");
    }
    *at = int(w.size());
    return {};
}

bool dockerReads(const Words& w)
{
    int at = 0;
    const QString what = verb(w, &at);
    if (what.isEmpty()) return true;                                 // it only explains itself
    static const QSet<QString> look = {"ps", "logs", "images", "stats", "top", "version", "info", "inspect", "port", "diff", "history", "events"};
    if (look.contains(what)) return true;
    const Words rest = w.mid(at);
    if (what == QLatin1String("compose")) {
        for (int i = 1; i < rest.size(); ++i) {
            const QString one = rest.at(i);
            if (one == QLatin1String("-f") || one == QLatin1String("--file") || one == QLatin1String("-p") || one == QLatin1String("--project-name") || one == QLatin1String("--project-directory")) {
                ++i;
                continue;
            }
            if (one.startsWith(QLatin1String("--file=")) || one.startsWith(QLatin1String("--project-name=")) || one.startsWith(QLatin1String("--project-directory="))) continue;
            if (isOption(one)) return false;
            if (one == QLatin1String("config")) return without(rest.mid(i + 1), {"--output", "--lock-image-digests"}, QStringLiteral("o"));
            static const QSet<QString> looks = {"ps", "logs", "ls", "images", "top", "version", "port", "events", "stats"};
            return looks.contains(one);
        }
        return true;
    }
    int then = 0;
    const QString more = verb(rest, &then);
    static const QHash<QString, QSet<QString>> under = {{"container", {"ls", "ps", "list", "logs", "inspect", "stats", "top", "port", "diff"}},
                                                        {"image", {"ls", "list", "inspect", "history"}},
                                                        {"volume", {"ls", "list", "inspect"}},
                                                        {"network", {"ls", "list", "inspect"}},
                                                        {"system", {"df", "info", "events"}}};
    return under.value(what).contains(more);
}

// Commands that change something with some of their words only.
bool readsWithThese(const QString& name, const Words& w)
{
    const Words rest = w.mid(1);
    int at = 0;
    if (name == QLatin1String("sort")) return without(rest, {"--output", "--compress-program"}, QStringLiteral("o"));
    if (name == QLatin1String("tree")) return without(rest, {"--output"}, QStringLiteral("oR"));
    if (name == QLatin1String("file")) return without(rest, {"--compile"}, QStringLiteral("C"));
    if (name == QLatin1String("uniq")) return std::count_if(rest.cbegin(), rest.cend(), [](const QString& o) { return !isOption(o); }) < 2;
    if (name == QLatin1String("date")) return without(rest, {"--set"}, QStringLiteral("s")) && std::all_of(rest.cbegin(), rest.cend(), [](const QString& o) { return isOption(o) || o.startsWith(QLatin1Char('+')); });
    if (name == QLatin1String("hostname")) return std::all_of(rest.cbegin(), rest.cend(), [](const QString& o) { return QStringList({"-f", "-i", "-I", "-s", "-d", "-A"}).contains(o); });
    if (name == QLatin1String("dmesg")) return without(rest, {"--clear", "--read-clear", "--console-off", "--console-on", "--console-level"}, QStringLiteral("CcDEn"));
    if (name == QLatin1String("sensors")) return without(rest, {"--set"}, QStringLiteral("s"));
    if (name == QLatin1String("lsof")) return true;
    if (name == QLatin1String("ss")) return without(rest, {"--kill"}, QStringLiteral("K"));
    if (name == QLatin1String("blkid")) return without(rest, {"--garbage-collect"}, QStringLiteral("g"));
    if (name == QLatin1String("journalctl"))
        return without(rest, {"--vacuum-size", "--vacuum-time", "--vacuum-files", "--rotate", "--flush", "--relinquish-var", "--smart-relinquish-var", "--sync", "--setup-keys", "--update-catalog", "--cursor-file"}, {});
    if (name == QLatin1String("find")) {
        static const QSet<QString> does = {"-delete", "-exec", "-execdir", "-ok", "-okdir", "-fprint", "-fprint0", "-fprintf", "-fls"};
        return std::none_of(rest.cbegin(), rest.cend(), [](const QString& o) { return does.contains(o); });
    }
    if (name == QLatin1String("mount") || name == QLatin1String("ifconfig") || name == QLatin1String("env") || name == QLatin1String("swapon")) return rest.isEmpty() || rest == QStringList{QStringLiteral("--show")};
    if (name == QLatin1String("crontab") || name == QLatin1String("fdisk") || name == QLatin1String("parted")) return rest == QStringList{QStringLiteral("-l")};
    if (name == QLatin1String("systemctl")) {
        static const QSet<QString> looks = {"status", "list-units", "list-unit-files", "list-timers", "list-sockets", "list-dependencies", "is-active", "is-enabled", "is-failed", "show", "cat"};
        const QString what = verb(w, &at, {"--no-pager", "--user", "--failed", "--all", "-a", "--type=service", "--type=timer", "-l", "--full", "--plain"});
        return what.isEmpty() || looks.contains(what);
    }
    if (name == QLatin1String("service")) return rest == QStringList{QStringLiteral("--status-all")} || (rest.size() == 2 && rest.at(1) == QLatin1String("status"));
    if (name == QLatin1String("docker")) return dockerReads(w);
    if (name == QLatin1String("apt")) return QStringList({"list", "show", "search", "policy"}).contains(rest.value(0));
    if (name == QLatin1String("apt-cache")) return QStringList({"show", "search", "policy", "depends", "rdepends", "madison"}).contains(rest.value(0));
    if (name == QLatin1String("dpkg")) return QStringList({"-l", "-L", "-s", "-S", "--list", "--listfiles", "--status", "--search"}).contains(rest.value(0));
    if (name == QLatin1String("snap") || name == QLatin1String("flatpak")) return QStringList({"list", "info"}).contains(rest.value(0));
    if (name == QLatin1String("dnf") || name == QLatin1String("yum")) return QStringList({"list", "info", "search", "check-update"}).contains(rest.value(0));
    if (name == QLatin1String("smartctl")) {
        static const QSet<QString> ok = {"-H", "-i", "-a", "-x", "-A", "-c", "-j", "--health", "--info", "--all", "--xall", "--attributes", "--capabilities", "--json", "--scan", "--scan-open"};
        for (int i = 0; i < rest.size(); ++i) {
            const QString o = rest.at(i);
            if (o == QLatin1String("-d") || o == QLatin1String("-l") || o == QLatin1String("-n")) ++i;
            else if (isOption(o) && !ok.contains(o) && !o.startsWith(QLatin1String("--device=")) && !o.startsWith(QLatin1String("--log=")) && !o.startsWith(QLatin1String("--nocheck="))) return false;
        }
        return true;
    }
    if (name == QLatin1String("hdparm")) return rest.size() == 2 && QStringList({"-I", "-i", "-C"}).contains(rest.at(0));
    if (name == QLatin1String("mdadm")) return QStringList({"--detail", "-D", "--examine", "-E"}).contains(rest.value(0));
    if (name == QLatin1String("zpool")) return QStringList({"status", "list", "iostat", "history"}).contains(rest.value(0)) && without(rest, {}, QString());
    if (name == QLatin1String("zfs")) return QStringList({"list", "get"}).contains(rest.value(0));
    if (name == QLatin1String("btrfs")) return QStringList({"filesystem", "fi"}).contains(rest.value(0)) && QStringList({"show", "df", "usage"}).contains(rest.value(1));
    if (name == QLatin1String("timedatectl") || name == QLatin1String("hostnamectl")) return rest.isEmpty() || QStringList({"status", "show", "list-timezones"}).contains(rest.value(0));
    if (name == QLatin1String("tailscale")) return QStringList({"status", "ip", "netcheck", "version", "ping"}).contains(rest.value(0));
    if (name == QLatin1String("ufw")) return rest.value(0) == QLatin1String("status");
    if (name == QLatin1String("iptables") || name == QLatin1String("ip6tables")) {
        static const QRegularExpression looks(QStringLiteral("^-[LSnv]+$"));
        return !rest.isEmpty() && std::all_of(rest.cbegin(), rest.cend(), [](const QString& o) { return looks.match(o).hasMatch() || o == QLatin1String("--line-numbers"); });
    }
    if (name == QLatin1String("ip")) {
        const QString what = verb(w, &at, {"-4", "-6", "-br", "-brief", "-c", "-color", "-j", "-p", "-s", "-d"});
        const Words more = w.mid(at + 1);
        return QStringList({"a", "addr", "address", "l", "link", "r", "route", "n", "neigh"}).contains(what)
               && (more.isEmpty() || QStringList({"show", "list", "ls"}).contains(more.at(0)));
    }
    if (name == QLatin1String("command")) return QStringList({"-v", "-V"}).contains(rest.value(0));
    return false;
}

bool readsOnly(Words w, bool open)
{
    // What runs another command: that one counts.
    for (int round = 0; round < 4 && !w.isEmpty(); ++round) {
        const QString first = w.at(0);
        if (first == QLatin1String("sudo")) {
            w.removeFirst();
            while (!w.isEmpty() && (w.at(0) == QLatin1String("-n") || w.at(0) == QLatin1String("--"))) w.removeFirst();
        } else if (first == QLatin1String("time") || first == QLatin1String("LC_ALL=C") || first == QLatin1String("LANG=C")) {
            w.removeFirst();
        } else if (first == QLatin1String("timeout")) {
            static const QRegularExpression time(QStringLiteral("^\\d+[smhd]?$"));
            if (!time.match(w.value(1)).hasMatch()) return false;
            w = w.mid(2);
        } else {
            break;
        }
    }
    if (w.isEmpty() || isOption(w.at(0))) return false;
    QString name = w.at(0);
    for (const char* place : {"/usr/bin/", "/bin/", "/usr/sbin/", "/sbin/"})
        if (name.startsWith(QLatin1String(place))) name = name.mid(int(qstrlen(place)));
    static const QSet<QString> always = {
        "ls", "cat", "head", "tail", "df", "du", "free", "uptime", "who", "w", "whoami", "id", "uname", "ps", "pgrep", "stat", "wc", "grep", "egrep", "fgrep", "zgrep", "cut", "tr",
        "lsblk", "lscpu", "lsusb", "lspci", "lsmod", "findmnt", "nproc", "vmstat", "iostat", "printenv", "echo", "printf", "pwd", "which", "type", "readlink", "realpath", "basename",
        "dirname", "md5sum", "sha1sum", "sha256sum", "cksum", "diff", "cmp", "column", "nl", "tac", "hexdump", "strings", "zcat", "true", "false", "sleep", "getent", "groups", "last",
        "lvs", "vgs", "pvs", "ping", "dig", "nslookup", "host", "less", "more", "man", "htop", "top", "cd", "test", "clear", "history", "arch", "cal", "locale", "nvtop", "iotop"};
    if (always.contains(name)) return name != QLatin1String("history") || w.size() == 1;
    // For these it depends on their words, so all of them have to be known.
    return !open && readsWithThese(name, w);
}

}  // namespace

bool onlyReads(const QString& line)
{
    if (!lineProblem(line).isEmpty()) return false;
    const Pieces p = taken(line);
    if (!p.plain || p.all.isEmpty()) return false;
    return std::all_of(p.all.cbegin(), p.all.cend(), [](const Piece& one) { return readsOnly(one.words, one.open); });
}

bool asksNow(const Command& c, const QString& filled)
{
    if (c.asks) return true;
    return onlyReads(c.line) && !onlyReads(filled);                  // (one the person said is harmless stays so)
}

// ---------------------------------------------------------------------------------------------------------------
// Values in braces

Kind kindOf(const QString& name)
{
    const QString n = name.toLower();
    if (n == QLatin1String("container")) return Kind::Container;
    if (n == QLatin1String("drive") || n == QLatin1String("disk")) return Kind::Drive;
    if (n == QLatin1String("service")) return Kind::Service;
    if (n == QLatin1String("folder") || n == QLatin1String("directory")) return Kind::Folder;
    if (n == QLatin1String("lines")) return Kind::Lines;
    return Kind::Text;
}

QStringList blanks(const QString& line)
{
    QStringList l;
    Walk w;
    for (int i = 0; i < line.size();) {
        if (const QString name = blankAt(line, i); !name.isEmpty() && w.in.last() != In::Comment) {
            if (!l.contains(name)) l << name;
            i += int(name.size()) + 2;
            w.wordStart = false;
            continue;
        }
        i += w.at(line, i);
    }
    return l;
}

QString valueProblem(const QString& name, const QString& value)
{
    if (value.trimmed().isEmpty()) return QStringLiteral("%1 is still empty.").arg(name);
    if (value.contains(QLatin1Char('\n')) || value.contains(QLatin1Char('\r')) || value.contains(QChar(0x2028)) || value.contains(QChar(0x2029)))
        return QStringLiteral("%1 can't have a line break: it would run the line before it is seen.").arg(name);
    if (std::any_of(value.cbegin(), value.cend(), isHidden)) return QStringLiteral("%1 has a letter in it that can't be typed.").arg(name);
    if (kindOf(name) == Kind::Lines) {
        bool ok = false;
        const qlonglong n = value.toLongLong(&ok);
        if (!ok || n < 1 || n > 10000000) return QStringLiteral("%1 is a number, 1 or more.").arg(name);
    }
    return {};
}

QString quoted(const QString& value) { return isPlainWord(value) ? value : shellQuote(value); }

Filled fill(const QString& line, const QMap<QString, QString>& values)
{
    Filled r;
    // Commands that run what they are given as a line of its own: there a quoted word is opened once more.
    bool twice = false;
    for (const Piece& p : taken(line).all)
        for (int i = 0; i < p.words.size(); ++i) {
            const QString w = p.words.at(i).section(QLatin1Char('/'), -1);
            static const QSet<QString> again = {"eval", "ssh", "watch", "su", "parallel", "xargs", "at", "batch"}, shells = {"sh", "bash", "dash", "zsh", "ash", "ksh", "fish"};
            twice = twice || again.contains(w) || (shells.contains(w) && i + 1 < p.words.size());
        }
    Walk w;
    for (int i = 0; i < line.size();) {
        const In in = w.in.last();
        const QString name = in == In::Comment ? QString() : blankAt(line, i);
        if (name.isEmpty()) {
            const int n = w.at(line, i);
            r.line += line.mid(i, n);
            i += n;
            continue;
        }
        const bool start = w.wordStart;
        w.wordStart = false;
        i += int(name.size()) + 2;
        const QString v = values.value(name);
        if (isPlainWord(v)) {
            r.line += v;
            continue;
        }
        if (v.isEmpty()) {                                           // not chosen yet: its braces stay, to be seen
            r.line += QLatin1Char('{') + name + QLatin1Char('}');
            continue;
        }
        if (twice && r.problem.isEmpty()) r.problem = QStringLiteral("In this command only letters, digits and . _ - / can stand for {%1}.").arg(name);
        const bool words = in == In::Plain || in == In::Sub || in == In::Round;
        if (words && start && (v == QLatin1String("~") || v.startsWith(QLatin1String("~/")))) {
            const QString rest = v.mid(2);                           // the home folder is meant: in quotes it would be a letter
            r.line += rest.isEmpty() ? v : QStringLiteral("~/") + quoted(rest);
        } else if (words) {
            r.line += shellQuote(v);
        } else if (in == In::Single) {
            r.line += shellQuote(v).mid(1).chopped(1);
        } else if (in == In::Double) {
            r.line += QLatin1Char('"') + shellQuote(v) + QLatin1Char('"');
        } else {
            r.line += shellQuote(v);
            if (r.problem.isEmpty()) r.problem = QStringLiteral("Where {%1} stands only letters, digits and . _ - / can go.").arg(name);
        }
    }
    return r;
}

}  // namespace core::commands
