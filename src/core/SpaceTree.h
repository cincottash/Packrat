// What takes up space on a server: every folder and file below a place, read from the output of one `find`, with the sums
// of each folder, the file types, the biggest files and the blocks of the tree map. No window and no network in here.
//
// Two million files have to fit into 400 MB and be there without a wait: a file is a small record that only knows the
// place of its name in one long row of bytes, and nothing is looked up twice. A tree never changes: what is moved to the
// Trash gives a new one (without()), so other threads can go on painting the old one.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QRectF>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QIODevice;

namespace core::space {

class Tree;
Tree load(QIODevice* from, const std::atomic_bool* stop);

inline constexpr quint32 kNone = 0xffffffffu;

enum Flag : quint8 {
    IsFolder = 1,
    IsLink = 2,              // a symbolic link: not followed
    IsClosed = 4,            // a folder that couldn't be read
    HasTwins = 8,            // a file with more than one name (hard links) ...
    IsTwin = 16,             // ... which is counted at another one of them: 0 bytes here
    IsGone = 32,             // moved to the Trash meanwhile
    IsOdd = 64,              // its name isn't text (not UTF-8): it can't be named to a command
};

struct Node {
    qint64 size = 0;         // bytes; of a folder: of everything in it, and its own few KB, as `du` counts
    qint64 disk = 0;         // the space it takes on the drive
    quint32 name = 0;        // where its name begins, in the row of names
    quint32 parent = kNone;
    quint32 first = 0;       // of a folder: its entries are order[first ... first + count - 1], the largest first
    quint32 count = 0;
    quint32 modified = 0;    // seconds since 1970; of a folder: the newest file's in it
    quint32 files = 0;       // in a folder, all the way down
    quint32 folders = 0;
    quint16 nameLength = 0;
    quint16 type = 0;        // of a file: its place in types(); of a folder: its largest entry's
    quint8 flags = 0;
    bool isFolder() const { return flags & IsFolder; }
};

struct Type {
    QString ending;          // "mkv"; empty: files without one
    qint64 size = 0, disk = 0;
    quint32 files = 0;
};

// Where and when a tree was read, kept with it.
struct About {
    QString server;          // by name
    QString place;           // what was chosen: a folder's path, or kWhole
    QString title;           // what it is called: "Media", "System Drive"
    qint64 when = 0;         // ms since 1970
    int seconds = 0;         // how long it took
    qint64 total = 0, free = 0;   // of the drive (or of all drives); total 0: not known
    QStringList closed;      // folders that couldn't be read (the first 200)
    int closedCount = 0;
    bool operator==(const About&) const = default;
};
inline const QString kWhole = QStringLiteral("*");   // About::place: all of the server's drives

class Tree {
public:
    bool isEmpty() const { return m_nodes.empty(); }
    quint32 size() const { return quint32(m_nodes.size()); }     // records, the ones that are gone too
    const Node& at(quint32 i) const { return m_nodes[i]; }
    const Node& root() const { return m_nodes.front(); }
    // The entries of a folder, the largest first.
    const quint32* begin(quint32 folder) const { return m_order.data() + m_nodes[folder].first; }
    const quint32* end(quint32 folder) const { return begin(folder) + m_nodes[folder].count; }
    QByteArray rawName(quint32 i) const;                          // as the server has it
    QString name(quint32 i) const;                                // as text; the root's: the last part of its path
    QString path(quint32 i) const;                                // "/srv/media/Movies"
    QString folderOf(quint32 i) const;                            // the path of the folder it is in
    quint32 find(const QString& path) const { return findRaw(path.toUtf8()); }   // kNone: not in it (or gone)
    quint32 findRaw(const QByteArray& path) const;
    bool isIn(quint32 i, quint32 folder) const;                   // the folder itself counts too
    bool isThere(quint32 i) const;                                // neither it nor a folder around it is gone
    quint32 twinOf(quint32 i) const;                              // the name that a twin (IsTwin) is counted at
    const std::vector<Type>& types() const { return m_types; }
    std::vector<quint16> typesBySize() const;                     // the ones with files, the largest first
    qint64 bytesOfFiles() const;                                  // all types together

    const About& about() const { return m_about; }
    void setAbout(const About& a) { m_about = a; }

    // The same without these (moved to the Trash), and with them again. What has another name that stays is counted there.
    Tree without(const std::vector<quint32>& gone) const { return changed(gone, true); }
    Tree with(const std::vector<quint32>& back) const { return changed(back, false); }

    qint64 memory() const;                                        // bytes, about

private:
    friend class Builder;
    friend class Reader;
    friend bool save(const Tree& t, QIODevice* to);
    friend Tree load(QIODevice* from, const std::atomic_bool* stop);
    Tree changed(const std::vector<quint32>& these, bool gone) const;
    void ownOnly();                                               // takes out of each folder's sums what is in it ...
    void addUp();                                                 // ... and works out all sums, the types and the order
    std::vector<Node> m_nodes;
    std::vector<quint32> m_order;
    QByteArray m_names;
    std::vector<Type> m_types;
    std::vector<std::pair<quint32, quint32>> m_twins;             // (which file, node), sorted: the names of one file together
    About m_about;
};
using TreePtr = std::shared_ptr<const Tree>;

// Puts a tree together, entry by entry. (Reader and load() use it.)
class Builder {
public:
    explicit Builder(const QByteArray& root);
    // An entry by its full path. twins: how many names the file has; id: which file it is (its drive and its number there).
    void add(const QByteArray& path, char kind, qint64 size, qint64 blocks, quint32 modified, quint32 twins, const QByteArray& id);
    void startsAt(const QByteArray& path) { m_starts.append(path); }   // another folder that is read by itself: its entry comes twice
    qint64 files() const { return m_files; }
    Tree finish();

private:
    friend Tree load(QIODevice* from, const std::atomic_bool* stop);
    quint32 child(quint32 folder, const char* name, qsizetype length) const;
    quint32 put(quint32 parent, const char* name, qsizetype length, quint8 flags);
    void goInto(quint32 folder, const QByteArray& path, qsizetype length);
    quint16 typeOf(const char* name, qsizetype length);
    Tree m_tree;
    QByteArray m_root;                                            // without the "/" at its end ("" for "/")
    std::vector<std::pair<quint32, qsizetype>> m_way;             // the folders down to where we are, and how long each path is
    QByteArray m_at;                                              // ... that path
    QList<QByteArray> m_starts;
    QByteArray m_twice;                                           // a folder that was read already (one drive at two places)
    QHash<QByteArray, quint16> m_endings;
    QHash<QByteArray, quint32> m_same;                            // files with several names: id -> which
    qint64 m_files = 0;
};

// ---- The scan ----

// Reads these folders (each on its own drive only), at the lowest priority the server has. Only a question: nothing on the
// server is changed.
QString scanCommand(const QStringList& folders);

// What that prints, as it comes in: it may be cut anywhere.
class Reader {
public:
    explicit Reader(const QStringList& folders);
    void feed(const char* data, qsizetype size);
    void feed(const QByteArray& data) { feed(data.constData(), data.size()); }
    qint64 files() const { return m_builder.files(); }
    // errors: what `find` said on its other line. Nothing came at all: an empty tree.
    Tree finish(const QByteArray& errors);

private:
    void take(const char* entry, qsizetype size);
    Builder m_builder;
    QByteArray m_rest;                                            // the beginning of an entry whose end hasn't come yet
    bool m_any = false;
};
// The folders that `find` couldn't look into, by its own words. (Not the ones that went away while it looked.)
QList<QByteArray> closedFolders(const QByteArray& errors);
// Why nothing came: a sentence.
QString whyNoScan(const QByteArray& errors, const QStringList& folders);

// ---- Kept on this PC ----

bool save(const Tree& t, QIODevice* to);
// Checked while it is read: a file that is broken, cut off or from another version gives nothing.
Tree load(QIODevice* from, const std::atomic_bool* stop = nullptr);
About loadAbout(QIODevice* from);                                 // only what it is about; when 0: not a kept scan
QString keptName(const QString& server, const QString& place);    // the file's name for that server and place

// ---- The biggest files ----

struct Wanted {
    QString text;                                                 // words that have to be in its name or a folder's around it
    int type = -1;                                                // a place in types(); -1: all
    int most = 1000;
    bool operator==(const Wanted&) const = default;
};
struct Biggest {
    std::vector<quint32> files;                                   // the largest first
    qint64 matching = 0;                                          // how many there are, also beyond `most`
    qint64 bytes = 0;                                             // ... all of them together
};
Biggest biggest(const Tree& t, const Wanted& w, const std::atomic_bool* stop = nullptr);

// ---- The tree map ----

// Rectangles as near to squares as can be (squarified): sizes from the largest to the smallest, all above 0. They fill
// the area, none is over another, and each is as large as its share.
void squarify(const double* sizes, int count, const QRectF& area, QRectF* out);

struct Block {
    enum Kind : quint8 {
        File,
        Titled,        // a folder with its name in a strip
        Plain,         // a folder too small for that: only what is in it
        Small          // the rest of a folder, each too small to be seen: `node` is the folder
    };
    float x = 0, y = 0, w = 0, h = 0;
    quint32 node = 0;
    quint32 end = 0;                                              // the blocks up to there are in this one
    quint32 count = 0;                                            // Small: how many
    quint16 type = 0;
    quint8 depth = 0;
    Kind kind = File;
    QRectF rect() const { return QRectF(x, y, w, h); }
};
struct Look {
    double top = 22, title = 18;                                  // the strips: of the folders at the top, of the others
    double edge = 3;                                              // around what is in a titled folder
    double least = 3;                                             // blocks below it are drawn as one
    double titledWidth = 44, titledHeight = 36;                   // smaller folders have no strip
};
struct Map {
    quint32 root = 0;
    QRectF area;
    std::vector<Block> blocks;                                    // a folder before what is in it
    int at(double x, double y) const;                             // the innermost block there; -1: none
    int of(quint32 node) const;                                   // -1: it has none of its own
};
Map layOut(const Tree& t, quint32 root, const QRectF& area, const Look& look = {}, const std::atomic_bool* stop = nullptr);

}  // namespace core::space
