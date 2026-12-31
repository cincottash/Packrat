// Fetches a feed or a .torrent file for Automatic Downloads: small things from addresses that somebody else wrote. So it
// has limits (size, time, redirects), it never follows a safe address to an open one, it never lets a public page lead it into the
// home network, and what it says when something goes wrong has no key of an address in it.
//
// Only Through the VPN (the Torrents page): an ordinary web request goes the way Windows chooses for it. So it is made only while
// that way is the VPN, this is looked at again before each redirect, and a request that is under way when the VPN goes is cut off.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

class WebFetch : public QObject {
    Q_OBJECT
public:
    struct Want {
        QString address;
        QString etag, modified;                // of the last answer: "nothing has changed" is an answer too
        QString accept;                        // which kinds of answer
        qint64 most = 8 * 1024 * 1024;         // bytes
        bool onlyVpn = false;
        bool atHome = false;                   // it may be in the home network (an address the user typed, or one of a feed that is there)
    };
    struct Got {
        bool ok = false;
        bool unchanged = false;
        bool waits = false;                    // the VPN isn't there: nothing was sent, or it was cut off
        QByteArray body;
        QString etag, modified;
        QString magnet;                        // it led to a magnet link
        QUrl from;                             // where the answer came from at last
        QString problem, trouble;              // why it didn't come, as a sentence and in two words ("No answer")
        QDateTime notBefore;                   // the server asked not to come back earlier
        bool gone = false;                     // asking again won't help: it isn't there, or refused
    };
    using Then = std::function<void(const Got&)>;

    explicit WebFetch(QObject* parent = nullptr);
    void get(const Want& want, Then then);     // answers on the GUI thread, never before get() has returned
    void stop();                               // everything that is under way ends without an answer
    int running() const { return int(m_all.size()); }

    // Why a web request doesn't go out through a VPN now; empty: it does.
    static QString vpnProblem();
    static bool isAtHome(const QUrl& u);       // this computer or its network, by what the address says
    static constexpr int kMostTime = 45000;    // ms, for all of it
    static constexpr int kRedirects = 5;

private:
    struct One {
        Want want;
        Then then;
        QUrl at;
        int hops = 0;
        QTimer* time = nullptr;
        QNetworkReply* reply = nullptr;
        QByteArray body;
    };
    void next(int id);
    void finished(int id);
    void end(int id, const Got& got);
    void watch();

    QNetworkAccessManager* m_net;
    QHash<int, One> m_all;
    int m_last = 0;
    QTimer m_watch;                            // looks at the VPN once a second while something is under way
};
