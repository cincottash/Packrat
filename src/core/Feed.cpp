#include "Feed.h"

#include "TorrentSearch.h"

#include <QCryptographicHash>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>
#include <QUrlQuery>
#include <QXmlStreamReader>

#include <limits>

namespace core::feed {

namespace {

inline QString q(const char* s) { return QString::fromLatin1(s); }

QString plainHash(const QString& text)
{
    const QString h = text.trimmed().toLower();
    static const QRegularExpression hex(q("^[0-9a-f]{40}$"));
    if (hex.match(h).hasMatch()) return h;
    static const QRegularExpression base32(q("^[a-z2-7]{32}$"));
    return base32.match(h).hasMatch() ? core::search::parseMagnet(q("magnet:?xt=urn:btih:") + h).hash : QString();
}

QString shortId(const QString& text) { return QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex().left(16)); }

bool isWeb(const QString& s) { return s.startsWith(q("http://"), Qt::CaseInsensitive) || s.startsWith(q("https://"), Qt::CaseInsensitive); }
bool isMagnet(const QString& s) { return s.startsWith(q("magnet:"), Qt::CaseInsensitive); }

// "&amp;" and the like that was written twice, tags and line breaks: a title is one line of plain words.
QString plain(QString s)
{
    static const QRegularExpression tags(q("<[^<>]{1,200}>"));
    if (s.contains(QLatin1Char('<'))) s.remove(tags);
    s.replace(q("&amp;"), q("&")).replace(q("&quot;"), q("\"")).replace(q("&#39;"), q("'")).replace(q("&apos;"), q("'"));
    return s.simplified().left(500);
}

// What an entry says about itself, collected in whatever order it comes.
struct Raw {
    QString title, guid, link, page, magnet, file, hash, about;
    qint64 bytes = -1, length = -1;
    QDateTime when;
    int seeds = -1;
};

void takeLink(Raw& r, const QString& link, const QString& type, qint64 length)
{
    const QString l = link.trimmed();
    if (l.isEmpty()) return;
    if (isMagnet(l)) {
        if (r.magnet.isEmpty()) r.magnet = l;
    } else if (type.contains(q("bittorrent"), Qt::CaseInsensitive) || QUrl(l).path().endsWith(q(".torrent"), Qt::CaseInsensitive)) {
        if (r.file.isEmpty()) r.file = l;
    } else if (!type.isEmpty() && !type.contains(q("octet-stream"))) {
        return;                                             // a picture, a sound: not what is looked for
    } else if (r.link.isEmpty()) {
        r.link = l;
    }
    if (length > r.length) r.length = length;
}

Entry finish(const Raw& r, const QUrl& from)
{
    Entry e;
    e.title = plain(r.title);
    const auto whole = [&from](const QString& l) {
        if (l.isEmpty() || isMagnet(l)) return l;
        const QUrl u = from.isValid() ? from.resolved(QUrl(l)) : QUrl(l);
        return isWeb(u.toString()) ? u.toString(QUrl::FullyEncoded) : QString();
    };
    const core::search::Magnet m = core::search::parseMagnet(r.magnet);
    e.hash = plainHash(r.hash);
    if (e.hash.isEmpty()) e.hash = plainHash(m.hash);
    if (!m.hash.isEmpty()) e.link = r.magnet;
    if (e.link.isEmpty()) e.link = whole(!r.file.isEmpty() ? r.file : r.link);
    if (e.link.isEmpty() && !e.hash.isEmpty()) e.link = q("magnet:?xt=urn:btih:") + e.hash + q("&dn=") + QString::fromLatin1(QUrl::toPercentEncoding(e.title));
    e.page = whole(!r.page.isEmpty() ? r.page : isWeb(r.guid) ? r.guid : r.link);
    if (e.page == e.link) e.page.clear();
    if (e.title.isEmpty()) e.title = plain(m.name);
    e.bytes = r.bytes > 0 ? r.bytes : r.length > 1024 * 1024 ? r.length : m.bytes > 0 ? m.bytes : -1;   // (many write the size of the .torrent file there, or 0)
    if (e.bytes <= 0) {
        static const QRegularExpression said(q("\\bsize\\b\\W{0,12}([0-9][0-9.,]*\\s*[KMGT]i?B)\\b"), QRegularExpression::CaseInsensitiveOption);
        const auto in = said.match(plain(r.about));
        e.bytes = in.hasMatch() ? sizeOf(in.captured(1)) : -1;
    }
    e.when = r.when;
    e.seeds = r.seeds;
    const QString own = !r.guid.trimmed().isEmpty() ? r.guid.trimmed() : !e.hash.isEmpty() ? e.hash : !e.link.isEmpty() ? e.link : e.title;
    e.id = shortId(own);
    return e;
}

// One <item> or <entry>, from its beginning to its end. The names count without what stands before the colon: every
// program has its own there ("torrent:infoHash", "nyaa:infoHash", "torznab:attr").
Raw readEntry(QXmlStreamReader& x)
{
    Raw r;
    int depth = 1;
    while (!x.atEnd() && depth > 0) {
        x.readNext();
        if (x.isEndElement()) {
            --depth;
            continue;
        }
        if (!x.isStartElement()) continue;
        ++depth;
        const QString full = x.qualifiedName().toString().toLower(), name = full.section(QLatin1Char(':'), -1);
        const QXmlStreamAttributes a = x.attributes();
        const auto attribute = [&a](const char* n) {
            for (const QXmlStreamAttribute& one : a)
                if (one.qualifiedName().compare(QLatin1String(n), Qt::CaseInsensitive) == 0) return one.value().toString();
            return QString();
        };
        const auto text = [&x, &depth] {
            --depth;                                        // (it reads the end of the element too)
            return x.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
        };
        if (name == q("title")) {
            const QString t = text();
            if (r.title.isEmpty() || full == q("title")) r.title = t;
        } else if (name == q("guid") || full == q("id")) {
            r.guid = text();
        } else if (full == q("link") || full == q("atom:link")) {
            const QString href = attribute("href"), rel = attribute("rel").toLower();
            if (href.isEmpty()) takeLink(r, text(), QString(), -1);
            else if (rel == q("enclosure")) takeLink(r, href, attribute("type").isEmpty() ? q("application/x-bittorrent") : attribute("type"), attribute("length").toLongLong());
            else if (rel.isEmpty() || rel == q("alternate")) isMagnet(href) ? takeLink(r, href, QString(), -1) : void(r.link.isEmpty() ? r.link = href : r.link);
        } else if (name == q("enclosure")) {
            takeLink(r, attribute("url"), attribute("type").isEmpty() ? q("application/x-bittorrent") : attribute("type"), attribute("length").toLongLong());
        } else if (name == q("magneturi") || name == q("magnet")) {
            takeLink(r, text(), QString(), -1);
        } else if (name == q("infohash")) {
            r.hash = text();
        } else if (name == q("contentlength") || name == q("size")) {
            const qint64 b = sizeOf(text());
            if (b > 0) r.bytes = b;
        } else if (name == q("seeds") || name == q("seeders")) {
            bool ok = false;
            const int n = text().toInt(&ok);
            if (ok) r.seeds = n;
        } else if (name == q("attr")) {                     // Jackett, Prowlarr: <torznab:attr name="size" value="..."/>
            const QString n = attribute("name").toLower(), v = attribute("value");
            if (n == q("size") && sizeOf(v) > 0) r.bytes = sizeOf(v);
            else if (n == q("infohash")) r.hash = v;
            else if (n == q("magneturl")) takeLink(r, v, QString(), -1);
            else if (n == q("seeders")) r.seeds = v.toInt();
        } else if (name == q("pubdate") || name == q("published") || name == q("date")) {
            r.when = dateOf(text());
        } else if (name == q("updated")) {
            const QDateTime t = dateOf(text());
            if (!r.when.isValid()) r.when = t;
        } else if (full == q("comments")) {
            r.page = text();
        } else if (name == q("description") || name == q("summary") || name == q("content")) {
            const QString t = text();
            if (r.about.size() < t.size()) r.about = t.left(20000);
        }
    }
    return r;
}

// A feed as text, with what trips a strict reader mended: a single "&" in a link, letters that aren't there in XML, names
// of letters that only web pages know.
QString mended(const QByteArray& body)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString s = utf8.decode(body);
    if (utf8.hasError()) s = QString::fromLatin1(body);
    QString out;
    out.reserve(s.size() + 64);
    static const QSet<QString> known = {q("amp"), q("lt"), q("gt"), q("quot"), q("apos")};
    static const QHash<QString, QString> letters = {{q("nbsp"), q(" ")}, {q("ndash"), QStringLiteral("–")}, {q("mdash"), QStringLiteral("—")}, {q("hellip"), QStringLiteral("…")}, {q("eacute"), QStringLiteral("é")}, {q("rsquo"), QStringLiteral("’")}, {q("lsquo"), QStringLiteral("‘")}, {q("middot"), QStringLiteral("·")}};
    bool raw = false;                                        // inside of <![CDATA[ ... ]]> everything stands as it is
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (!raw && c == QLatin1Char('<') && QStringView(s).mid(i, 9) == QLatin1String("<![CDATA[")) raw = true;
        else if (raw && c == QLatin1Char(']') && QStringView(s).mid(i, 3) == QLatin1String("]]>")) raw = false;
        if (c.unicode() < 0x20 && c != QLatin1Char('\n') && c != QLatin1Char('\r') && c != QLatin1Char('\t')) continue;
        if (c.unicode() == 0xFFFE || c.unicode() == 0xFFFF) continue;
        if (raw || c != QLatin1Char('&')) {
            out += c;
            continue;
        }
        const qsizetype end = s.indexOf(QLatin1Char(';'), i);
        const QString name = end > i && end - i <= 10 ? s.mid(i + 1, end - i - 1) : QString();
        static const QRegularExpression number(q("^#(\\d{1,7}|x[0-9a-fA-F]{1,6})$"));
        if (known.contains(name) || number.match(name).hasMatch()) {
            out += c;
        } else if (letters.contains(name)) {
            out += letters.value(name);
            i = end;
        } else {
            out += q("&amp;");
        }
    }
    return out;
}

template <typename Text>
bool readAll(const Text& text, Doc& doc, QList<Raw>& all, bool* isPage)
{
    QXmlStreamReader x;
    x.setNamespaceProcessing(false);                         // (names that weren't announced are no reason to stop)
    x.addData(text);
    bool channel = false;
    while (!x.atEnd() && all.size() < kMostEntries) {
        x.readNext();
        if (!x.isStartElement()) continue;
        const QString full = x.qualifiedName().toString().toLower(), name = full.section(QLatin1Char(':'), -1);
        if (name == q("html")) {
            *isPage = true;
            return false;
        }
        if (name == q("rss") || name == q("feed") || name == q("rdf") || name == q("channel")) {
            doc.ok = channel = true;
        } else if (channel && (name == q("item") || name == q("entry"))) {
            const Raw r = readEntry(x);
            if (!x.hasError()) all << r;
        } else if (channel && full == q("title") && doc.title.isEmpty()) {
            doc.title = plain(x.readElementText(QXmlStreamReader::IncludeChildElements));
        } else if (name == q("error") && !channel) {         // Jackett: <error code="100" description="Invalid API Key"/>
            doc.problem = QStringLiteral("The site answered: %1.").arg(plain(x.attributes().value(q("description")).toString()).remove(QRegularExpression(q("\\.+$"))));
            return false;
        } else if (name == q("image") || name == q("textinput")) {
            x.skipCurrentElement();
        }
    }
    return !x.hasError();
}

}  // namespace

qint64 sizeOf(const QString& text)
{
    const QString s = text.trimmed();
    bool ok = false;
    const qint64 plainNumber = s.toLongLong(&ok);
    if (ok) return plainNumber > 0 ? plainNumber : -1;
    static const QRegularExpression re(q("^([0-9]+(?:[.,][0-9]+)*)\\s*([KMGT]?)(i?)B(?:ytes?)?$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(s);
    if (!m.hasMatch()) return -1;
    QString n = m.captured(1);
    // "1,234.5", "1.234,5" and "1,5": the last sign is the decimal one, unless three digits follow it and it isn't alone.
    const qsizetype last = qMax(n.lastIndexOf(QLatin1Char('.')), n.lastIndexOf(QLatin1Char(',')));
    if (last >= 0) {
        const bool both = n.contains(QLatin1Char('.')) && n.contains(QLatin1Char(','));
        const bool thousands = !both && n.size() - last - 1 == 3 && (n.at(last) == QLatin1Char(',') || n.count(n.at(last)) > 1);
        QString whole = thousands ? n : n.left(last);
        whole.remove(QLatin1Char('.')).remove(QLatin1Char(','));
        n = thousands ? whole : whole + QLatin1Char('.') + n.mid(last + 1);
    }
    double v = n.toDouble(&ok);
    if (!ok || v <= 0) return -1;
    const double step = 1024;                                // (most write MB and mean MiB, as this app does)
    const QString unit = m.captured(2).toUpper();
    for (const QChar c : q("KMGT")) {
        if (unit.isEmpty()) break;
        v *= step;
        if (unit.at(0) == c) break;
    }
    return v < double(std::numeric_limits<qint64>::max() / 2) ? qint64(v) : -1;
}

QDateTime dateOf(const QString& text)
{
    QString s = text.simplified();
    if (s.isEmpty()) return {};
    QDateTime t = QDateTime::fromString(s, Qt::ISODate);
    if (t.isValid()) return t;
    static const QList<QPair<QRegularExpression, QString>> zones = {
        {QRegularExpression(q("\\s(?:GMT|UTC?|Z)$"), QRegularExpression::CaseInsensitiveOption), q(" +0000")},
        {QRegularExpression(q("\\sEDT$")), q(" -0400")}, {QRegularExpression(q("\\sE[SD]?T$")), q(" -0500")}, {QRegularExpression(q("\\sCDT$")), q(" -0500")}, {QRegularExpression(q("\\sCST$")), q(" -0600")},
        {QRegularExpression(q("\\sMDT$")), q(" -0600")}, {QRegularExpression(q("\\sMST$")), q(" -0700")}, {QRegularExpression(q("\\sPDT$")), q(" -0700")}, {QRegularExpression(q("\\sPST$")), q(" -0800")}};
    for (const auto& [name, number] : zones)
        if (s.contains(name)) {
            s.replace(name, number);
            break;
        }
    t = QDateTime::fromString(s, Qt::RFC2822Date);
    if (!t.isValid()) t = QDateTime::fromString(s.section(q(", "), 1), Qt::RFC2822Date);   // (a wrong day of the week)
    if (!t.isValid()) t = QDateTime::fromString(s, q("yyyy-MM-dd HH:mm:ss"));
    return t;
}

Doc parse(const QByteArray& body, const QUrl& from)
{
    Doc doc;
    const qsizetype start = body.indexOf('<');
    if (start < 0) {
        doc.problem = body.trimmed().isEmpty() ? QStringLiteral("There is nothing at this address.") : QStringLiteral("This isn't a feed.");
        return doc;
    }
    const bool wide = body.startsWith("\xFF\xFE") || body.startsWith("\xFE\xFF");   // UTF-16: as it is
    const QByteArray text = wide ? body : body.mid(start);
    QList<Raw> all;
    bool page = text.left(300).toLower().contains("<!doctype html");
    if (!page && !readAll(text, doc, all, &page) && !page && doc.problem.isEmpty()) {
        // Once more with the usual mistakes mended; where that doesn't help, entry by entry: a bad one costs only itself.
        const QString better = mended(text);
        Doc again;
        QList<Raw> second;
        const bool whole = readAll(better, again, second, &page);
        if (!whole && !page && again.problem.isEmpty()) {
            static const QRegularExpression one(q("<(item|entry)[\\s>].*?</\\1\\s*>"), QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
            QList<Raw> each;
            for (auto it = one.globalMatch(better); it.hasNext() && each.size() < kMostEntries;) {
                QXmlStreamReader x;
                x.setNamespaceProcessing(false);
                x.addData(it.next().captured(0));
                if (!x.readNextStartElement()) continue;
                const Raw r = readEntry(x);
                if (!r.title.isEmpty() && (!x.hasError() || !r.link.isEmpty() || !r.magnet.isEmpty() || !r.file.isEmpty())) each << r;
            }
            if (each.size() > second.size()) second = each;
            again.broken = true;
        }
        if (again.title.isEmpty()) again.title = doc.title;
        if (second.size() < all.size()) second = all;
        again.ok = again.ok || doc.ok;
        doc = again;
        all = second;
    }
    if (!doc.ok) {
        if (doc.problem.isEmpty()) doc.problem = page ? QStringLiteral("This is a web page, not a feed. Its feed has an address of its own, often behind a sign that says RSS.") : QStringLiteral("This isn't a feed.");
        return doc;
    }
    if (doc.broken && all.isEmpty()) {
        doc.ok = false;
        doc.problem = QStringLiteral("This feed is broken: nothing in it can be read.");
        return doc;
    }
    QHash<QString, QString> have;                            // id: title
    for (const Raw& r : std::as_const(all)) {
        Entry e = finish(r, from);
        if (e.title.isEmpty()) continue;
        if (have.contains(e.id)) {
            if (have.value(e.id) == e.title) continue;
            e.id = shortId(e.id + e.title);                  // (a feed that gives all of them one name)
            if (have.contains(e.id)) continue;
        }
        have.insert(e.id, e.title);
        doc.entries << e;
    }
    return doc;
}

// ---------------------------------------------------------------------------------------------------------------
// Addresses

static bool looksSecret(const QString& s)
{
    if (s.size() < 16) return false;
    static const QRegularExpression token(q("^[A-Za-z0-9_\\-%=+.]{16,}$"));
    int digits = 0, letters = 0, dots = 0;
    for (const QChar c : s) {
        digits += c.isDigit();
        letters += c.isLetter();
        dots += c == QLatin1Char('.') || c == QLatin1Char('-');
    }
    return token.match(s).hasMatch() && digits >= 3 && letters >= 2 && dots <= 1;
}

QString checked(const QString& typed, QString* problem)
{
    QString s = typed.trimmed();
    const auto no = [problem](const QString& why) {
        if (problem) *problem = why;
        return QString();
    };
    if (s.isEmpty()) return no(QStringLiteral("Paste the address of a feed first."));
    if (isMagnet(s)) return no(QStringLiteral("This is a magnet link. It belongs in Add Torrent."));
    if (s.startsWith(q("feed:"), Qt::CaseInsensitive)) s = s.mid(5).startsWith(q("//")) ? q("http:") + s.mid(5) : s.mid(5);
    if (!s.contains(q("://"))) s = q("https://") + s;
    const QUrl u(s, QUrl::TolerantMode);
    if (!isWeb(s)) return no(QStringLiteral("The address of a feed begins with “https://” or “http://”."));
    if (!u.isValid() || u.host().isEmpty() || s.contains(QLatin1Char(' ')) || (!u.host().contains(QLatin1Char('.')) && u.host() != q("localhost") && u.port() < 0 && !u.host().contains(QLatin1Char(':'))))
        return no(QStringLiteral("This isn't an address."));
    if (problem) problem->clear();
    return u.toString(QUrl::FullyEncoded);
}

QString shown(const QString& address)
{
    if (isMagnet(address)) {
        const QString name = core::search::parseMagnet(address).name;
        return name.isEmpty() ? q("magnet:…") : QStringLiteral("the magnet link of %1").arg(name);
    }
    const QUrl u(address);
    if (u.host().isEmpty()) return address.size() > 40 ? address.left(20) + QStringLiteral("…") : address;
    QStringList parts = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (QString& p : parts)
        if (looksSecret(p)) p = QStringLiteral("…");
    QString s = u.host() + (u.port() > 0 ? QLatin1Char(':') + QString::number(u.port()) : QString());
    if (!parts.isEmpty()) s += QLatin1Char('/') + parts.join(QLatin1Char('/'));
    if (u.hasQuery()) s += QStringLiteral("?…");
    return s;
}

bool hasSecret(const QString& address)
{
    const QUrl u(address);
    if (!u.userInfo().isEmpty()) return true;
    for (const QString& p : u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts))
        if (looksSecret(p)) return true;
    static const QRegularExpression names(q("(pass|key|token|auth|secret|pid|sid|uid|user|hash|login|rss_?id|^uk$|^tk$|^p$|^u$)"), QRegularExpression::CaseInsensitiveOption);
    for (const auto& [name, value] : QUrlQuery(u).queryItems())
        if (!value.isEmpty() && (names.match(name).hasMatch() || looksSecret(value))) return true;
    return false;
}

QString hide(const QString& text)
{
    static const QRegularExpression address(q("(?:https?://|magnet:\\?)[^\\s\"'<>“”]+"), QRegularExpression::CaseInsensitiveOption);
    QString out;
    qsizetype at = 0;
    for (auto it = address.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        QString one = m.captured(0), end;
        while (!one.isEmpty() && q(".,;:!)").contains(one.back())) {
            end.prepend(one.back());
            one.chop(1);
        }
        out += text.mid(at, m.capturedStart() - at) + shown(one) + end;
        at = m.capturedEnd();
    }
    return out + text.mid(at);
}

// ---------------------------------------------------------------------------------------------------------------
// A .torrent file (bencode: d...e a table, l...e a list, i42e a number, 4:name a text)

namespace {

class Bencode {
public:
    explicit Bencode(const QByteArray& b) : m_b(b) {}
    bool failed() const { return m_bad; }
    qsizetype at() const { return m_at; }
    char next() const { return m_at < m_b.size() ? m_b.at(m_at) : '\0'; }
    bool open(char c)
    {
        if (next() != c) return fail();
        ++m_at;
        return true;
    }
    bool atEnd()                                            // of a table or a list: goes past it
    {
        if (m_bad || m_at >= m_b.size()) return fail(), true;
        if (next() != 'e') return false;
        ++m_at;
        return true;
    }
    QByteArray text()
    {
        const qsizetype colon = m_b.indexOf(':', m_at);
        bool ok = false;
        const qlonglong n = colon > m_at && colon - m_at < 12 ? m_b.mid(m_at, colon - m_at).toLongLong(&ok) : -1;
        if (!ok || n < 0 || n > m_b.size() - colon - 1) return fail(), QByteArray();
        m_at = colon + 1 + n;
        return m_b.mid(colon + 1, n);
    }
    qint64 number()
    {
        if (next() != 'i') return fail(), 0;
        const qsizetype end = m_b.indexOf('e', m_at);
        bool ok = false;
        const qint64 n = end > m_at ? m_b.mid(m_at + 1, end - m_at - 1).toLongLong(&ok) : 0;
        if (!ok) return fail(), 0;
        m_at = end + 1;
        return n;
    }
    void skip(int depth = 0)
    {
        if (depth > 100 || m_bad) return void(fail());
        const char c = next();
        if (c == 'i') return void(number());
        if (c != 'd' && c != 'l') return void(text());
        ++m_at;
        while (!atEnd()) {
            if (c == 'd') text();
            skip(depth + 1);
        }
    }

private:
    bool fail()
    {
        m_bad = true;
        return false;
    }
    const QByteArray& m_b;
    qsizetype m_at = 0;
    bool m_bad = false;
};

}  // namespace

TorrentFile readTorrent(const QByteArray& data)
{
    TorrentFile t;
    Bencode b(data);
    if (!b.open('d')) return t;
    QByteArray info;
    while (!b.atEnd()) {
        const QByteArray key = b.text();
        const qsizetype from = b.at();
        b.skip();
        if (key == "info") info = data.mid(from, b.at() - from);
        if (b.failed()) return t;
    }
    Bencode i(info);
    if (info.isEmpty() || !i.open('d')) return t;
    bool pieces = false;
    while (!i.atEnd()) {
        const QByteArray key = i.text();
        if (key == "name") {
            t.name = QString::fromUtf8(i.text());
        } else if (key == "length") {
            t.bytes += i.number();
            ++t.files;
        } else if (key == "pieces") {
            pieces = !i.text().isEmpty();
        } else if (key == "files" && i.open('l')) {
            while (!i.atEnd()) {
                if (!i.open('d')) break;
                while (!i.atEnd()) {
                    if (i.text() == "length") t.bytes += qMax<qint64>(0, i.number());
                    else i.skip();
                }
                ++t.files;
            }
        } else {
            i.skip();
        }
        if (i.failed()) return t;
    }
    t.ok = !t.name.isEmpty();
    if (pieces) t.hash = QString::fromLatin1(QCryptographicHash::hash(info, QCryptographicHash::Sha1).toHex());
    return t;
}

}  // namespace core::feed
