// Automatic Downloads at work: reads the feeds in time, tries their entries on the rules that are on, and hands what fits to the
// torrent engine of the Torrents page, one after the other. Its rules and what is remembered are in core/AutoRules.h; the
// windows are in AutoTab.h.
//
// Every download that begins here goes through hand(), and there is no other way in: from pass() for a rule that is on, or from
// byHand() for an entry the user chose. Before anything is handed over it is looked at once more whether the rule is still on and
// still wants it, whether it may come today, whether there is room, whether the VPN is there if it has to be; and that it was
// taken is on the disk before the engine hears of it.
#pragma once

#include "WebFetch.h"
#include "core/AutoRules.h"
#include "core/Services.h"

#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

class AutoLibrary;
class TorrentEngine;
struct Settings;

class AutoDownloads : public QObject {
    Q_OBJECT
public:
    struct Room {                                                        // where a folder is
        qint64 free = -1, total = 0;                                     // bytes; -1: nobody knows
        qint64 coming = 0;                                               // what the torrents that are under way still bring there
        QString place;                                                   // "Drive X:"
    };
    // What the Torrents page knows and does.
    struct Host {
        std::function<TorrentEngine*()> engine;
        std::function<QString()> notReady;                               // why the engine takes nothing now, as a sentence; empty: it does
        std::function<QList<core::QbtTorrent>()> torrents;               // its list, as it was seen last
        std::function<QString()> folder;                                 // the folder chosen under Add Torrent; empty: the engine's own
        std::function<void(const QString& folder, std::function<void(const Room&)>)> room;
        std::function<void()> refresh;
        std::function<void(const QString& text, bool bad)> log;
    };

    explicit AutoDownloads(Settings& s, QObject* parent = nullptr);
    ~AutoDownloads() override;
    void setHost(const Host& h) { m_host = h; }
    AutoLibrary* library() const { return m_library; }
    void setFile(const QString& path);                                   // auto_downloads.json: read now, written from now on
    void start();                                                        // the timers run: feeds are read when they are due
    void showSample(const core::autodl::Book& b);                        // made-up ones: their addresses lead nowhere and are never asked
    void setClock(std::function<QDateTime()> f) { m_clock = std::move(f); }   // tests
    QDateTime now() const { return m_clock ? m_clock() : QDateTime::currentDateTime(); }

    const core::autodl::Book& book() const { return m_book; }

    // ---- feeds
    // Is there a feed at this address? then: what is in it, or why not. Nothing is kept.
    void tryAddress(const QString& address, std::function<void(const core::feed::Doc&, const WebFetch::Got&)> then);
    QString addFeed(const QString& address, const QString& name, const core::feed::Doc& doc, const WebFetch::Got& got);   // gives its id
    void renameFeed(const QString& id, const QString& name);
    void setAddress(const QString& id, const QString& address, const core::feed::Doc& doc, const WebFetch::Got& got);
    QStringList rulesOnlyWith(const QString& feed) const;                // the names of those that look at nothing else
    void removeFeed(const QString& id);
    void lookAt(const QString& id);                                      // now
    void lookAtAll();
    bool isLooking(const QString& id) const { return m_looking.contains(id); }
    QString addressToCopy(const QString& id);                            // the whole of it, with its key: for the clipboard only
    QString feedLine(const core::autodl::Feed& f, bool* bad = nullptr) const;
    void setMinutes(int minutes);

    // ---- rules
    QString addRule(core::autodl::Rule r);                               // it is off, whatever r says
    void setRule(const core::autodl::Rule& r);                           // its fields; one that finds something else now is off again
    void putBack(const core::autodl::Rule& r);                           // Undo of a change that turned it off: exactly as it was
    void removeRule(const QString& id);
    void restoreRule(const core::autodl::Rule& r, int place);            // Undo of a removal: it is off
    void turnOn(const QString& id, const QStringList& also);
    void turnOff(const QString& id);
    void setPerDay(const QString& perDay);
    QList<core::autodl::Verdict> tried(const core::autodl::Rule& r) const;

    // ---- entries
    void byHand(const QString& item);                                    // Download This One
    void setNever(const QString& item, bool on);
    QString waitsFor(const QString& item) const { return m_waiting.value(item); }   // why an entry that fits hasn't come yet
    int waiting() const { return int(m_waiting.size()); }
    QString nothingMay() const;                                          // why nothing at all is handed over now; empty: it may

    void pass();                                                         // what fits the rules that are on, as far as it may come now
    void torrentsCame(const QList<core::QbtTorrent>& list);              // the engine's list: is anything larger than it said?
    void saveNow();

    static bool isMadeUp(const QString& address);                        // ends in ".example": there is no such place

    const core::autodl::Feed* feedAt(const QString& address);          // the one with this address

signals:
    void changed();                                                      // anything: at most every 100 ms
    void byHandDone(const QString& title, bool ok, const QString& said);
    void showWanted();                                                   // a click on one of them in the list of jobs

private:
    struct Hand {
        QString item, rule;                                              // rule empty: by hand
        QString title;
        int number = 0;
    };
    void touch(bool save = true);
    bool write();
    void tick();
    void look(core::autodl::Feed& f);
    void took(const QString& id, const WebFetch::Got& got, const core::feed::Doc& doc);
    void askLibrary();
    QString address(const core::autodl::Feed& f) const;
    void hand(const QString& item, const QString& rule);
    void fetched(const Hand& h, const WebFetch::Got& got);
    void withRoom(const Hand& h, const QString& magnet, const QByteArray& torrent);
    void give(const Hand& h, const QString& magnet, const QByteArray& torrent);
    void given(const Hand& h, bool ok, const QString& said);
    void fail(const Hand& h, const QString& why, bool forGood);
    void hold(const Hand& h, const QString& why, int seconds);
    bool stillWanted(const Hand& h) const;
    core::autodl::Item* item(const QString& id);
    void nextSoon();
    void report();                                                       // what waits, in the window's list of jobs
    void log(const QString& text, bool bad = false) const;
    QString engineName() const;

    Settings& m_s;
    Host m_host;
    AutoLibrary* m_library;
    WebFetch* m_web;
    core::autodl::Book m_book;
    QString m_file;
    std::function<QDateTime()> m_clock;
    bool m_started = false, m_unsaved = false, m_canWrite = true;
    QTimer m_tick, m_saveSoon, m_changedSoon, m_passSoon, m_noAnswer, m_askSoon;
    QHash<QString, QString> m_addresses;                                 // of the feeds with a key in it: kept with the passwords
    QSet<QString> m_looking;
    QHash<QString, QString> m_feedWaits;                                 // feeds that wait for the VPN: why
    QHash<QString, QString> m_waiting;                                   // entries that wait: why
    QHash<QString, QPair<QDateTime, QString>> m_held;                    // ... that aren't tried again before a time
    QStringList m_byHand;
    Hand m_now;                                                          // what is being handed over
    int m_number = 0;
};
