#include "SpaceTree.h"

#include "RemoteOps.h"
#include "Ssh.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QSet>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace core::space {

static QByteArray trimmed(QByteArray path)   // without the "/" at its end: "" for "/"
{
    while (path.endsWith('/')) path.chop(1);
    return path;
}

static bool isOdd(const char* name, qsizetype length)
{
    bool plain = true;
    for (qsizetype i = 0; i < length; ++i) {
        const uchar c = uchar(name[i]);
        if (c < 0x20 || c == 0x7f) return true;
        plain &= c < 0x80;
    }
    if (plain) return false;
    QStringDecoder text(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString s = text(QByteArrayView(name, length));
    return text.hasError() || s.isNull();
}

// ---- Tree ----

QByteArray Tree::rawName(quint32 i) const
{
    return m_names.mid(m_nodes[i].name, m_nodes[i].nameLength);
}

QString Tree::name(quint32 i) const
{
    const QByteArray raw = rawName(i);
    if (i) return QString::fromUtf8(raw);
    return raw.isEmpty() ? QStringLiteral("/") : QString::fromUtf8(raw.mid(raw.lastIndexOf('/') + 1));
}

QString Tree::path(quint32 i) const
{
    QByteArray out;
    std::vector<quint32> way;
    for (quint32 n = i; n; n = m_nodes[n].parent) way.push_back(n);
    out = rawName(0);
    for (auto n = way.rbegin(); n != way.rend(); ++n) {
        out += '/';
        out.append(m_names.constData() + m_nodes[*n].name, m_nodes[*n].nameLength);
    }
    return out.isEmpty() ? QStringLiteral("/") : QString::fromUtf8(out);
}

QString Tree::folderOf(quint32 i) const
{
    return i ? path(m_nodes[i].parent) : path(0).section(QLatin1Char('/'), 0, -2);
}

quint32 Tree::findRaw(const QByteArray& path) const
{
    if (isEmpty()) return kNone;
    const QByteArray p = trimmed(path), top = rawName(0);
    if (!p.startsWith(top)) return kNone;
    if (p.size() > top.size() && p.at(top.size()) != '/') return kNone;
    quint32 at = 0;
    for (qsizetype from = top.size() + 1; from <= p.size();) {
        qsizetype to = p.indexOf('/', from);
        if (to < 0) to = p.size();
        const quint32 *e = end(at), *next = std::find_if(begin(at), e, [&](quint32 n) {
            return m_nodes[n].nameLength == to - from && !std::memcmp(m_names.constData() + m_nodes[n].name, p.constData() + from, size_t(to - from));
        });
        if (next == e) return kNone;
        at = *next;
        from = to + 1;
    }
    return at;
}

bool Tree::isIn(quint32 i, quint32 folder) const
{
    while (i > folder) i = m_nodes[i].parent;   // a folder always comes before what is in it
    return i == folder;
}

bool Tree::isThere(quint32 i) const
{
    for (; i; i = m_nodes[i].parent)
        if (m_nodes[i].flags & IsGone) return false;
    return true;
}

quint32 Tree::twinOf(quint32 i) const
{
    const auto me = std::find_if(m_twins.begin(), m_twins.end(), [i](const auto& t) { return t.second == i; });
    if (me == m_twins.end()) return kNone;
    for (auto t = std::lower_bound(m_twins.begin(), m_twins.end(), std::pair(me->first, 0u)); t != m_twins.end() && t->first == me->first; ++t)
        if (!(m_nodes[t->second].flags & IsTwin)) return t->second;
    return kNone;
}

std::vector<quint16> Tree::typesBySize() const
{
    std::vector<quint16> out;
    for (size_t i = 0; i < m_types.size(); ++i)
        if (m_types[i].files) out.push_back(quint16(i));
    std::sort(out.begin(), out.end(), [this](quint16 a, quint16 b) {
        const Type &x = m_types[a], &y = m_types[b];
        return x.size != y.size ? x.size > y.size : x.ending < y.ending;
    });
    return out;
}

qint64 Tree::bytesOfFiles() const
{
    qint64 sum = 0;
    for (const Type& t : m_types) sum += t.size;
    return sum;
}

qint64 Tree::memory() const
{
    return qint64(m_nodes.capacity() * sizeof(Node) + m_order.capacity() * sizeof(quint32) + m_twins.capacity() * sizeof(m_twins[0])) + m_names.capacity();
}

void Tree::ownOnly()
{
    // Downwards: a folder's own sums are still whole when they are taken out of the folder around it.
    for (size_t i = 1; i < m_nodes.size(); ++i) {
        const Node& n = m_nodes[i];
        if (n.flags & IsGone) continue;
        m_nodes[n.parent].size -= n.size;
        m_nodes[n.parent].disk -= n.disk;
    }
}

void Tree::addUp()
{
    const size_t n = m_nodes.size();
    std::vector<bool> gone(n);
    for (size_t i = 0; i < n; ++i) gone[i] = (m_nodes[i].flags & IsGone) || (i && gone[m_nodes[i].parent]);

    // A file with several names is counted at one of them that is there.
    for (size_t from = 0, to; from < m_twins.size(); from = to) {
        quint32 counted = kNone, there = kNone;
        for (to = from; to < m_twins.size() && m_twins[to].first == m_twins[from].first; ++to) {
            const quint32 t = m_twins[to].second;
            if (!(m_nodes[t].flags & IsTwin)) counted = t;
            if (there == kNone && !gone[t]) there = t;
        }
        if (counted == kNone || there == kNone || !gone[counted]) continue;
        std::swap(m_nodes[counted].size, m_nodes[there].size);
        std::swap(m_nodes[counted].disk, m_nodes[there].disk);
        m_nodes[counted].flags |= IsTwin;
        m_nodes[there].flags &= quint8(~IsTwin);
    }

    // The sums, upwards.
    for (Type& t : m_types) t.size = t.disk = t.files = 0;
    std::vector<quint32> newest(n), count(n);
    for (Node& f : m_nodes)
        if (f.isFolder()) f.files = f.folders = 0;
    for (size_t i = n; i-- > 0;) {
        Node& f = m_nodes[i];
        if (f.isFolder()) {
            if (f.files) f.modified = newest[i];
        } else {
            newest[i] = f.modified;
            if (!gone[i]) {
                Type& t = m_types[f.type];
                t.size += f.size;
                t.disk += f.disk;
                ++t.files;
            }
        }
        if (!i || (f.flags & IsGone)) continue;
        Node& in = m_nodes[f.parent];
        in.size += f.size;
        in.disk += f.disk;
        in.files += f.isFolder() ? f.files : 1;
        in.folders += f.isFolder() ? f.folders + 1 : 0;
        newest[f.parent] = std::max(newest[f.parent], newest[i]);
        ++count[f.parent];
    }

    // Each folder's entries, the largest first (of the same size: by name).
    quint32 at = 0;
    for (size_t i = 0; i < n; ++i) {
        m_nodes[i].first = at;
        m_nodes[i].count = 0;
        at += count[i];
    }
    m_order.resize(at);
    for (size_t i = 1; i < n; ++i) {
        if (m_nodes[i].flags & IsGone) continue;
        Node& in = m_nodes[m_nodes[i].parent];
        m_order[in.first + in.count++] = quint32(i);
    }
    std::vector<std::pair<qint64, quint32>> sorted;
    for (Node& f : m_nodes) {
        if (f.count < 2) continue;
        sorted.clear();
        for (quint32 k = 0; k < f.count; ++k) sorted.emplace_back(m_nodes[m_order[f.first + k]].size, m_order[f.first + k]);
        std::sort(sorted.begin(), sorted.end(), [this](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first > b.first;
            const Node &x = m_nodes[a.second], &y = m_nodes[b.second];
            const int c = std::memcmp(m_names.constData() + x.name, m_names.constData() + y.name, std::min(x.nameLength, y.nameLength));
            if (c) return c < 0;
            return x.nameLength != y.nameLength ? x.nameLength < y.nameLength : a.second < b.second;
        });
        for (quint32 k = 0; k < f.count; ++k) m_order[f.first + k] = sorted[k].second;
    }
    for (size_t i = n; i-- > 0;)
        if (m_nodes[i].isFolder()) m_nodes[i].type = m_nodes[i].count ? m_nodes[m_order[m_nodes[i].first]].type : 0;
}

Tree Tree::changed(const std::vector<quint32>& these, bool gone) const
{
    Tree out = *this;
    if (isEmpty()) return out;
    out.ownOnly();
    for (quint32 i : these) {
        if (!i || i >= size()) continue;
        if (gone) out.m_nodes[i].flags |= IsGone;
        else out.m_nodes[i].flags &= quint8(~IsGone);
    }
    out.addUp();
    return out;
}

// ---- Builder ----

Builder::Builder(const QByteArray& root) : m_root(trimmed(root))
{
    m_tree.m_types.push_back({});   // the files without an ending
    m_tree.m_names = m_root;
    Node top;
    top.flags = IsFolder;
    top.nameLength = quint16(std::min<qsizetype>(m_root.size(), 0xffff));
    m_tree.m_nodes.push_back(top);
    m_way.emplace_back(0, m_root.size());
    m_at = m_root;
}

quint16 Builder::typeOf(const char* name, qsizetype length)
{
    // What follows the last dot, if it looks like an ending: "mkv", "!qB", "part", not "0 (2019) [Extended]".
    qsizetype dot = length;
    while (dot > 0 && name[dot - 1] != '.') --dot;
    const qsizetype size = length - dot;
    if (dot < 2 || size < 1 || size > 12) return 0;
    char low[12];
    for (qsizetype i = 0; i < size; ++i) {
        const char c = name[dot + i];
        const bool letter = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'), capital = c >= 'A' && c <= 'Z';
        if (!letter && !capital && !std::strchr("!_-~+", c)) return 0;
        low[i] = capital ? char(c - 'A' + 'a') : c;
    }
    const auto known = m_endings.constFind(QByteArray::fromRawData(low, size));
    if (known != m_endings.cend()) return known.value();
    if (m_tree.m_types.size() >= 0xffff) return 0;
    const quint16 type = quint16(m_tree.m_types.size());
    m_tree.m_types.push_back({QString::fromLatin1(low, size), 0, 0, 0});
    m_endings.insert(QByteArray(low, size), type);
    return type;
}

quint32 Builder::child(quint32 folder, const char* name, qsizetype length) const
{
    const auto& all = m_tree.m_nodes;
    for (size_t i = folder + 1; i < all.size(); ++i)
        if (all[i].parent == folder && all[i].nameLength == length && !std::memcmp(m_tree.m_names.constData() + all[i].name, name, size_t(length)))
            return quint32(i);
    return kNone;
}

quint32 Builder::put(quint32 parent, const char* name, qsizetype length, quint8 flags)
{
    auto& all = m_tree.m_nodes;
    if (all.size() == all.capacity()) all.reserve(all.size() * 3 / 2 + 1024);
    if (m_tree.m_names.size() + length > m_tree.m_names.capacity()) m_tree.m_names.reserve((m_tree.m_names.size() + length) * 3 / 2 + 16384);
    Node n;
    n.parent = parent;
    n.name = quint32(m_tree.m_names.size());
    n.nameLength = quint16(length);
    n.flags = quint8(flags | (isOdd(name, length) ? IsOdd : 0));
    if (!(flags & IsFolder)) {
        n.type = typeOf(name, length);
        ++m_files;
    }
    m_tree.m_names.append(name, length);
    all.push_back(n);
    return quint32(all.size() - 1);
}

void Builder::goInto(quint32 folder, const QByteArray& path, qsizetype length)
{
    const qsizetype before = m_way.back().second;
    m_at.resize(before);
    m_at.append(path.constData() + before, length - before);
    m_way.emplace_back(folder, length);
}

void Builder::add(const QByteArray& path, char kind, qint64 size, qint64 blocks, quint32 modified, quint32 twins, const QByteArray& id)
{
    const auto isBelow = [&path](const char* folder, qsizetype length) {
        return path.size() > length && path.at(length) == '/' && !std::memcmp(path.constData(), folder, size_t(length));
    };
    const auto about = [&](quint32 i) {
        Node& n = m_tree.m_nodes[i];
        n.size = std::max<qint64>(size, 0);
        n.disk = std::max<qint64>(blocks, 0) * 512;
        n.modified = modified;
    };
    if (path == m_root || (m_root.isEmpty() && path == "/")) return about(0);
    if (!isBelow(m_root.constData(), m_root.size()) || path.endsWith('/')) return;
    const bool start = kind == 'd' && m_starts.contains(path);
    if (start) m_twice.clear();
    else if (!m_twice.isEmpty() && isBelow(m_twice.constData(), m_twice.size())) return;

    // `find` goes down one folder after the other: the way there only changes at its end.
    while (m_way.size() > 1 && !isBelow(m_at.constData(), m_way.back().second)) m_way.pop_back();
    const qsizetype last = path.lastIndexOf('/');
    while (m_way.back().second < last) {   // folders that it didn't name
        const qsizetype from = m_way.back().second + 1;
        const qsizetype to = path.indexOf('/', from);
        if (to - from > 0xffff) return;
        quint32 folder = child(m_way.back().first, path.constData() + from, to - from);
        if (folder != kNone && !m_tree.m_nodes[folder].isFolder()) return;
        if (folder == kNone) folder = put(m_way.back().first, path.constData() + from, to - from, IsFolder);
        goInto(folder, path, to);
    }
    const char* name = path.constData() + last + 1;
    const qsizetype length = path.size() - last - 1;
    if (length > 0xffff) return;
    const quint32 in = m_way.back().first;
    if (kind == 'd') {
        quint32 folder = start ? child(in, name, length) : kNone;
        if (folder == kNone) {
            folder = put(in, name, length, IsFolder);
        } else if (std::any_of(m_tree.m_nodes.begin() + folder, m_tree.m_nodes.end(), [folder](const Node& n) { return n.parent == folder; })) {
            m_twice = path;
        }
        about(folder);
        goInto(folder, path, path.size());
        return;
    }
    const quint32 file = put(in, name, length, kind == 'l' ? IsLink : 0);
    about(file);
    if (twins < 2 || kind != 'f') return;
    Node& n = m_tree.m_nodes[file];
    n.flags |= HasTwins;
    auto same = m_same.constFind(id);
    if (same == m_same.cend()) {
        same = m_same.insert(QByteArray(id.constData(), id.size()), quint32(m_same.size()));
    } else {
        n.flags |= IsTwin;
        n.size = n.disk = 0;
    }
    m_tree.m_twins.emplace_back(same.value(), file);
}

Tree Builder::finish()
{
    std::sort(m_tree.m_twins.begin(), m_tree.m_twins.end());
    m_tree.addUp();
    return std::move(m_tree);
}

// ---- The scan ----

QString scanCommand(const QStringList& folders)
{
    QStringList from;
    for (const QString& f : folders) from << shellQuote(f);
    // Whether ionice may do that is only known by trying: some containers forbid it.
    return remote::stoppable(QStringLiteral("LC_ALL=C; export LC_ALL; k_n=; nice -n 19 true 2>/dev/null && k_n='nice -n 19'; "
                                            "ionice -c 3 true 2>/dev/null && k_n=\"$k_n ionice -c 3\"; "
                                            "$k_n find -H %1 -xdev -printf '%s\\t%b\\t%T@\\t%y\\t%n\\t%D:%i\\t%p\\0'")
                                 .replace(QLatin1String("%1"), from.join(QLatin1Char(' '))));
}

static QByteArray rootOf(const QStringList& folders)
{
    return folders.size() == 1 ? folders.first().toUtf8() : QByteArrayLiteral("/");
}

Reader::Reader(const QStringList& folders) : m_builder(rootOf(folders))
{
    if (folders.size() > 1)
        for (const QString& f : folders) m_builder.startsAt(trimmed(f.toUtf8()));
}

void Reader::feed(const char* data, qsizetype size)
{
    const char* end = data + size;
    while (data < end) {
        const char* stop = static_cast<const char*>(std::memchr(data, 0, size_t(end - data)));
        if (!stop) {
            if (m_rest.size() < 1 << 20) m_rest.append(data, end - data);   // no entry is that long
            return;
        }
        if (m_rest.isEmpty()) {
            take(data, stop - data);
        } else {
            m_rest.append(data, stop - data);
            take(m_rest.constData(), m_rest.size());
            m_rest.truncate(0);
        }
        data = stop + 1;
    }
}

void Reader::take(const char* p, qsizetype size)
{
    const char* const end = p + size;
    bool fine = true;
    const auto number = [&]() -> qint64 {
        qint64 v = 0;
        const bool minus = p < end && *p == '-';
        p += minus;
        const char* from = p;
        for (; p < end && *p >= '0' && *p <= '9' && p - from < 19; ++p) v = v * 10 + (*p - '0');
        fine &= p > from;
        return minus ? -v : v;
    };
    const auto tab = [&] { fine &= p < end && *p == '\t'; ++p; };
    const qint64 bytes = number();
    tab();
    const qint64 blocks = fine ? number() : 0;
    tab();
    if (!fine) return;
    const qint64 seconds = number();
    while (p < end && *p != '\t') ++p;   // the parts of a second
    tab();
    if (!fine || p >= end) return;
    const char kind = *p++;
    while (p < end && *p != '\t') ++p;
    tab();
    if (!fine) return;
    const qint64 names = number();
    tab();
    if (!fine) return;
    const char* id = p;
    while (p < end && *p != '\t') ++p;
    const QByteArray which = QByteArray::fromRawData(id, p - id);
    tab();
    if (!fine || p >= end || *p != '/') return;
    m_any = true;
    m_builder.add(QByteArray::fromRawData(p, end - p), kind, bytes, blocks, quint32(std::clamp<qint64>(seconds, 0, 0xffffffffLL)),
                  quint32(std::clamp<qint64>(names, 0, 0xffffffffLL)), which);
}

Tree Reader::finish(const QByteArray& errors)
{
    if (!m_any) return {};
    Tree out = m_builder.finish();
    About about;
    const QList<QByteArray> closed = closedFolders(errors);
    about.closedCount = int(closed.size());
    for (const QByteArray& c : closed) {
        if (about.closed.size() >= 200) break;
        about.closed << QString::fromUtf8(c);
    }
    for (qsizetype i = 0; i < closed.size() && i < 5000; ++i)
        if (const quint32 n = out.findRaw(closed.at(i)); n != kNone) out.m_nodes[n].flags |= IsClosed;
    out.setAbout(about);
    return out;
}

// find: '/srv/caf\303\251': Permission denied
QList<QByteArray> closedFolders(const QByteArray& errors)
{
    QList<QByteArray> out;
    QSet<QByteArray> seen;
    for (const QByteArray& line : errors.split('\n')) {
        const qsizetype from = line.indexOf(": '/"), to = line.lastIndexOf("': ");
        if (from < 0 || to <= from || line.contains("No such file or directory")) continue;
        const QByteArray quoted = line.mid(from + 3, to - from - 3);
        QByteArray path;
        for (qsizetype i = 0; i < quoted.size(); ++i) {
            if (quoted.at(i) != '\\' || i + 1 >= quoted.size()) {
                path += quoted.at(i);
                continue;
            }
            const char c = quoted.at(++i);
            if (c >= '0' && c <= '7') {
                int v = 0, digits = 0;
                for (; digits < 3 && i < quoted.size() && quoted.at(i) >= '0' && quoted.at(i) <= '7'; ++digits, ++i) v = v * 8 + (quoted.at(i) - '0');
                --i;
                path += char(v);
            } else {
                static const char from[] = "abfnrtv", to[] = "\a\b\f\n\r\t\v";
                const char* known = std::strchr(from, c);
                path += known ? to[known - from] : c;
            }
        }
        if (seen.contains(path)) continue;
        seen.insert(path);
        out << path;
    }
    return out;
}

QString whyNoScan(const QByteArray& errors, const QStringList& folders)
{
    const QString what = folders.size() == 1 ? QStringLiteral("“%1”").arg(folders.first()) : QStringLiteral("The drives");
    QByteArray low, first;   // only what `find` says: some shells add the whole command
    for (const QByteArray& line : errors.split('\n')) {
        if (line.contains("find: ")) low += line.toLower() + '\n';
        if (first.isEmpty() && !line.startsWith('[')) first = line.trimmed();
    }
    if (low.contains("printf")) return QStringLiteral("This server's “find” can't tell sizes. Install GNU find on it (the package is called findutils), then scan again.");
    if (low.contains("find: not found") || low.contains("find: command not found"))
        return QStringLiteral("This server has no “find”. Install it (the package is called findutils), then scan again.");
    if (low.contains("no such file")) return QStringLiteral("%1 isn't there any more.").arg(what);
    if (low.contains("permission denied")) return QStringLiteral("%1 couldn't be read: the user you sign in as isn't allowed to.").arg(what);
    const QString said = QString::fromUtf8(first).left(300);
    return said.isEmpty() ? QStringLiteral("The server sent nothing.") : QStringLiteral("The server said: %1").arg(said);
}

// ---- Kept on this PC ----

static const char kMagic[] = "Packrat space 1\n";
static constexpr qsizetype kMagicSize = sizeof kMagic - 1;
static constexpr qsizetype kPart = 1 << 20;

static void writeNumber(QByteArray* to, quint64 v)
{
    for (; v >= 0x80; v >>= 7) to->append(char(v | 0x80));
    to->append(char(v));
}

static bool readNumber(const char** p, const char* end, quint64* v)
{
    *v = 0;
    for (int shift = 0; *p < end && shift < 64; shift += 7) {
        const uchar c = uchar(*(*p)++);
        *v |= quint64(c & 0x7f) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}

static QDataStream& operator<<(QDataStream& s, const About& a)
{
    return s << a.server << a.place << a.title << a.when << qint32(a.seconds) << a.total << a.free << a.closed << qint32(a.closedCount);
}

static bool writeAll(QIODevice* to, const QByteArray& bytes)
{
    return to->write(bytes) == bytes.size();
}

static QByteArray sizeOf(const QByteArray& b)
{
    QByteArray out(4, 0);
    for (int i = 0; i < 4; ++i) out[i] = char(quint32(b.size()) >> (8 * i));
    return out;
}

static bool readPart(QIODevice* from, QByteArray* part, qint64 most)
{
    const QByteArray size = from->read(4);
    if (size.size() != 4) return false;
    quint32 n = 0;
    for (int i = 0; i < 4; ++i) n |= quint32(uchar(size[i])) << (8 * i);
    if (n > most) return false;
    *part = from->read(n);
    return part->size() == qsizetype(n);
}

bool save(const Tree& t, QIODevice* to)
{
    if (t.isEmpty()) return false;
    std::vector<quint32> number(t.size(), kNone);   // what is gone isn't written: the others move up
    quint32 count = 0;
    for (quint32 i = 0; i < t.size(); ++i)
        if (!(t.at(i).flags & IsGone) && (!i || number[t.at(i).parent] != kNone)) number[i] = count++;

    QByteArray head;
    {
        QDataStream s(&head, QIODevice::WriteOnly);
        s.setVersion(QDataStream::Qt_6_0);
        s << t.about() << count;
    }
    if (!writeAll(to, QByteArray(kMagic, kMagicSize)) || !writeAll(to, sizeOf(head)) || !writeAll(to, head)
        || !writeAll(to, QCryptographicHash::hash(head, QCryptographicHash::Sha1)))
        return false;

    QHash<quint32, quint32> which;
    for (const auto& [file, node] : t.m_twins) which.insert(node, file);
    QByteArray part;
    part.reserve(kPart + 70000);
    qint64 before = 0;
    QCryptographicHash sum(QCryptographicHash::Sha1);
    const auto flush = [&] {
        const QByteArray small = qCompress(part, 3);
        part.truncate(0);
        sum.addData(small);
        return writeAll(to, sizeOf(small)) && writeAll(to, small);
    };
    for (quint32 i = 0; i < t.size(); ++i) {
        if (number[i] == kNone) continue;
        const Node& n = t.at(i);
        if (i) writeNumber(&part, number[i] - number[n.parent]);
        part.append(char(n.flags));
        writeNumber(&part, quint64(std::max<qint64>(n.size, 0)));
        writeNumber(&part, quint64(std::max<qint64>(n.disk, 0) / 512));
        const qint64 later = qint64(n.modified) - before;   // near the one before: files come together
        writeNumber(&part, later < 0 ? quint64(-later) * 2 - 1 : quint64(later) * 2);
        before = n.modified;
        writeNumber(&part, n.nameLength);
        part.append(t.m_names.constData() + n.name, n.nameLength);
        if (n.flags & HasTwins) writeNumber(&part, which.value(i));
        if (part.size() >= kPart && !flush()) return false;
    }
    return (part.isEmpty() || flush()) && writeAll(to, QByteArray(4, 0)) && writeAll(to, sum.result());
}

static bool readHead(QIODevice* from, About* about, quint32* count)
{
    QByteArray head;
    if (from->read(kMagicSize) != QByteArray(kMagic, kMagicSize) || !readPart(from, &head, 4 << 20)) return false;
    if (from->read(20) != QCryptographicHash::hash(head, QCryptographicHash::Sha1)) return false;
    QDataStream s(head);
    s.setVersion(QDataStream::Qt_6_0);
    qint32 seconds = 0, closed = 0;
    s >> about->server >> about->place >> about->title >> about->when >> seconds >> about->total >> about->free >> about->closed >> closed >> *count;
    about->seconds = seconds;
    about->closedCount = closed;
    return s.status() == QDataStream::Ok && about->when > 0 && *count > 0;
}

About loadAbout(QIODevice* from)
{
    About a;
    quint32 count = 0;
    return readHead(from, &a, &count) ? a : About();
}

Tree load(QIODevice* from, const std::atomic_bool* stop)
{
    About about;
    quint32 count = 0;
    if (!readHead(from, &about, &count)) return {};
    Builder b{QByteArray()};
    Tree& t = b.m_tree;
    t.m_nodes.clear();
    t.m_names.clear();
    if (count / 200 > quint64(from->size())) return {};   // more entries than such a file can hold
    t.m_nodes.reserve(count);
    qint64 before = 0;
    QCryptographicHash sum(QCryptographicHash::Sha1);
    for (;;) {
        QByteArray part;
        if ((stop && *stop) || !readPart(from, &part, 64 << 20)) return {};
        if (part.isEmpty()) break;
        if (part.size() < 4) return {};
        sum.addData(part);
        part = qUncompress(part);   // checks its own sum
        if (part.isEmpty()) return {};
        const char *p = part.constData(), *const end = p + part.size();
        while (p < end) {
            const quint32 i = t.size();
            if (i >= count) return {};
            quint64 up = 0, size = 0, blocks = 0, later = 0, length = 0, file = 0;
            if (i && (!readNumber(&p, end, &up) || !up || up > i)) return {};
            if (p >= end) return {};
            const quint8 flags = quint8(*p++);
            if (!readNumber(&p, end, &size) || !readNumber(&p, end, &blocks) || !readNumber(&p, end, &later) || !readNumber(&p, end, &length)) return {};
            if (size >> 62 || blocks >> 53 || later >> 34 || length > 0xffff || qint64(length) > end - p) return {};
            const quint32 parent = i ? i - quint32(up) : kNone;
            if (i ? !t.m_nodes[parent].isFolder() || !length : !(flags & IsFolder)) return {};
            if (flags & IsGone) return {};
            before += later & 1 ? -qint64((later + 1) / 2) : qint64(later / 2);
            if (before < 0 || before > 0xffffffffLL) return {};
            if (qint64(t.m_names.size()) + qint64(length) > 0xffffffffLL) return {};
            Node n;
            n.parent = parent;
            n.flags = flags;
            n.size = qint64(size);
            n.disk = qint64(blocks) * 512;
            n.modified = quint32(before);
            n.name = quint32(t.m_names.size());
            n.nameLength = quint16(length);
            if (!n.isFolder()) n.type = b.typeOf(p, qsizetype(length));
            t.m_names.append(p, qsizetype(length));
            p += length;
            if (flags & HasTwins) {
                if (n.isFolder() || !readNumber(&p, end, &file) || file > 0xffffffffu) return {};
                t.m_twins.emplace_back(quint32(file), i);
            }
            t.m_nodes.push_back(n);
        }
    }
    if (t.size() != count || from->read(20) != sum.result()) return {};
    std::sort(t.m_twins.begin(), t.m_twins.end());
    t.ownOnly();
    for (const Node& n : t.m_nodes)
        if (n.size < 0 || n.disk < 0) return {};
    if (stop && *stop) return {};
    t.addUp();
    t.setAbout(about);
    return std::move(t);
}

QString keptName(const QString& server, const QString& place)
{
    const QByteArray both = server.toUtf8() + '\n' + place.toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(both, QCryptographicHash::Sha1).toHex().left(20)) + QStringLiteral(".space");
}

// ---- The biggest files ----

Biggest biggest(const Tree& t, const Wanted& w, const std::atomic_bool* stop)
{
    Biggest out;
    if (t.isEmpty()) return out;
    QList<QByteArray> words;
    bool plain = true;   // letters as they are: compared byte by byte, which is quicker by far
    for (const QString& word : w.text.simplified().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (words.size() == 30) break;
        words << word.toUtf8();
        plain = plain && std::all_of(word.begin(), word.end(), [](QChar c) { return c.unicode() < 0x80; });
    }
    const quint32 all = (1u << words.size()) - 1, gone = 1u << 31;
    std::vector<quint32> found(t.size());   // which words are in it or in a folder around it
    std::vector<quint32> fits;
    QByteArray low;
    for (quint32 i = 0; i < t.size(); ++i) {
        if (stop && (i & 0xffff) == 0 && *stop) return {};
        const Node& n = t.at(i);
        quint32 f = i ? found[n.parent] : 0;
        if (n.flags & IsGone) f |= gone;
        if (i && !(f & gone) && f != all) {
            if (plain) {
                low = t.rawName(i);
                for (char& c : low)
                    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
            } else {
                low = t.name(i).toLower().toUtf8();
            }
            for (qsizetype k = 0; k < words.size(); ++k)
                if (!(f & (1u << k)) && low.contains(words.at(k))) f |= 1u << k;
        }
        found[i] = f;
        if (n.isFolder() || f != all || (w.type >= 0 && n.type != w.type)) continue;
        fits.push_back(i);
        out.bytes += n.size;
    }
    out.matching = qint64(fits.size());
    const size_t most = std::min(fits.size(), size_t(std::max(w.most, 0)));
    std::partial_sort(fits.begin(), fits.begin() + qptrdiff(most), fits.end(), [&t](quint32 a, quint32 b) {
        if (t.at(a).size != t.at(b).size) return t.at(a).size > t.at(b).size;
        const int c = t.rawName(a).compare(t.rawName(b));
        return c ? c < 0 : a < b;
    });
    fits.resize(most);
    out.files = std::move(fits);
    return out;
}

// ---- The tree map ----

void squarify(const double* sizes, int count, const QRectF& area, QRectF* out)
{
    double x = area.x(), y = area.y(), w = area.width(), h = area.height();
    double left = 0;
    for (int i = 0; i < count; ++i) left += sizes[i];
    for (int from = 0; from < count;) {
        // A row along the shorter side takes in blocks as long as that makes them squarer.
        const double side = std::min(w, h), scale = left > 0 ? w * h / left : 0;
        double sum = 0, worst = 0, smallest = 0, largest = 0;
        int to = from;
        for (; to < count; ++to) {
            const double s = sizes[to] * scale;
            const double lo = to == from ? s : std::min(smallest, s), hi = std::max(largest, s), all = sum + s;
            const double next = lo > 0 && all > 0 ? std::max(side * side * hi / (all * all), all * all / (side * side * lo)) : 1e300;
            if (to > from && next > worst) break;
            sum = all;
            smallest = lo;
            largest = hi;
            worst = next;
        }
        double row = 0;
        for (int i = from; i < to; ++i) row += sizes[i];
        const bool wide = w >= h;   // the row stands at the left; otherwise it lies at the top
        const double thick = to == count ? (wide ? w : h) : (left > 0 ? (wide ? w : h) * row / left : 0);
        double done = 0;
        for (int i = from; i < to; ++i) {
            const double a = row > 0 ? done / row : 0;
            done += sizes[i];
            const double b = i + 1 == to || row <= 0 ? 1 : done / row;
            if (wide) out[i] = QRectF(QPointF(x, y + h * a), QPointF(x + thick, y + h * b));
            else out[i] = QRectF(QPointF(x + w * a, y), QPointF(x + w * b, y + thick));
        }
        if (wide) {
            x += thick;
            w = std::max(0.0, w - thick);
        } else {
            y += thick;
            h = std::max(0.0, h - thick);
        }
        left -= row;
        from = to;
    }
}

namespace {
struct Layer {
    const Tree& t;
    const Look& look;
    const std::atomic_bool* stop;
    std::vector<Block>& out;

    void fill(quint32 folder, const QRectF& area, int depth)
    {
        if ((stop && *stop) || depth > 250) return;
        const quint32 *from = t.begin(folder), *to = t.end(folder);
        while (to > from && t.at(to[-1]).size <= 0) --to;
        if (from == to || area.width() <= 0 || area.height() <= 0) return;
        double all = 0;
        for (const quint32* n = from; n < to; ++n) all += double(t.at(*n).size);
        // What would be too small to be seen is one block at the end.
        const double enough = look.least * look.least * all / (area.width() * area.height());
        const quint32* rest = std::partition_point(from, to, [&](quint32 n) { return double(t.at(n).size) >= enough; });
        if (to - rest == 1) ++rest;
        std::vector<double> sizes;
        sizes.reserve(size_t(rest - from) + 1);
        double small = all;
        for (const quint32* n = from; n < rest; ++n) {
            sizes.push_back(double(t.at(*n).size));
            small -= sizes.back();
        }
        if (rest < to) {
            small = 0;
            for (const quint32* n = rest; n < to; ++n) small += double(t.at(*n).size);
            sizes.push_back(small);
        }
        std::vector<QRectF> places(sizes.size());
        squarify(sizes.data(), int(sizes.size()), area, places.data());
        for (size_t i = 0; i < places.size(); ++i) {
            if (rest < to && i + 1 == places.size()) {
                add(folder, places[i], depth, Block::Small, t.at(*rest).type);
                out.back().count = quint32(to - rest);
                out.back().end = quint32(out.size());
            } else {
                place(from[i], places[i], depth);
            }
        }
    }

    void place(quint32 node, const QRectF& r, int depth)
    {
        const Node& n = t.at(node);
        const size_t me = out.size();
        const bool titled = r.width() >= look.titledWidth && r.height() >= look.titledHeight;
        add(node, r, depth, !n.isFolder() ? Block::File : titled ? Block::Titled : Block::Plain, n.type);
        if (n.isFolder()) {
            const double strip = depth == 1 ? look.top : look.title, edge = look.edge;
            fill(node, titled ? r.adjusted(edge, strip, -edge, -edge) : r, depth + 1);
        }
        out[me].end = quint32(out.size());
    }

    void add(quint32 node, const QRectF& r, int depth, Block::Kind kind, quint16 type)
    {
        Block b;
        b.x = float(r.x());
        b.y = float(r.y());
        b.w = float(r.width());
        b.h = float(r.height());
        b.node = node;
        b.type = type;
        b.depth = quint8(std::min(depth, 255));
        b.kind = kind;
        out.push_back(b);
    }
};
}  // namespace

Map layOut(const Tree& t, quint32 root, const QRectF& area, const Look& look, const std::atomic_bool* stop)
{
    Map m;
    m.root = root;
    m.area = area;
    if (t.isEmpty() || root >= t.size() || area.width() < 1 || area.height() < 1) return m;
    Layer l{t, look, stop, m.blocks};
    l.add(root, area, 0, Block::Plain, t.at(root).type);
    l.fill(root, area, 1);
    m.blocks.front().end = quint32(m.blocks.size());
    if (stop && *stop) m.blocks.clear();
    return m;
}

int Map::at(double x, double y) const
{
    const auto has = [&](const Block& b) { return x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h; };
    if (blocks.empty() || !has(blocks.front())) return -1;
    int in = 0;
    for (quint32 i = 1, end = blocks.front().end; i < end;) {
        if (has(blocks[i])) {
            in = int(i);
            end = blocks[i].end;
            ++i;
        } else {
            i = blocks[i].end;
        }
    }
    return in;
}

int Map::of(quint32 node) const
{
    for (size_t i = 0; i < blocks.size(); ++i)
        if (blocks[i].node == node && blocks[i].kind != Block::Small) return int(i);
    return -1;
}

}  // namespace core::space
