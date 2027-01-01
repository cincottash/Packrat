// The user's own VPNs (VPN page > Custom VPNs): WireGuard and OpenVPN files added there, and the VPNs that are set up in
// Windows or in Linux' NetworkManager. The connecting is done by their own free programs: WireGuard for Windows, OpenVPN,
// Windows' rasdial, or nmcli. The files stay where they are; the app keeps only their names and places.
#pragma once

#include "NetAdapters.h"
#include "Settings.h"
#include "core/Vpn.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTimer>

class OwnVpns : public QObject {
    Q_OBJECT
public:
    struct Vpn {
        QString kind;                        // wireguard, openvpn, windows
        QString name, file, server, address;
        QString id;                          // NetworkManager's
        bool system = false;                 // set up in the system, not added here: it can't be renamed or removed here
        core::vpn::Phase phase = core::vpn::Phase::Off;
        QDateTime since;                     // seen coming up
        quint64 received = 0, sent = 0;      // bytes, while it is on
        QString problem;                     // why it can't be used
        bool slow = false;                   // connecting for longer than that usually takes
        QString key() const { return kind + QLatin1Char('/') + (id.isEmpty() ? name : id); }
        bool operator==(const Vpn&) const = default;
    };
    explicit OwnVpns(Settings& s, QObject* parent = nullptr);

    const QList<Vpn>& all() const { return m_all; }
    const Vpn* find(const QString& key) const;             // nullptr: gone
    const Vpn* connected() const;                          // the first one that is on
    void setWatched(bool on);                              // the page is shown: looked at every few seconds
    void look();
    QString add(const QString& file, QString* key = nullptr);   // empty; or why it can't be added
    QString fileProblem(const QString& file, QString* kind = nullptr) const;   // likewise, without adding it; kind: "wireguard", "openvpn"
    QString rename(const QString& key, const QString& name);    // likewise
    QString nameProblem(const QString& key, const QString& name) const;   // why it can't be called so; empty: it can
    QString remove(const QString& key);                    // from the list; the file stays. What putBack() takes; empty: it wasn't
    void putBack(const QString& removed);
    static QString logFile(const Vpn& v);                  // what its program wrote down about it; empty: there is none
    void connectTo(const QString& key);
    void disconnectFrom(const QString& key);

    static QString kindName(const QString& kind);          // "WireGuard", "OpenVPN", "Windows VPN"
    static QString program(const QString& kind);           // what connects it; empty: it has to be installed first
    static QString download(const QString& kind);          // where that comes from
    // Tests: stand-ins for the programs (by "wireguard", "openvpn", "rasdial", "nmcli"), and another home folder.
    static void setProgramForTests(const QString& name, const QString& path);
    static void setHomeForTests(const QString& folder);
    static void setPatienceForTests(int slowMs, int mostMs);   // when connecting is slow, and when it is given up
    void setSample(const QList<Vpn>& all);                 // pictures: these, and nothing is asked

signals:
    void changed();
    void message(const QString& text, bool detailed, bool bad = false);   // bad: something didn't work
    void programMissing(const QString& kind);              // Connect was pressed without its program

private:
    void say(const QString& key, core::vpn::Phase phase, const QString& problem = {});
    void put(QList<Vpn> now);
    void keep();
    void expect(const QString& key, bool on);
    static QString openvpnLog(const QString& name);
    QString whyNot(const Vpn& v) const;                    // it didn't come up
    void fail(const QString& key, const QString& name, const QString& why);
    core::vpn::Phase openvpnPhase(const QString& name, bool adapterIsUp) const;
    QString giveToOpenvpn(const QString& file) const;     // empty; or why it couldn't be

    Settings& m_s;
    QList<Vpn> m_all;
    QTimer m_poll;
    bool m_sample = false;
    struct Wish {
        bool on = false;
        QDateTime from;
    };
    QHash<QString, Wish> m_wishes;                         // asked for and not there yet
    QHash<QString, QElapsedTimer> m_trying;                // connecting, and since when
    QHash<QString, QDateTime> m_since;
    QHash<QString, QString> m_problems;
};
