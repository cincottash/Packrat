// What the VPN page knows without asking anybody: where a VPN's locations are ("usa-st.-louis": USA - St. Louis, its flag,
// its place on the map), and how to read what ExpressVPN's expressvpnctl and Windscribe's windscribe-cli answer, WireGuard
// and OpenVPN files, and the lists Windows and NetworkManager have of the VPNs set up there.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace core::vpn {

// ---------------------------------------------------------------------------------------------------------------
// Places

struct Country {
    QString code;                    // "us": its flag
    QString name;                    // "USA"
    double lat = 0, lon = 0;         // about its middle
};
const QList<Country>& countries();
const Country* countryOf(const QString& code);       // nullptr: none
const Country* countryNamed(const QString& name);    // also "United States", "US East" (Windscribe's regions)

struct Place {
    QString id;                      // what the tool is given: "usa-washington-dc", "Washington DC"
    QString code;                    // "us"; empty: no country
    QString country, city;           // "USA", "Washington DC"; without a city: the whole country
    QString note;                    // "via UK", "The Tombs"
    double lat = 0, lon = 0;
    bool located = false;            // lat and lon are known
    bool paid = false;               // not in the free plan
    bool off = false;                // can't be chosen right now
    QString name() const;            // "USA - Washington DC", "India (via UK)"
    bool operator==(const Place&) const = default;
};

// ---------------------------------------------------------------------------------------------------------------
// ExpressVPN and Windscribe

enum class Phase { Off, Connecting, On, Interrupted, Disconnecting };

Place expressPlace(const QString& id);
QList<Place> expressPlaces(const QString& regions);  // `get regions`, without "smart"
struct ExpressStatus {                               // `status`
    bool known = false, signedIn = true, expired = false;
    Phase phase = Phase::Off;
    QString location;                                // "Smart (usa-washington-dc)"
    QString protocol;                                // in use, while connected
};
ExpressStatus expressStatus(const QString& text);
Phase expressPhase(const QString& word);             // `get connectionstate`
QString expressProtocol(const QString& key);         // "lightwayudp" -> "Lightway UDP"

struct Speed {                                       // `speedtest`; below 0: not measured (yet)
    double down = -1, up = -1, latency = -1, jitter = -1, loss = -1;
    QString rating, doing, error;                    // doing: "Testing the download…"
    bool take(const QString& line);                  // one line of what it writes; false: nothing new in it
};

struct WindscribeStatus {                            // `status`
    bool known = false, signedIn = false, signingIn = false;
    Phase phase = Phase::Off;
    QString signInError, error;                      // of the sign-in, of the connection
    QString place, note;                             // "New York", "checking the connection"
    QString protocol, port, address;
    bool addressIsVpn = false;
    QString firewall;                                // On, Off, Always On
    double used = -1, most = -1;                     // bytes of data this month; most below 0: no limit
    bool unlimited = false;
    bool internet = true;
    QString update;                                  // a new version
};
WindscribeStatus windscribeStatus(const QString& text);
QList<Place> windscribePlaces(const QString& locations);
double bytesOf(const QString& amount);               // "1.20 GB"; -1: not an amount

// ---------------------------------------------------------------------------------------------------------------
// The user's own VPNs

struct Config {
    QString kind;                    // wireguard, openvpn; empty: neither
    QString server;                  // "vpn.example.org"
    QString address;                 // this computer's in the VPN: "10.8.0.2"
    QStringList files;               // OpenVPN: the files it names ("ca.crt"), as it writes them
    QString problem;                 // why it can't be used
};
Config readConfig(const QString& fileName, const QString& text);
struct SystemVpn {
    QString name, server, id, kind;  // kind: windows; wireguard, openvpn (NetworkManager)
    bool on = false;
};
QList<SystemVpn> phonebook(const QString& pbk);      // Windows: rasphone.pbk
QList<SystemVpn> networkManager(const QString& list);   // nmcli -t -f NAME,UUID,TYPE,ACTIVE connection show

// "2 h 14 min", "6 h", "12 min", "0 min"
// Why OpenVPN didn't connect, from its log, in plain words; empty: nothing in it that is known.
QString openvpnProblem(const QString& log);
QString hours(qint64 seconds);

}  // namespace core::vpn
