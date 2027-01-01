// What On the Way to Jellyfin asks Jellyfin: to look for new files in the libraries they went to, and whether it has them
// now. With the sign-in of the Jellyfin page, or, without one, with the address and API key from Settings > Jellyfin.
#pragma once

#include "JellyfinClient.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class QNetworkAccessManager;

class WayJellyfin : public QObject {
    Q_OBJECT
public:
    struct Wanted {
        QString key;                                 // core::way::File::key
        QString target;                              // "Movies/Faust (1926)/Faust (1926).mkv"
        QString to;                                  // "Media Server:/Media_10/Movies/Faust (1926)/Faust (1926).mkv"
    };
    struct Found {
        QString id;
        bool poster = false, words = false;
    };
    struct Answer {
        bool answered = false;
        QString why;                                 // it didn't
        QHash<QString, Found> found;                 // by Wanted::key
        QStringList notAsked;                        // too many at once: later
        bool scanning = false;                       // it is still looking through a library
        QStringList nowhere;                         // no library seems to look into the folder it is in
    };
    explicit WayJellyfin(Settings& s, QObject* parent = nullptr);
    void setClient(JellyfinClient* c);
    void wake();                                     // the sign-in that was kept is used from now on
    bool withKey() const;                            // no sign-in, but an address and a key
    void setKeyForTests(const QString& key)
    {
        m_key = key;
        m_keyFixed = true;
    }
    bool known() const { return withKey() || (m_client && m_client->isSignedIn()); }

    QString problem(bool scan) const;                // why it can't be asked (scan: to look for files) now; empty: it can
    QString pageOf(const QString& item) const;       // its page in the browser; empty: not known
    QString missing(bool scan) const;                // ... only what a person has to do about it: sign in, or be an administrator
    void scan(const QList<Wanted>& l, std::function<void(bool ok, const QString& why)> done);
    void find(const QList<Wanted>& l, std::function<void(const Answer&)> done);

    static int likeness(const QJsonObject& library, const Wanted& w);                    // how surely the file is in one of its folders; 0: not
    static QStringList librariesFor(const QJsonArray& folders, const QList<Wanted>& l);   // their ids; empty: all of them
    static bool isFile(const QString& path, const QString& target);   // Jellyfin's path of an item, and ours in the source folder

signals:
    void changed();                                  // signed in, away, back
    void libraryChanged();                           // a scan has ended, or titles came

private:
    using Query = JellyfinClient::Query;
    using Then = JellyfinClient::Then;
    void ask(const QByteArray& verb, const QString& path, const Query& q, Then then);
    struct Search;
    void next(std::shared_ptr<Search> s);
    QString base() const;                            // the address from Settings, without a "/" at its end

    Settings& m_s;
    QPointer<JellyfinClient> m_client;
    QNetworkAccessManager* m_net;
    bool m_keyAway = false;                          // with the key: the last question had no answer
    QString m_keyWhy;
    mutable QString m_key;                           // from the credential store
    mutable QElapsedTimer m_keyAt;
    bool m_keyFixed = false;
    bool m_scanned = false;
};
