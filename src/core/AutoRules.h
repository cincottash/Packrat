// Automatic Downloads, without its windows and without the network: what the feeds have, the rules, which entry fits a rule
// and why another one doesn't, what came already, and how much may come in a day.
//
// What must never happen, whatever a feed or a rule says:
// - that something comes nobody asked for: a rule is off until it is turned on, only what comes to the feeds after that
//   counts (or exactly the entries that were shown then), and a rule that was changed is off again;
// - that the same thing comes twice: every entry, torrent and episode that was once handed over is remembered for good;
// - that a bad rule fills the drive: Limits and roomLeft().
#pragma once

#include "Feed.h"
#include "ReleaseName.h"

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace core::autodl {

// ---- what a title says
struct Read {
    enum What { Other, Film, Episodes, Season, Day };   // Season: a whole one; Day: a show named by its dates
    What what = Other;
    QString title;              // "Bonanza"
    QString plain;              // the title as titles are compared: "bonanza"
    QString words;              // all of the name, likewise, with a space at either end: " bonanza s04e01 1080p web x264 grp "
    int year = 0, season = -1, lastSeason = -1;   // lastSeason: of several whole seasons
    QList<int> episodes;        // one; several of a double episode
    QDate day;
    int quality = 0;            // 2160, 1440, 1080, 720, 576, 480; 0: the name doesn't say
    bool again = false;         // a REPACK or a PROPER: the same once more, mended
    QString name() const;       // "Bonanza S04E01", "The General (1926)", "Dragnet, Season 2": short, for a sentence
    QStringList keys() const;   // what comes with it: "e|bonanza|4|1"; of a season "s|bonanza|2"
};
Read read(const QString& title);
QString episodeText(int season, int episode);            // "S04E01"
std::optional<QPair<int, int>> episodeTyped(const QString& text);   // "S04E01", "4x01", "s4e1", "4 1"

// ---- the feeds
struct Item {                   // an entry of one of the feeds
    feed::Entry entry;
    QString feed;               // the feed's id
    QDateTime seen;             // when Packrat saw it first
    bool before = false;        // it was there when the feed was read for the first time: nothing new
    bool kept = false;          // the feed doesn't have it any more, but it still waits for its turn
    bool linkLater = false;     // its link has a key in it and wasn't written down: it comes with the next look
    Read read;
    QString id() const { return feed + QLatin1Char('/') + entry.id; }
};
struct Feed {
    QString id, name;
    QString address;            // not in the file if it has a key in it: the app keeps it with the passwords then
    bool secret = false;
    QString etag, modified;     // what the server said about its last answer, so that it needn't send the same again
    QDateTime read;             // the last answer that was a feed
    QDateTime tried;            // the last look, whatever came of it
    QDateTime since;            // it has not answered since; invalid: it does
    int fails = 0;
    QString problem;            // why, as a sentence
    QString trouble;            // the same in two words: "No answer", "Refused"
    QDateTime notBefore;        // the server asked for patience
    bool broken = false;        // part of it couldn't be read
    QList<Item> items;          // as the feed has them
    QStringList gone;           // ids it had once: back again, they are nothing new
};
// When it is to be read next: after its interval; one that doesn't answer is asked less and less often.
QDateTime nextLook(const Feed& f, int minutes);
// What a look brought. first: the feed was never read before (or has a new address), so all of it is old. wanted: entries that
// wait for their turn stay even when the feed has dropped them, for a week. Gives the ids of those that are new.
QStringList take(Feed& f, const feed::Doc& doc, const QDateTime& now, const QSet<QString>& wanted = {});

// ---- the library: what is there already
struct Show {
    QString name;               // as the library has it
    QHash<int, QSet<int>> have, missing;   // season: its episodes
};
struct Library {
    enum From { Nothing, Check, Server };  // Server: Jellyfin was asked. Check: only what the last Media Inspection found missing
    From from = Nothing;
    QString server;             // "Media Server"
    QHash<QString, Show> shows;            // by their plain title
    QHash<QString, QString> films;         // "the general|1926": "The General"
    QSet<QString> asked;        // the plain titles the server was asked for
    bool hasFilm(const QString& plain, int year) const;
};
// "Media Server has seasons 1 to 3 of Bonanza. ..."; r: what a fitting entry says, or the rule's own words.
QString librarySentence(const Library& l, const Read& r);

// ---- the rules
enum class Which { All, New, Missing };
struct Rule {
    QString id, name;
    QString lookFor;            // words that are all in the name; a comma: one or the other
    QString notWith;            // "dubbed, cam, sample": none of them
    QList<int> qualities;       // the first is the best; empty: any
    bool repacks = false;       // a REPACK or PROPER goes before the others
    Which which = Which::All;
    int fromSeason = 1, fromEpisode = 1;   // Which::New
    qint64 most = 10LL << 30;   // bytes of each; 0: any size
    QStringList feeds;          // their ids; empty: all
    QString saveTo;             // empty: the engine's default folder
    bool on = false;
    bool changed = false;       // it was on, and is off because it was changed
    QDateTime since;            // on: since when
    QStringList also;           // ids of entries from before that were asked for when it was turned on
    QStringList passed;         // keys of what fitted then and wasn't asked for: it doesn't come in another version either
    bool sameAs(const Rule& r) const;      // finds the same: name, folder and the like don't count
};
QString qualityText(const QList<int>& l);  // "1080p or 720p", "Any Quality"
QString whichText(const Rule& r);          // "Only New Ones, from S04E01"
QString mostText(qint64 bytes);            // "Up to 3 GB Each", "Any Size"
QString problemOf(const Rule& r);          // why it can't be turned on; empty: it can

// ---- what came
struct Taken {
    enum State { Trying, Added, Failed };  // Trying: it was handed over and no answer has come yet
    QString item;               // the entry's id
    QString rule;               // the rule's id; empty: by hand
    QString title, feed, hash;  // feed: its name
    QStringList keys;
    qint64 bytes = -1;
    QDateTime at;
    State state = Added;
    int tries = 0;              // Failed: how often it was tried
    qint64 most = 0;            // a magnet link, whose real size only the engine finds out: how large it may be; 0: it was looked at
    QString problem;            // why it failed
};

class Book {                    // everything that is kept: auto_downloads.json
public:
    int minutes = 30;           // between two looks at a feed; 0: by hand
    QString perDay = QStringLiteral("n10");      // "n10": ten a day; "g50": 50 GB a day
    QList<Feed> feeds;
    QList<Rule> rules;
    QList<Taken> taken;         // the oldest first
    QStringList never;          // ids, hashes and names the user never wants

    Feed* feed(const QString& id);
    const Feed* feed(const QString& id) const;
    Rule* rule(const QString& id);
    const Rule* rule(const QString& id) const;
    const Item* item(const QString& id) const;
    QList<const Item*> items(const Rule* of = nullptr) const;   // of the feeds the rule looks at
    const Taken* takenItem(const Item& i) const;                // this very entry, or this torrent
    const Taken* takenKeys(const Read& r) const;                // what it brings came with another one
    bool isNever(const Item& i) const;
    void setNever(const Item& i, bool on);
    void touched() { m_indexed = -1; }                          // taken was changed from outside
    // Handed over from now on (at the first answer of the engine: added or not). One that failed counts again after a while.
    void begin(const Item& i, const Rule* r, const QDateTime& now);
    void end(const QString& item, bool ok, const QString& problem, const QDateTime& now, bool forGood = false);   // forGood: not tried again
    static constexpr int kTries = 4;
    static bool blocks(const Taken& t);                         // it came, or may have
    static QDateTime again(const Taken& t);                     // failed: when it may be tried next; invalid: never

    // How much may still come today. bytes: of the next one, -1: not known. Empty: it may; else why not, as a sentence.
    QString overLimit(qint64 bytes, const QDateTime& now) const;
    int leftToday(const QDateTime& now) const;        // how many may still come today
    int countToday(const QDateTime& now, qint64* bytes = nullptr) const;        // by rules only

    QByteArray toJson() const;
    bool fromJson(const QByteArray& json);     // false: this isn't one of its files. Everything that was Trying counts as added

private:
    void index() const;
    mutable QHash<QString, QList<int>> m_index;                 // what is remembered of each one that came: its place in taken
    mutable qsizetype m_indexed = -1;
};
QString perDayText(const QString& perDay);     // "At Most 10 a Day", "At Most 50 GB a Day"

// The free room that is left alone on a drive: a twentieth of it, 10 GB at least and 50 GB at most.
qint64 keepFree(qint64 total);
// coming: what torrents that are under way still bring. Empty: there is room; else why not, as a sentence.
QString roomLeft(qint64 free, qint64 total, qint64 coming, qint64 bytes, const QString& drive);

// ---- which entries fit
enum class Why { Fits, Came, Failed, Before, Never, OtherName, NotWith, Size, NoSize, Quality, NoQuality, NoLink, Same, InLibrary, Early, NoEpisode, NotMissing, NotKnown, Better };
struct Verdict {
    const Item* item = nullptr;
    Why why = Why::OtherName;
    QString text;               // "Would be downloaded", "Over 3 GB"
    bool near = false;          // its name fits, or almost: it is shown beside those that fit
    bool fits() const { return why == Why::Fits; }
};
// Every entry, in this order: those that fit, those with the right name, the others; the newest first among equals. A rule that is on
// takes only what came since; asOff: as if it was off, all of it.
QList<Verdict> judge(const Book& book, const Rule& rule, const Library& library, const QDateTime& now, bool asOff = false);
int fitting(const QList<Verdict>& l, qint64* bytes = nullptr);   // how many, and how large together
// Turned on: from now on, and with these entries of now (their ids). The others that fit now don't come in another version either.
void turnOn(Rule& r, const Book& book, const Library& library, const QStringList& also, const QDateTime& now);
// A feed was read for the first time: what fits the rules that are on was there before, in every version.
void passFirst(Book& book, const QString& feed, const Library& library, const QDateTime& now);
Rule ruleLike(const Item& i, const QString& id);                 // Make a Rule Like This
// The titles a library has to be asked for, for these rules: "Bonanza".
QStringList titlesOf(const Book& book, const QList<Rule>& rules);

// ---- words
QString ageText(const QDateTime& t, const QDateTime& now);       // "2 hours", "1 day"; "" for no date
QString sinceText(const QDateTime& t, const QDateTime& now);     // "3:00 PM", "yesterday", "December 27"
QString feedText(const Feed& f, const QDateTime& now);           // "42 entries, 8 minutes ago", "No answer since 3:00 PM"
QString ruleText(const Book& book, const Rule& r, const QDateTime& now, bool shown);   // "On, 2 downloaded this month"
QString cameText(const Taken& t, const QDateTime& now);          // "Downloaded today, 3:00 AM"

}  // namespace core::autodl
