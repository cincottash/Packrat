#include "SecretText.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <functional>

namespace core::secrettext {

namespace {

using Re = QRegularExpression;
constexpr auto kAnyCase = Re::CaseInsensitiveOption;
const QString kInAddress = QStringLiteral("password in an address");

// "myApi_KEY-file" -> my, api, key, file
QStringList wordsOf(const QString& name)
{
    QStringList l;
    QString now;
    QChar before;
    for (qsizetype i = 0; i < name.size(); ++i) {
        const QChar c = name.at(i);
        if (!c.isLetterOrNumber()) {
            if (!now.isEmpty()) l << now;
            now.clear();
        } else {
            const bool hump = c.isUpper() && (before.isLower() || before.isDigit() || (before.isUpper() && i + 1 < name.size() && name.at(i + 1).isLower()));
            if (hump && !now.isEmpty()) {
                l << now;
                now.clear();
            }
            now += c.toLower();
        }
        before = c;
    }
    if (!now.isEmpty()) l << now;
    return l;
}

bool isPathLike(const QString& v) { return v.startsWith(QLatin1Char('/')) || v.startsWith(QLatin1String("./")) || v.startsWith(QLatin1String("../")) || v.startsWith(QLatin1Char('~')) || v.startsWith(QLatin1String("${")); }

// ${NAME}, $NAME, ${NAME:?it is missing}: the password itself is somewhere else.
bool isReference(const QString& v)
{
    static const Re re(QStringLiteral(R"(^(?:\$(?:[A-Za-z_]\w*|\{[A-Za-z_]\w*(?::?\?[^}]*|:?-)?\}|\(\w+\)))+$)"));
    return re.match(v).hasMatch();
}

bool isNoSecret(const QString& v)
{
    static const QSet<QString> plain{QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("yes"), QStringLiteral("no"), QStringLiteral("on"), QStringLiteral("off"),
                                     QStringLiteral("null"), QStringLiteral("~"), QStringLiteral("none"), QStringLiteral("{}"), QStringLiteral("[]")};
    const QString t = v.trimmed();
    return t.isEmpty() || plain.contains(t.toLower()) || isReference(t);
}

// Is this value of this name one to leave out? The name decides, but for some the value has a say.
bool isSecret(const QString& name, const QString& value)
{
    if (isNoSecret(value) || value == kLeftOut) return false;
    // credentials=/etc/samba/me: where it is, not what it is. (Only below a usual folder: a password may begin with a / too.)
    static const Re place(QStringLiteral(R"(^/(?:etc|home|root|run|srv|opt|var|mnt|media|usr|config|data|certs?|ssl|app|secrets?)/[\w.\-/]+$)"));
    if (place.match(value).hasMatch()) return false;
    if (isSecretName(name)) return true;
    const QStringList w = wordsOf(name);
    if (w.isEmpty()) return false;
    static const QSet<QString> places{QStringLiteral("file"), QStringLiteral("path"), QStringLiteral("dir"), QStringLiteral("folder")};
    if (places.contains(w.last()) && w.size() > 1 && !isPathLike(value)) return isSecretName(QStringList(w.mid(0, w.size() - 1)).join(QLatin1Char('_')));
    // KEY=9f2c61b7…: long, letters and numbers, neither a path nor words.
    static const Re coded(QStringLiteral(R"(^(?=.*\d)(?=.*[A-Za-z])[A-Za-z0-9+/=_\-]{16,}$)"));
    if (w.size() == 1 && w.first() == QLatin1String("key")) return !isPathLike(value) && coded.match(value).hasMatch();
    // SMTP_AUTH=name:password
    static const Re pair(QStringLiteral(R"(^[^\s:/]+:[^\s/].*$)"));
    if (w.last() == QLatin1String("auth") || w.last() == QLatin1String("login")) return pair.match(value).hasMatch();
    return false;
}

struct Finder {
    Kind kind;
    const QString& text;
    QList<Span> all;

    void add(const QString& key, qsizetype at, qsizetype length, Style style)
    {
        if (length <= 0) return;
        Span s;
        s.key = key;
        s.at = at;
        s.length = length;
        s.style = style;
        all << s;
    }
    void addIf(const QString& key, qsizetype at, qsizetype length, Style style)
    {
        if (length > 0 && isSecret(key, text.mid(at, length))) add(key, at, length, style);
    }

    qsizetype lineEnd(qsizetype at) const
    {
        const qsizetype n = text.indexOf(QLatin1Char('\n'), at);
        return n < 0 ? text.size() : n;
    }
    // The end of a line without its spaces (and the \r of a file from Windows).
    qsizetype trimmedEnd(qsizetype from, qsizetype end) const
    {
        while (end > from && text.at(end - 1).isSpace()) --end;
        return end;
    }
    // Where a value without quotes ends: before " #", or at the line's end.
    qsizetype plainEnd(qsizetype from, qsizetype end) const
    {
        for (qsizetype i = from; i < end; ++i)
            if (text.at(i) == QLatin1Char('#') && i > from && text.at(i - 1).isSpace()) return trimmedEnd(from, i);
        return trimmedEnd(from, end);
    }
    // Behind the opening quote at `at`: where the closing one is. -1: there is none.
    qsizetype quoteEnd(qsizetype at, bool yaml, qsizetype limit) const
    {
        const QChar q = text.at(at);
        for (qsizetype i = at + 1; i < limit; ++i) {
            const QChar c = text.at(i);
            if (c == QLatin1Char('\\') && (q == QLatin1Char('"') || !yaml)) {
                ++i;
                continue;
            }
            if (c != q) continue;
            if (yaml && q == QLatin1Char('\'') && i + 1 < limit && text.at(i + 1) == q) {
                ++i;
                continue;
            }
            return i;
        }
        return -1;
    }
    static Style styleOf(QChar quote) { return quote == QLatin1Char('"') ? Style::Double : Style::Single; }

    // NAME=value, NAME = "value", export NAME='several
    // lines', and the same after a #.
    void assignments()
    {
        static const Re names(QStringLiteral(R"((?:^|\n)[ \t]*(#[#; \t]*|;[ \t]*)?(?:export[ \t]+)?([A-Za-z_][\w.\-]*(?:[ \t]+[\w.\-]+)*)[ \t]*=[ \t]*)"));
        qsizetype at = 0;
        for (;;) {
            const auto m = names.match(text, at);
            if (!m.hasMatch()) return;
            const qsizetype from = m.capturedEnd(), end = lineEnd(from);
            at = qMax(from - 1, m.capturedStart() + 1);
            if (from >= text.size()) return;
            const QString key = m.captured(2);
            const QChar c = text.at(from);
            if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
                qsizetype close = quoteEnd(from, false, m.captured(1).isEmpty() && kind == Kind::Env ? text.size() : end);
                if (close < 0) close = trimmedEnd(from + 1, end);   // (no closing one: to the end of the line)
                addIf(key, from + 1, close - from - 1, styleOf(c));
                at = qMax(at, qMin(close, text.size()));
                continue;
            }
            addIf(key, from, plainEnd(from, end) - from, Style::Plain);
            at = qMax(at, end);
        }
    }

    // YAML, line by line: "NAME: value", "- NAME=value", blocks, values that go on in the next lines.
    void yaml()
    {
        static const Re entry(QStringLiteral(R"re(^([ \t]*)(#[# \t]*)?((?:-[ \t]+)*)("[^"\n]*"|'[^'\n]*'|[^\s#"'\-\[\]{},&*!|>%@][^\n]*?)[ \t]*:(?=[ \t\r]|$))re"));
        static const Re item(QStringLiteral(R"re(^([ \t]*)(#[# \t]*)?-[ \t]+(["']?)([A-Za-z_][\w.\-]*)=)re"));
        static const Re alone(QStringLiteral(R"re(^([ \t]*)(#[# \t]*)?-[ \t]+(["']?)(--?[A-Za-z][\w\-]*)\3[ \t\r]*$)re"));
        static const Re any(QStringLiteral(R"re(^([ \t]*)(#[# \t]*)?-[ \t]+(["']?)(.*?)\3[ \t\r]*$)re"));
        qsizetype at = 0;
        while (at < text.size()) {
            const qsizetype end = lineEnd(at);
            const QString line = text.mid(at, end - at);
            qsizetype next = end + 1;
            if (const auto i = item.match(line); i.hasMatch()) {
                const qsizetype from = at + i.capturedEnd();
                if (const QString q = i.captured(3); !q.isEmpty()) {
                    qsizetype close = quoteEnd(at + i.capturedStart(3), true, i.captured(2).isEmpty() ? text.size() : end);
                    if (close < 0) close = trimmedEnd(from, end);
                    addIf(i.captured(4), from, close - from, styleOf(q.at(0)));
                    next = qMax(next, lineEnd(qMin(close, text.size())) + 1);
                } else {
                    addIf(i.captured(4), from, plainEnd(from, end) - from, Style::Item);
                }
            } else if (const auto a = alone.match(line); a.hasMatch() && isSecretName(a.captured(4))) {
                // "- --token", and in the next line "- the token"
                const qsizetype stop = lineEnd(next);
                if (const auto v = any.match(text.mid(next, qMax<qsizetype>(0, stop - next))); next < text.size() && v.hasMatch() && !v.captured(4).startsWith(QLatin1Char('-'))) {
                    const QString q = v.captured(3);
                    addIf(a.captured(4), next + v.capturedStart(4), v.capturedLength(4), q.isEmpty() ? Style::Item : styleOf(q.at(0)));
                    next = stop + 1;
                }
            } else if (const auto e = entry.match(line); e.hasMatch()) {
                next = qMax(next, value(e, at, end));
            }
            at = next;
        }
    }
    // The value of an entry. Gives where the next line to look at begins.
    qsizetype value(const QRegularExpressionMatch& e, qsizetype at, qsizetype end)
    {
        QString key = e.captured(4);
        if (key.size() >= 2 && (key.startsWith(QLatin1Char('"')) || key.startsWith(QLatin1Char('\'')))) key = key.mid(1, key.size() - 2);
        const qsizetype indent = e.capturedLength(1) + e.capturedLength(2) + e.capturedLength(3);
        const bool comment = !e.captured(2).isEmpty();
        qsizetype from = at + e.capturedEnd();
        const auto skip = [&] { while (from < end && (text.at(from) == QLatin1Char(' ') || text.at(from) == QLatin1Char('\t'))) ++from; };
        skip();
        while (from < end && (text.at(from) == QLatin1Char('!') || text.at(from) == QLatin1Char('&'))) {   // a tag, a name for later
            while (from < end && !text.at(from).isSpace()) ++from;
            skip();
        }
        const auto indentOf = [&](qsizetype line, qsizetype stop) {
            qsizetype n = 0;
            while (line + n < stop && (text.at(line + n) == QLatin1Char(' ') || text.at(line + n) == QLatin1Char('\t'))) ++n;
            return n;
        };
        if (from >= trimmedEnd(at, end) || text.at(from) == QLatin1Char('#')) {
            // A list of them: "api_keys:" and "- …" below. (Compose's own "secrets:" has names.)
            if (comment || !isSecretName(key) || key == QLatin1String("secrets")) return 0;
            static const Re one(QStringLiteral(R"re(^[ \t]*-[ \t]+(["']?)([^\s"'].*?)\1[ \t\r]*$)re"));
            qsizetype line = end + 1;
            while (line < text.size()) {
                const qsizetype stop = lineEnd(line);
                const auto m = one.match(text.mid(line, stop - line));
                if (!m.hasMatch() || indentOf(line, stop) < e.capturedLength(1) || m.captured(2).contains(QLatin1String(": "))) break;
                addIf(key, line + m.capturedStart(2), m.capturedLength(2), m.captured(1).isEmpty() ? Style::Plain : styleOf(m.captured(1).at(0)));
                line = stop + 1;
            }
            return line;
        }
        const QChar c = text.at(from);
        if (c == QLatin1Char('*') || c == QLatin1Char('{') || c == QLatin1Char('[')) return 0;   // a name from before; what is in brackets: inside()
        static const Re block(QStringLiteral(R"re(^[|>][+\-\d]*[ \t]*(?:#.*)?\r?$)re"));
        if (!comment && block.match(text.mid(from, end - from)).hasMatch()) {
            qsizetype line = end + 1, first = -1, last = -1;
            while (line < text.size()) {
                const qsizetype stop = lineEnd(line), in = indentOf(line, stop);
                if (trimmedEnd(line, stop) > line + in || trimmedEnd(line, stop) > line) {
                    if (in <= e.capturedLength(1)) break;
                    if (first < 0) first = line + in;
                    last = trimmedEnd(line, stop);
                }
                line = stop + 1;
            }
            if (first >= 0) addIf(key, first, last - first, Style::Block);
            return isSecretName(key) ? line : 0;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            qsizetype close = quoteEnd(from, true, comment ? end : text.size());
            if (close < 0) close = trimmedEnd(from + 1, end);
            addIf(key, from + 1, close - from - 1, styleOf(c));
            return lineEnd(qMin(close, text.size())) + 1;
        }
        // Without quotes it may go on in the next lines, further in.
        qsizetype stop = plainEnd(from, end), line = end + 1;
        while (!comment && line < text.size()) {
            const qsizetype to = lineEnd(line), in = indentOf(line, to), last = trimmedEnd(line, to);
            if (last <= line + in || in <= indent || text.at(line + in) == QLatin1Char('#')) break;
            stop = plainEnd(line + in, to);
            line = to + 1;
        }
        addIf(key, from, stop - from, Style::Plain);
        return line;
    }

    void each(const Re& re, const std::function<void(const QRegularExpressionMatch&)>& f)
    {
        auto it = re.globalMatch(text);
        while (it.hasNext()) f(it.next());
    }

    // Anywhere in a line, whatever the file is.
    void inside()
    {
        // "NAME=va lue", in brackets or behind a command
        static const Re quotedPair(QStringLiteral(R"re((["'])([A-Za-z_][\w.\-]*)=((?:(?!\1)[^\\\n]|\\.)*)\1)re"));
        each(quotedPair, [&](const auto& m) { addIf(m.captured(2), m.capturedStart(3), m.capturedLength(3), styleOf(m.captured(1).at(0))); });
        // name=value, name="value": options of a command or a mount, the end of an address
        static const Re pair(QStringLiteral(R"re((?<![\w.])(-{0,2}[A-Za-z_][\w.\-]*)=(?:"((?:[^"\\\n]|\\.)*)"|'([^'\n]*)'))re"));
        each(pair, [&](const auto& m) {
            const int g = m.capturedStart(2) >= 0 ? 2 : 3;
            addIf(m.captured(1), m.capturedStart(g), m.capturedLength(g), g == 2 ? Style::Double : Style::Single);
        });
        // (by itself, for those inside of quotes: url="https://…&token=abc")
        static const Re bare(QStringLiteral(R"re((?<![\w.])(-{0,2}[A-Za-z_][\w.\-]*)=((?:\$\{[^}\n]*\}|[^\s"',;&)\]}<>])+))re"));
        each(bare, [&](const auto& m) { addIf(m.captured(1), m.capturedStart(2), m.capturedLength(2), Style::Inline); });
        // "name": "value" (JSON), {name: value, …}
        static const Re quotedName(QStringLiteral(R"re((["'])([\w.\- ]+)\1[ \t]*:[ \t]*(?:"((?:[^"\\\n]|\\.)*)"|'([^'\n]*)'|([^\s"',{}\[\]][^\n,}\]]*)))re"));
        const auto entry = [&](const QRegularExpressionMatch& m) {
            const int g = m.capturedStart(3) >= 0 ? 3 : m.capturedStart(4) >= 0 ? 4 : 5;
            const qsizetype from = m.capturedStart(g);
            addIf(m.captured(2), from, g == 5 ? trimmedEnd(from, from + m.capturedLength(g)) - from : m.capturedLength(g), g == 3 ? Style::Double : g == 4 ? Style::Single : Style::Inline);
        };
        each(quotedName, entry);
        static const Re flowName(QStringLiteral(R"re(([{,])[ \t]*([\w.\-]+)[ \t]*:[ \t]+(?:"((?:[^"\\\n]|\\.)*)"|'([^'\n]*)'|([^\s"',{}\[\]][^\n,}\]]*)))re"));
        if (kind == Kind::Yaml) each(flowName, entry);
        // --token abc, "--token", "abc"
        static const Re option(QStringLiteral(R"re((?<![\w\-])(--?[A-Za-z][\w\-]*)(?:["'][ \t]*,[ \t]*["']|[ \t]+["']?)([^\s"',\]\-][^\s"',\]]*))re"));
        each(option, [&](const auto& m) { addIf(m.captured(1), m.capturedStart(2), m.capturedLength(2), Style::Inline); });
        // <ApiKey>abc</ApiKey>
        static const Re tag(QStringLiteral(R"re(<([\w:.\-]+)(?:[ \t][^<>\n]*)?>([^<>]+)</\1>)re"));
        each(tag, [&](const auto& m) { addIf(m.captured(1), m.capturedStart(2), m.capturedLength(2), Style::Inline); });
        // proxy_set_header X-Api-Key abc;
        static const Re header(QStringLiteral(R"re(\b(?:proxy_set_header|add_header|set|env)[ \t]+\$?([\w\-]+)[ \t]+(?:"([^"\n]*)"|'([^'\n]*)'|([^\s;"']+))[ \t]*;)re"));
        each(header, [&](const auto& m) {
            const int g = m.capturedStart(2) >= 0 ? 2 : m.capturedStart(3) >= 0 ? 3 : 4;
            if (!m.captured(g).startsWith(QLatin1Char('$'))) addIf(m.captured(1), m.capturedStart(g), m.capturedLength(g), g == 2 ? Style::Double : g == 3 ? Style::Single : Style::Inline);
        });
        static const Re bearer(QStringLiteral(R"re(\b(Bearer|Basic)[ \t]+([A-Za-z0-9+/=._\-]{8,}))re"), kAnyCase);
        each(bearer, [&](const auto& m) { add(QStringLiteral("Authorization"), m.capturedStart(2), m.capturedLength(2), Style::Inline); });

        // scheme://name:password@host
        static const Re address(QStringLiteral(R"re(\b([a-z][a-z0-9+.\-]*)://([^\s"'<>]+))re"), kAnyCase);
        each(address, [&](const auto& m) {
            const QString rest = m.captured(2), scheme = m.captured(1).toLower();
            const qsizetype base = m.capturedStart(2), slash = rest.indexOf(QLatin1Char('/'));
            qsizetype sign = rest.left(slash < 0 ? rest.size() : slash).lastIndexOf(QLatin1Char('@'));
            const qsizetype colon = rest.indexOf(QLatin1Char(':'));
            if (sign < 0) {   // a / in the password itself (and not host:8080/path@2)
                static const Re port(QStringLiteral(R"re(^\d+(?:/|$))re"));
                const qsizetype far = rest.lastIndexOf(QLatin1Char('@'));
                if (far < 0 || colon < 0 || colon > far || (slash >= 0 && colon > slash) || port.match(rest.mid(colon + 1)).hasMatch()) return;
                sign = far;
            }
            if (colon >= 0 && colon < sign) {
                const QString pass = rest.mid(colon + 1, sign - colon - 1);
                if (!isNoSecret(pass)) add(kInAddress, base + colon + 1, pass.size(), Style::Inline);
                return;
            }
            static const QSet<QString> named{QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("ssh"), QStringLiteral("sftp"), QStringLiteral("ftp"), QStringLiteral("git"),
                                             QStringLiteral("smb"), QStringLiteral("rsync"), QStringLiteral("mongodb"), QStringLiteral("postgres"), QStringLiteral("postgresql"), QStringLiteral("mysql")};
            const QString who = rest.left(sign);   // (telegram://token@…: no name but the token)
            if (!isNoSecret(who) && (!named.contains(scheme) || who.size() >= 20)) add(kInAddress, base, who.size(), Style::Inline);
        });
        static const Re hooks(QStringLiteral(R"re((?:discord(?:app)?\.com/api/webhooks/\d+/|hooks\.slack\.com/services/|api\.telegram\.org/bot)([\w:\-/]+))re"), kAnyCase);
        each(hooks, [&](const auto& m) { add(QStringLiteral("webhook"), m.capturedStart(1), m.capturedLength(1), Style::Inline); });

        // What gives itself away: the tokens of known services, and passwords as web servers keep them.
        static const Re known(QStringLiteral(R"re(\b(?:gh[pousr]_[A-Za-z0-9]{20,}|github_pat_\w{20,}|glpat-[\w\-]{16,}|xox[abeprs]-[\w\-]{10,}|tskey-[\w\-]{10,}|AKIA[0-9A-Z]{16}|sk-[\w\-]{20,}|hf_[A-Za-z0-9]{20,}|claim-[\w\-]{16,}|eyJ[\w\-]{10,}\.eyJ[\w\-]{10,}\.[\w\-]+))re"));
        each(known, [&](const auto& m) { add(QStringLiteral("token"), m.capturedStart(), m.capturedLength(), Style::Inline); });
        static const Re hashed(QStringLiteral(R"re(:(\${1,2}(?:apr1|2[abxy]|5|6|y)\${1,2}[^\s"',:]+|\{SHA\}[\w+/=]+))re"));
        each(hashed, [&](const auto& m) { add(QStringLiteral("password"), m.capturedStart(1), m.capturedLength(1), Style::Inline); });

        // mysql -psecret, curl -u name:secret, redis-cli -a secret
        static const Re tools(QStringLiteral(R"re(\b(mysql\w*|mariadb[\w\-]*|curl|wget|redis-cli|sshpass|smbclient)\b[^\n]*)re"));
        each(tools, [&](const auto& m) {
            const QString tool = m.captured(1), line = m.captured();
            static const Re glued(QStringLiteral(R"re((?<=[\s"'])-p([^\s"',\]]+))re")), user(QStringLiteral(R"re((?<=[\s"'])(?:-u|-U|--user)(?:["'][ \t]*,[ \t]*["']|[ \t]*["']?)[^\s"',:%]+[:%]([^\s"',\]]+))re"));
            static const Re after(QStringLiteral(R"re((?<=[\s"'])-a(?:["'][ \t]*,[ \t]*["']|[ \t]+["']?)([^\s"',\]]+))re"));
            const Re& re = tool.startsWith(QLatin1String("my")) || tool.startsWith(QLatin1String("maria")) || tool == QLatin1String("sshpass") ? glued : tool == QLatin1String("redis-cli") ? after : user;
            auto it = re.globalMatch(line);
            while (it.hasNext()) {
                const auto o = it.next();
                if (!isNoSecret(o.captured(1))) add(QStringLiteral("password of %1").arg(tool), m.capturedStart() + o.capturedStart(1), o.capturedLength(1), Style::Inline);
            }
        });

        static const Re pem(QStringLiteral(R"re(-----BEGIN [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----.*?(?:-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----|$(?![\s\S])))re"), Re::DotMatchesEverythingOption);
        each(pem, [&](const auto& m) { add(QStringLiteral("private key"), m.capturedStart(), m.capturedLength(), m.captured().contains(QLatin1Char('\n')) ? Style::Block : Style::Inline); });
    }

    // Marks that stand in the file already (one that was put back without its password): they are left out, too.
    void marksThere()
    {
        for (qsizetype at = text.indexOf(kLeftOut); at >= 0; at = text.indexOf(kLeftOut, at + kLeftOut.size())) add(QStringLiteral("password"), at, kLeftOut.size(), Style::Inline);
    }

    QList<Span> done()
    {
        // The one that begins first counts, of two at one place the longer one; what reaches over its end is taken along.
        std::stable_sort(all.begin(), all.end(), [](const Span& a, const Span& b) { return a.at != b.at ? a.at < b.at : a.length > b.length; });
        QList<Span> l;
        for (const Span& s : std::as_const(all)) {
            if (!l.isEmpty() && s.at < l.last().at + l.last().length) {
                l.last().length = qMax(l.last().at + l.last().length, s.at + s.length) - l.last().at;
                continue;
            }
            l << s;
        }
        QHash<QString, int> seen;
        for (Span& s : l) s.n = seen[s.key]++;
        return l;
    }
};

bool isTame(const QString& v)   // the same in every kind of file, with and without quotes
{
    static const Re re(QStringLiteral(R"re(^[A-Za-z0-9_\-./+=@%]+$)re"));
    static const Re odd(QStringLiteral(R"re(^(?:[\-+.=@%/].*|0[xob].*|[\d.]+(?:[eE][+\-]?\d+)?)$)re"));
    return re.match(v).hasMatch() && !odd.match(v).hasMatch() && !isNoSecret(v);
}

}  // namespace

Kind kindOf(const QString& path)
{
    const QString name = path.section(QLatin1Char('/'), -1).toLower();
    const auto ends = [&name](std::initializer_list<const char*> l) { return std::any_of(l.begin(), l.end(), [&](const char* e) { return name.endsWith(QLatin1String(e)); }); };
    if (ends({".yml", ".yaml"})) return Kind::Yaml;
    if (ends({".json"})) return Kind::Json;
    if (ends({".service", ".timer", ".mount", ".socket", ".path"})) return Kind::Unit;
    if (name.startsWith(QLatin1String(".env")) || ends({".env"})) return Kind::Env;
    return Kind::Conf;
}

bool isSecretName(const QString& name)
{
    const QStringList w = wordsOf(name);
    if (w.isEmpty() || name == QLatin1String("PWD") || name == QLatin1String("OLDPWD")) return false;
    const QString joined = w.join(QString()), last = w.last();
    // What a password is about, not the password.
    static const QSet<QString> about{
        QStringLiteral("file"), QStringLiteral("path"), QStringLiteral("dir"), QStringLiteral("folder"), QStringLiteral("url"), QStringLiteral("uri"), QStringLiteral("host"), QStringLiteral("port"),
        QStringLiteral("name"), QStringLiteral("user"), QStringLiteral("username"), QStringLiteral("length"), QStringLiteral("len"), QStringLiteral("size"), QStringLiteral("min"), QStringLiteral("max"),
        QStringLiteral("ttl"), QStringLiteral("expiry"), QStringLiteral("expires"), QStringLiteral("expiration"), QStringLiteral("timeout"), QStringLiteral("days"), QStringLiteral("hours"),
        QStringLiteral("minutes"), QStringLiteral("seconds"), QStringLiteral("lifetime"), QStringLiteral("enabled"), QStringLiteral("disabled"), QStringLiteral("required"), QStringLiteral("policy"),
        QStringLiteral("type"), QStringLiteral("method"), QStringLiteral("algorithm"), QStringLiteral("prefix"), QStringLiteral("header"), QStringLiteral("authentication"), QStringLiteral("sync"),
        QStringLiteral("program"), QStringLiteral("chat"), QStringLiteral("server"), QStringLiteral("backend"), QStringLiteral("level"), QStringLiteral("hint"), QStringLiteral("reset"), QStringLiteral("filename")};
    if (about.contains(last)) return false;
    static const QSet<QString> words{
        QStringLiteral("password"), QStringLiteral("passwords"), QStringLiteral("passwd"), QStringLiteral("passwort"), QStringLiteral("passphrase"), QStringLiteral("pass"), QStringLiteral("pwd"),
        QStringLiteral("pw"), QStringLiteral("psk"), QStringLiteral("secret"), QStringLiteral("secrets"), QStringLiteral("token"), QStringLiteral("tokens"), QStringLiteral("credential"),
        QStringLiteral("credentials"), QStringLiteral("creds"), QStringLiteral("claim"), QStringLiteral("salt"), QStringLiteral("otp"), QStringLiteral("totp"), QStringLiteral("webhook"),
        QStringLiteral("webhooks"), QStringLiteral("htpasswd"), QStringLiteral("dsn"), QStringLiteral("pin"), QStringLiteral("cookie")};
    if (std::any_of(w.cbegin(), w.cend(), [](const QString& one) { return words.contains(one); })) return true;
    for (const char* part : {"password", "passwd", "passphrase", "secret", "apikey", "accesskey", "privatekey", "presharedkey", "authkey", "encryptionkey", "masterkey", "signingkey", "licensekey",
                             "basicauth", "requirepass", "masterauth", "authtoken", "accesstoken", "webhook"})
        if (joined.contains(QLatin1String(part)) && !joined.contains(QLatin1String("publickey"))) return true;
    static const QSet<QString> open{QStringLiteral("public"), QStringLiteral("pub"), QStringLiteral("hot"), QStringLiteral("sort"), QStringLiteral("primary"), QStringLiteral("foreign"), QStringLiteral("shortcut"), QStringLiteral("host")};
    if ((last == QLatin1String("key") || last == QLatin1String("keys")) && w.size() > 1 && std::none_of(w.cbegin(), w.cend(), [](const QString& one) { return open.contains(one); })) return true;
    return joined.size() > 5 && joined.endsWith(QLatin1String("pass")) && !joined.endsWith(QLatin1String("bypass")) && !joined.endsWith(QLatin1String("compass"));
}

QList<Span> find(Kind kind, const QString& text)
{
    Finder f{kind, text, {}};
    if (kind == Kind::Yaml) f.yaml();
    else if (kind != Kind::Json) f.assignments();
    f.inside();
    f.marksThere();
    return f.done();
}

Without leaveOut(Kind kind, const QString& text)
{
    Without w;
    qsizetype at = 0;
    for (const Span& s : find(kind, text)) {
        w.text += QStringView(text).mid(at, s.at - at);
        w.text += kLeftOut;
        w.left << Left{s.key, s.n, s.style};
        at = s.at + s.length;
    }
    w.text += QStringView(text).mid(at);
    return w;
}

qsizetype marks(const QString& text) { return text.count(kLeftOut); }

std::optional<QString> putBack(const QString& text, const QStringList& written)
{
    if (marks(text) != written.size()) return std::nullopt;
    QString s;
    qsizetype at = 0;
    for (const QString& w : written) {
        const qsizetype mark = text.indexOf(kLeftOut, at);
        s += QStringView(text).mid(at, mark - at);
        s += w;
        at = mark + kLeftOut.size();
    }
    return s + text.mid(at);
}

Values::Values(Kind kind, const QString& text)
{
    for (const Span& s : find(kind, text))
        if (const QString v = text.mid(s.at, s.length); !v.contains(kLeftOut)) m_all.insert({s.key, s.n}, Written{v, s.style});
}

std::optional<QString> Values::of(const Left& l) const
{
    const auto it = m_all.constFind({l.key, l.n});
    if (it == m_all.cend()) return std::nullopt;
    if (it->style == l.style || isTame(it->text)) return it->text;
    return std::nullopt;
}

std::optional<QString> write(const QString& typed, const Left& l, Kind kind, bool compose, QString* why)
{
    const auto no = [why](const QString& text) -> std::optional<QString> {
        if (why) *why = text;
        return std::nullopt;
    };
    if (typed.isEmpty()) return no(QStringLiteral("Type the password."));
    if (typed.contains(QLatin1Char('\n')) || typed.contains(QLatin1Char('\r'))) return no(QStringLiteral("It can't have more than one line."));
    if (typed.contains(kLeftOut)) return no(QStringLiteral("This is only the mark that stands in its place."));
    if (l.key == kInAddress) return QString::fromLatin1(QUrl::toPercentEncoding(typed));
    if (isTame(typed)) return typed;
    QString v = typed;
    const bool yaml = kind == Kind::Yaml;
    if (yaml && compose) v.replace(QLatin1Char('$'), QLatin1String("$$"));
    if (kind == Kind::Unit) v.replace(QLatin1Char('%'), QLatin1String("%%"));
    switch (l.style) {
    case Style::Double:
        v.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('"'), QLatin1String("\\\""));
        if (kind == Kind::Env) v.replace(QLatin1Char('$'), QLatin1String("\\$"));
        return v;
    case Style::Single:
        if (yaml) return v.replace(QLatin1Char('\''), QLatin1String("''"));
        if (v.contains(QLatin1Char('\''))) return no(QStringLiteral("It has a ' in it, which can't stand at this place in the file. Change the file manually."));
        return v;
    case Style::Block: return v;
    case Style::Plain:
        if (yaml) return QLatin1Char('\'') + v.replace(QLatin1Char('\''), QLatin1String("''")) + QLatin1Char('\'');
        if (kind == Kind::Env) {
            if (!v.contains(QLatin1Char('\''))) return QLatin1Char('\'') + v + QLatin1Char('\'');
            return QLatin1Char('"') + v.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('"'), QLatin1String("\\\"")).replace(QLatin1Char('$'), QLatin1String("\\$")) + QLatin1Char('"');
        }
        if (v.trimmed() != v || v.contains(QLatin1Char('#')) || v.contains(QLatin1Char(';')) || v.startsWith(QLatin1Char('"')) || v.startsWith(QLatin1Char('\''))) break;
        return v;
    case Style::Item:
        if (v.trimmed() != v || v.contains(QLatin1String(" #")) || v.contains(QLatin1String(": ")) || v.endsWith(QLatin1Char(':'))) break;
        return v;
    case Style::Inline: {
        static const Re risky(QStringLiteral(R"re([\s"'`#;,&?*!\\$(){}\[\]<>|])re"));
        if (risky.match(typed).hasMatch()) break;
        return v;
    }
    }
    return no(QStringLiteral("It has signs in it that can't stand at this place in the file. Change the file manually."));
}

static QJsonValue without(const QJsonValue& v, const QString& name, int* n)
{
    if (v.isObject()) {
        QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) it.value() = without(it.value(), it.key(), n);
        return o;
    }
    if (v.isArray()) {
        QJsonArray a = v.toArray();
        for (auto&& one : a) one = without(one, name, n);
        return a;
    }
    if (v.isString() && !v.toString().isEmpty()) {
        const QString s = v.toString();
        static const QSet<QString> also{QStringLiteral("dns_provider_credentials"), QStringLiteral("certificate_key"), QStringLiteral("intermediate_certificate")};
        if (also.contains(name) || (isSecretName(name) && !isNoSecret(s))) {
            if (n) ++*n;
            return QString(kLeftOut);
        }
        const Without w = leaveOut(Kind::Conf, s);           // (lines of its own for Nginx: "advanced_config")
        if (n) *n += int(w.left.size());
        return w.text;
    }
    return v;
}

QByteArray leaveOutOfJson(const QByteArray& json, int* howMany)
{
    const QJsonDocument d = QJsonDocument::fromJson(json);
    if (d.isArray()) return QJsonDocument(without(d.array(), {}, howMany).toArray()).toJson();
    if (d.isObject()) return QJsonDocument(without(d.object(), {}, howMany).toObject()).toJson();
    return {};
}

}  // namespace core::secrettext
