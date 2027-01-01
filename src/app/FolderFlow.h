// The staging, source and target folders and what goes where (core/FolderLinks.h), as every page uses them: with the usual
// ones filled in, what is in them, the free space there, and the target folder chosen for a show that could go to several.
// The card Folders (FlowCard) changes them, on Staging and on Transfer; changed() reaches whoever uses them.
#pragma once

#include "Settings.h"
#include "core/FolderLinks.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <functional>
#include <optional>

class SshConnection;
namespace core { class SshSession; }

class FolderFlow : public QObject {
    Q_OBJECT
public:
    using Links = core::links::Links;
    using Source = core::links::Source;
    using Target = core::links::Target;
    static FolderFlow& it();

    // ---- The links
    static Links of(const Settings& s);                       // in use now, the usual ones with them
    static QString usualStaging();                            // the torrent program's download folder, or Downloads
    static QString usualSource(const QString& staging);       // "Ready for Jellyfin" beside it
    // One change, by the places that of() gives. What is usual in these parts becomes the person's own with it.
    enum Part { Staging = 1, Sources = 2, Targets = 4 };
    void change(Settings& s, int parts, const std::function<void(Links&)>& how);
    void serverRenamed(Settings& s, const QString& from, const QString& to);

    // ---- Targets
    static QString holds(const Settings& s, const Target& t);   // movies, tv, music; empty: everything, or not known
    static const core::SshProfile* server(const Settings& s, const QString& name);
    static QList<Target> targetsFor(const Settings& s, const Source& from, const QString& name);   // name: inside that source folder
    static QString placeOf(const Settings& s, const Source& from, const Target& t, const QString& name);   // as SentFiles keeps it
    static QString shown(const Target& t);                     // "/drive1/TV", "E:\TV"
    static QString longName(const Target& t);                  // "/drive1/TV on Media Server"
    static QString problem(const Settings& s, const Target& t);   // why nothing can be sent there, as far as it is known without asking

    // ---- Which of several (kept with the settings until all of it has arrived)
    static std::optional<Target> chosen(const Settings& s, const QString& source, const QString& item);
    void choose(Settings& s, const QString& source, const QString& item, const Target& t);
    void forget(Settings& s, const QString& source, const QString& item);
    // Where it goes: the only one there is, or the chosen one; empty: none, or the person has to say.
    static std::optional<Target> goesTo(const Settings& s, const Source& from, const QString& name);

    // ---- Room
    struct Room {
        qint64 free = -1;                                      // -1: not known
        QString drive;                                         // targets with the same one share it
        QDateTime when;
    };
    Room room(const Settings& s, const Target& t) const;
    void setRoom(Settings& s, const Target& t, const Room& r);
    static Room askRoom(core::SshSession& s, const QString& folder);   // on a connection's thread
    void askRooms(Settings& s, SshConnection* conn, const QString& server);   // over a connection that is open anyway

    // ---- What is in the folders of this PC, looked at on a thread
    struct Fact {
        QString problem;                                       // the folder isn't there ...
        int films = 0, episodes = 0, videos = 0;
        bool known = false;
    };
    Fact fact(const QString& folder) const { return m_facts.value(folder); }
    void look(const Settings& s);                              // looked() when it is done
    void lookSoon() { emit lookWanted(); }                     // what is in them has changed

signals:
    void changed();                                            // other links
    void chosenChanged();
    void roomsChanged();
    void looked();
    void lookWanted();
    void edited();                                             // the settings want to be saved

private:
    QHash<QString, Fact> m_facts;
    QHash<QString, Room> m_roomsHere;                          // of the targets on this PC
    int m_looks = 0;
};
