#include "Vpn.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace core::vpn {

namespace places {
QString asId(const QString& name);
}
bool locate(Place& p, const QString& cityId);   // VpnPlaces.cpp

namespace {

// "washington-dc" -> "Washington DC", "isle-of-man" -> "Isle of Man", "via-uk" -> "via UK"
QString words(const QString& id, bool startLow = false)
{
    static const QStringList upper = {QStringLiteral("dc"), QStringLiteral("cbd"), QStringLiteral("uk"), QStringLiteral("usa"), QStringLiteral("uae")};
    static const QStringList low = {QStringLiteral("and"), QStringLiteral("of"), QStringLiteral("the"), QStringLiteral("de"), QStringLiteral("via")};
    QStringList out;
    for (const QString& w : id.split(QLatin1Char('-'), Qt::SkipEmptyParts)) {
        if (upper.contains(w)) out << w.toUpper();
        else if (low.contains(w) && (startLow || !out.isEmpty())) out << w;
        else out << w.left(1).toUpper() + w.mid(1);
    }
    return out.join(QLatin1Char(' '));
}

// "WireGuard:443" -> WireGuard, 443
void splitPort(const QString& text, QString* name, QString* port)
{
    const qsizetype colon = text.lastIndexOf(QLatin1Char(':'));
    *name = colon < 0 ? text : text.left(colon);
    *port = colon < 0 ? QString() : text.mid(colon + 1);
}

// The host of "vpn.example.org:51820", "[2001:db8::1]:51820"
QString hostOf(const QString& endpoint)
{
    if (endpoint.startsWith(QLatin1Char('['))) return endpoint.section(QLatin1Char(']'), 0, 0).mid(1);
    const qsizetype colon = endpoint.lastIndexOf(QLatin1Char(':'));
    return colon < 0 ? endpoint : endpoint.left(colon);
}

}  // namespace

QString Place::name() const
{
    QString s = country;
    if (!city.isEmpty()) s += QStringLiteral(" - ") + city;
    if (!note.isEmpty()) s += QStringLiteral(" (%1)").arg(note);
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// ExpressVPN

Place expressPlace(const QString& given)
{
    Place p;
    p.id = given.trimmed();
    const QString id = p.id.toLower();
    // The longest country's name it starts with: "south-korea-2".
    static const QList<std::pair<QString, const Country*>> starts = [] {
        QList<std::pair<QString, const Country*>> l;
        for (const Country& c : countries()) l.emplaceBack(places::asId(c.name), &c);
        return l;
    }();
    const Country* c = nullptr;
    QString rest = id;
    qsizetype longest = 0;
    for (const auto& [start, country] : starts) {
        if (start.size() <= longest || !id.startsWith(start)) continue;
        if (id.size() > start.size() && id.at(start.size()) != QLatin1Char('-')) continue;
        c = country;
        longest = start.size();
        rest = id.mid(start.size() + 1);
    }
    if (!c) {                                            // "gaming-europe"
        p.country = words(id);
        return p;
    }
    p.code = c->code;
    p.country = c->name;
    if (rest.startsWith(QLatin1Char('(')) && rest.endsWith(QLatin1Char(')'))) {   // "india-(via-uk)"
        p.note = words(rest.mid(1, rest.size() - 2), true);
        rest.clear();
    }
    static const QRegularExpression numbered(QStringLiteral("^(.*?)-?(\\d+)$"));
    QString number;
    if (const auto m = numbered.match(rest); m.hasMatch()) {
        rest = m.captured(1);
        number = m.captured(2);
    }
    if (!locate(p, rest) && !rest.isEmpty()) p.city = words(rest);
    if (!number.isEmpty()) p.city = p.city.isEmpty() ? number : p.city + QStringLiteral(" - ") + number;
    return p;
}

QList<Place> expressPlaces(const QString& regions)
{
    QList<Place> out;
    for (const QString& line : regions.split(QLatin1Char('\n'))) {
        const QString id = line.trimmed();
        if (id.isEmpty() || id == QLatin1String("smart") || id.contains(QLatin1Char(' ')) || id.endsWith(QLatin1Char(':'))) continue;
        out << expressPlace(id);
    }
    return out;
}

Phase expressPhase(const QString& word)
{
    const QString w = word.trimmed().toLower();
    if (w == QLatin1String("connected") || w.startsWith(QLatin1String("connected to "))) return Phase::On;
    if (w == QLatin1String("connecting") || w == QLatin1String("reconnecting") || w.startsWith(QLatin1String("connecting")) || w == QLatin1String("disconnectingtoreconnect"))
        return Phase::Connecting;
    if (w == QLatin1String("interrupted")) return Phase::Interrupted;
    if (w.startsWith(QLatin1String("disconnecting"))) return Phase::Disconnecting;
    return Phase::Off;
}

ExpressStatus expressStatus(const QString& text)
{
    ExpressStatus s;
    QString state;
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        const QString l = raw.trimmed();
        if (l.isEmpty()) continue;
        const auto value = [&l](const char* label) { return l.startsWith(QLatin1String(label), Qt::CaseInsensitive) ? l.mid(qsizetype(qstrlen(label))).trimmed() : QString(); };
        if (const QString v = value("Location:"); !v.isEmpty()) s.location = v;
        else if (const QString v2 = value("Protocol in use:"); !v2.isEmpty()) s.protocol = v2;
        else if (l.contains(QLatin1String("not logged in"), Qt::CaseInsensitive)) s.signedIn = false;
        else if (l.contains(QLatin1String("subscription expired"), Qt::CaseInsensitive)) s.expired = true;
        else if (state.isEmpty() && !l.contains(QLatin1Char(':'))) state = l;
    }
    s.known = !state.isEmpty() || !s.signedIn || s.expired;
    s.phase = expressPhase(state);
    // "Connected", or in newer versions "Connected to Smart (usa-washington-dc)".
    if (s.phase == Phase::On && s.location.isEmpty() && state.size() > 13) s.location = state.mid(13).trimmed();
    return s;
}

QString expressProtocol(const QString& key)
{
    static const QList<std::pair<QString, QString>> names = {
        {QStringLiteral("auto"), QStringLiteral("Automatic")},         {QStringLiteral("lightwayudp"), QStringLiteral("Lightway UDP")},
        {QStringLiteral("lightwaytcp"), QStringLiteral("Lightway TCP")}, {QStringLiteral("openvpnudp"), QStringLiteral("OpenVPN UDP")},
        {QStringLiteral("openvpntcp"), QStringLiteral("OpenVPN TCP")},   {QStringLiteral("wireguard"), QStringLiteral("WireGuard")},
    };
    QString k = key.trimmed().toLower();
    k.remove(QLatin1Char(' ')).remove(QLatin1Char('-')).remove(QLatin1Char('_'));
    for (const auto& [id, name] : names)
        if (id == k) return name;
    return key.trimmed();
}

bool Speed::take(const QString& line)
{
    const QString l = line.simplified();
    if (l.isEmpty()) return false;
    static const QRegularExpression value(QStringLiteral("^(Latency|Jitter|Loss|Download|Upload): ?(-?\\d+(?:[.,]\\d+)?) ?(%|ms|Mbps)?$"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = value.match(l); m.hasMatch()) {
        const double n = m.captured(2).replace(QLatin1Char(','), QLatin1Char('.')).toDouble();
        switch (m.captured(1).at(0).toLower().unicode()) {
        case 'd': down = n; break;
        case 'u': up = n; break;
        case 'j': jitter = n; break;
        default: (m.captured(1).at(1).toLower() == QLatin1Char('a') ? latency : loss) = n; break;
        }
        return true;
    }
    if (l.startsWith(QLatin1String("Rating:"), Qt::CaseInsensitive)) rating = l.mid(7).trimmed();
    else if (l.contains(QLatin1String("ping"), Qt::CaseInsensitive) && l.endsWith(QLatin1Char('.'))) doing = QStringLiteral("Testing the reaction time…");
    else if (l.contains(QLatin1String("download test"), Qt::CaseInsensitive)) doing = QStringLiteral("Testing the download…");
    else if (l.contains(QLatin1String("upload test"), Qt::CaseInsensitive)) doing = QStringLiteral("Testing the upload…");
    else if (l.startsWith(QLatin1String("RESULTS"), Qt::CaseInsensitive)) doing.clear();
    else if (l.contains(QLatin1String("failed"), Qt::CaseInsensitive) || l.contains(QLatin1String("already running"), Qt::CaseInsensitive)) error = l;
    else return false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Windscribe

double bytesOf(const QString& amount)
{
    static const QRegularExpression re(QStringLiteral("^([\\d.,]+)\\s*(bytes|[KMGT]i?B|B)$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(amount.trimmed());
    if (!m.hasMatch()) return -1;
    bool ok = false;
    const double n = m.captured(1).remove(QLatin1Char(',')).toDouble(&ok);
    if (!ok) return -1;
    const QChar unit = m.captured(2).at(0).toUpper();
    const int power = unit == QLatin1Char('K') ? 1 : unit == QLatin1Char('M') ? 2 : unit == QLatin1Char('G') ? 3 : unit == QLatin1Char('T') ? 4 : 0;
    double f = 1;
    for (int i = 0; i < power; ++i) f *= 1024;
    return n * f;
}

WindscribeStatus windscribeStatus(const QString& text)
{
    WindscribeStatus s;
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        const qsizetype colon = raw.indexOf(QLatin1Char(':'));
        if (colon <= 0) continue;
        const QString label = raw.left(colon).trimmed(), v = raw.mid(colon + 1).trimmed();
        if (label == QLatin1String("Login")) {
            s.known = true;
            s.signedIn = v == QLatin1String("Logged in");
            s.signingIn = v == QLatin1String("Logging in");
            if (v.startsWith(QLatin1String("Error: "))) s.signInError = v.mid(7);
            else if (!s.signedIn && !s.signingIn && v != QLatin1String("Logged out")) s.signInError = v;
        } else if (label == QLatin1String("Connection")) {
            const auto after = [&](const char* start) {
                QString rest = v.mid(qsizetype(qstrlen(start))).trimmed();
                if (rest.endsWith(QLatin1Char(')'))) {   // "New York (checking the connection)"
                    const qsizetype open = rest.lastIndexOf(QLatin1Char('('));
                    s.note = rest.mid(open + 1, rest.size() - open - 2);
                    rest = rest.left(open).trimmed();
                }
                s.place = rest;
            };
            if (v.startsWith(QLatin1String("Connected"))) {
                s.phase = Phase::On;
                after(v.startsWith(QLatin1String("Connected to ")) ? "Connected to " : "Connected");
            } else if (v.startsWith(QLatin1String("Connecting"))) {
                s.phase = Phase::Connecting;
                after(v.startsWith(QLatin1String("Connecting to ")) ? "Connecting to " : "Connecting");
            } else if (v.startsWith(QLatin1String("Disconnecting"))) {
                s.phase = Phase::Disconnecting;
            } else if (v.startsWith(QLatin1String("Error: "))) {
                s.error = v.mid(7);
            } else if (v != QLatin1String("Disconnected")) {
                s.error = v;                             // "Disconnected due to reaching WireGuard key limit. …"
            }
        } else if (label == QLatin1String("Protocol")) {
            splitPort(v, &s.protocol, &s.port);
        } else if (label == QLatin1String("IP")) {
            s.address = v.section(QLatin1Char(' '), 0, 0);
            s.addressIsVpn = v.contains(QLatin1String("(VPN)"));
        } else if (label == QLatin1String("Firewall")) {
            s.firewall = v;
        } else if (label == QLatin1String("Data usage")) {
            s.used = bytesOf(v.section(QStringLiteral(" / "), 0, 0));
            const QString most = v.section(QStringLiteral(" / "), 1);
            s.unlimited = most == QLatin1String("Unlimited");
            s.most = s.unlimited ? -1 : bytesOf(most);
        } else if (label == QLatin1String("Internet")) {
            s.internet = v != QLatin1String("Unavailable");
        } else if (label == QLatin1String("Update")) {
            s.update = v.section(QLatin1Char(' '), 0, 0);
        }
    }
    return s;
}

QList<Place> windscribePlaces(const QString& locations)
{
    QList<Place> out;
    static const QRegularExpression end(QStringLiteral("\\s*(\\((?:Pro|Disabled|\\d+ Gbps)\\)|\\[[^\\]]*\\])$"));
    for (const QString& raw : locations.split(QLatin1Char('\n'))) {
        QString l = raw.trimmed();
        if (l.isEmpty() || l == QLatin1String("No locations.")) continue;
        Place p;
        for (auto m = end.match(l); m.hasMatch(); m = end.match(l)) {
            if (m.captured(1) == QLatin1String("(Pro)")) p.paid = true;
            else if (m.captured(1) == QLatin1String("(Disabled)")) p.off = true;
            l = l.left(m.capturedStart()).trimmed();
        }
        const QStringList parts = l.split(QStringLiteral(" - "));
        const Country* c = parts.size() >= 3 ? countryNamed(parts.first()) : nullptr;
        if (parts.size() < 3) continue;                  // the best location (a choice of its own), or a static address
        p.country = c ? c->name : parts.first();
        p.code = c ? c->code : QString();
        p.city = parts.at(1);
        p.note = QStringList(parts.mid(2)).join(QStringLiteral(" - "));
        p.id = p.note.isEmpty() ? p.city : p.note;       // a city can be there twice; its nickname is there once
        const QString city = p.city;
        locate(p, places::asId(city));
        p.city = city;
        out << p;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// The user's own VPNs

// ca "C:\\keys\\my ca.crt": the file an OpenVPN option names; empty: none.
static QString namedFile(const QString& rest)
{
    if (rest.isEmpty() || rest.startsWith(QLatin1Char('['))) return {};                // [inline]
    const QChar quote = rest.at(0);
    if (quote != QLatin1Char('"') && quote != QLatin1Char('\'')) return rest.section(QLatin1Char(' '), 0, 0).replace(QLatin1String("\\\\"), QLatin1String("\\"));
    const QString in = rest.mid(1).section(quote, 0, 0);
    return quote == QLatin1Char('"') ? QString(in).replace(QLatin1String("\\\\"), QLatin1String("\\")) : in;
}

Config readConfig(const QString& fileName, const QString& text)
{
    static const QStringList naming{QStringLiteral("ca"), QStringLiteral("cert"), QStringLiteral("key"), QStringLiteral("pkcs12"), QStringLiteral("tls-auth"),
                                    QStringLiteral("tls-crypt"), QStringLiteral("tls-crypt-v2"), QStringLiteral("secret"), QStringLiteral("dh"), QStringLiteral("crl-verify"),
                                    QStringLiteral("extra-certs"), QStringLiteral("auth-user-pass"), QStringLiteral("askpass"), QStringLiteral("config")};
    Config c;
    QString section, inside;                             // [Interface]; <ca>: what is written into the file itself
    bool peer = false, key = false, client = false;
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        const QString l = raw.trimmed();
        if (l.isEmpty() || l.startsWith(QLatin1Char('#')) || l.startsWith(QLatin1Char(';'))) continue;
        if (!inside.isEmpty()) {
            if (l == QLatin1String("</") + inside + QLatin1Char('>')) inside.clear();
            continue;
        }
        if (l.startsWith(QLatin1Char('<')) && l.endsWith(QLatin1Char('>')) && !l.startsWith(QLatin1String("</")) && l != QLatin1String("<connection>")) {
            inside = l.mid(1, l.size() - 2);
            continue;
        }
        if (l.startsWith(QLatin1Char('[')) && l.endsWith(QLatin1Char(']'))) {
            section = l.mid(1, l.size() - 2).toLower();
            peer = peer || section == QLatin1String("peer");
            continue;
        }
        if (!section.isEmpty()) {                        // WireGuard: Name = value
            const QString name = l.section(QLatin1Char('='), 0, 0).trimmed().toLower(), v = l.section(QLatin1Char('='), 1).trimmed();
            if (section == QLatin1String("interface") && name == QLatin1String("privatekey")) key = !v.isEmpty();
            else if (section == QLatin1String("interface") && name == QLatin1String("address") && c.address.isEmpty())
                c.address = v.section(QLatin1Char(','), 0, 0).section(QLatin1Char('/'), 0, 0).trimmed();
            else if (section == QLatin1String("peer") && name == QLatin1String("endpoint") && c.server.isEmpty()) c.server = hostOf(v);
            continue;
        }
        const QStringList w = l.simplified().split(QLatin1Char(' '));   // OpenVPN: a word and its values
        if (w.first() == QLatin1String("client") || w.first() == QLatin1String("tls-client") || w.first() == QLatin1String("dev")) client = true;
        if (w.first() == QLatin1String("remote") && w.size() > 1 && c.server.isEmpty()) c.server = w.at(1);
        if (w.first() == QLatin1String("ifconfig") && w.size() > 1 && c.address.isEmpty()) c.address = w.at(1);
        if (naming.contains(w.first()))
            if (const QString one = namedFile(l.simplified().section(QLatin1Char(' '), 1)); !one.isEmpty() && !c.files.contains(one)) c.files << one;
    }
    if (peer || section == QLatin1String("interface")) {
        c.kind = QStringLiteral("wireguard");
        if (!key) c.problem = QStringLiteral("There is no private key in it: this WireGuard file isn't complete.");
        else if (!peer || c.server.isEmpty()) c.problem = QStringLiteral("There is no server in it: this WireGuard file isn't complete.");
    } else if (client || !c.server.isEmpty()) {
        c.kind = QStringLiteral("openvpn");
        if (c.server.isEmpty()) c.problem = QStringLiteral("There is no server in it: this OpenVPN file isn't complete.");
    } else {
        c.problem = QStringLiteral("%1 isn't a WireGuard or OpenVPN file.").arg(QFileInfo(fileName).fileName());
    }
    return c;
}

QList<SystemVpn> phonebook(const QString& pbk)
{
    QList<SystemVpn> out;
    SystemVpn one;
    bool vpn = false;
    const auto done = [&] {
        if (vpn && !one.name.isEmpty()) out << one;
        vpn = false;
    };
    for (const QString& raw : pbk.split(QLatin1Char('\n'))) {
        const QString l = raw.trimmed();
        if (l.startsWith(QLatin1Char('[')) && l.endsWith(QLatin1Char(']'))) {
            done();
            one = {};
            one.name = l.mid(1, l.size() - 2);
            one.kind = QStringLiteral("windows");
        } else if (l == QLatin1String("Type=2")) {       // a VPN (1: a modem, 5: PPPoE)
            vpn = true;
        } else if (l.startsWith(QLatin1String("PhoneNumber=")) && one.server.isEmpty()) {
            one.server = l.mid(12);
        }
    }
    done();
    return out;
}

QList<SystemVpn> networkManager(const QString& list)
{
    QList<SystemVpn> out;
    for (const QString& raw : list.split(QLatin1Char('\n'))) {
        QStringList f{QString()};                        // "Home\: main:uuid:wireguard:yes"
        const QString l = raw.trimmed();
        for (qsizetype i = 0; i < l.size(); ++i) {
            if (l.at(i) == QLatin1Char('\\') && i + 1 < l.size()) f.last() += l.at(++i);
            else if (l.at(i) == QLatin1Char(':')) f << QString();
            else f.last() += l.at(i);
        }
        if (f.size() < 4 || (f.at(2) != QLatin1String("vpn") && f.at(2) != QLatin1String("wireguard"))) continue;
        SystemVpn v;
        v.name = f.at(0);
        v.id = f.at(1);
        v.kind = f.at(2) == QLatin1String("vpn") ? QStringLiteral("openvpn") : QStringLiteral("wireguard");
        v.on = f.at(3) == QLatin1String("yes");
        out << v;
    }
    return out;
}

QString openvpnProblem(const QString& log)
{
    static const struct {
        const char *sign, *means;
    } known[] = {
        {"AUTH_FAILED", "The server didn't accept the user name or the password."},
        {"private key password verification failed", "The password of the file's key isn't right."},
        {"certificate verify failed", "The server's certificate isn't the one that the file expects."},
        {"Cannot resolve host address", "Its server's address wasn't found. Check the address in the file, and that this computer is online."},
        {"TLS key negotiation failed", "Its server doesn't answer. It may be off, or a firewall is in between."},
        {"Connection refused", "Its server refuses the connection. OpenVPN may not be running there."},
        {"WSAECONNREFUSED", "Its server refuses the connection. OpenVPN may not be running there."},
        {"adapters on this system are currently in use", "OpenVPN has no free network adapter. Disconnect another VPN first."},
        {"Options error", "OpenVPN can't read its file."},
    };
    // The last one that is in it.
    qsizetype last = -1;
    const char* means = nullptr;
    for (const auto& one : known)
        if (const qsizetype at = log.lastIndexOf(QLatin1String(one.sign)); at > last) {
            last = at;
            means = one.means;
        }
    return means ? QString::fromLatin1(means) : QString();
}

QString hours(qint64 seconds)
{
    const qint64 minutes = qMax<qint64>(0, seconds) / 60, h = minutes / 60, m = minutes % 60;
    if (h == 0) return QStringLiteral("%1 min").arg(m);
    return m == 0 ? QStringLiteral("%1 h").arg(h) : QStringLiteral("%1 h %2 min").arg(h).arg(m);
}

}  // namespace core::vpn
