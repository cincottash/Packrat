#include "VpnSample.h"

using core::vpn::Phase;
using core::vpn::Place;

namespace vpnsample {

namespace {
QString q(const char* s) { return QString::fromUtf8(s); }
}  // namespace

QList<Place> expressPlaces()
{
    static const char* const ids =
        "usa-charleston-west-virginia usa-washington-dc usa-baltimore usa-indianapolis usa-des-moines usa-louisville usa-st.-louis usa-virginia-beach "
        "usa-lincoln-park usa-minneapolis usa-omaha usa-charlotte usa-chicago usa-new-jersey-2 usa-new-jersey-3 usa-bridgeport usa-portland-maine usa-detroit "
        "usa-manchester usa-fargo usa-philadelphia usa-providence usa-milwaukee usa-brooklyn usa-burlington usa-new-york usa-new-jersey-1 usa-columbus "
        "usa-wilmington usa-boston usa-atlanta usa-birmingham usa-charleston-south-carolina usa-nashville usa-little-rock usa-jackson usa-dallas "
        "usa-new-orleans usa-oklahoma-city usa-miami-2 usa-wichita usa-albuquerque usa-denver usa-houston usa-miami usa-tampa-1 usa-salt-lake-city "
        "usa-los-angeles-2 usa-seattle usa-phoenix usa-honolulu usa-los-angeles-3 usa-las-vegas usa-san-francisco usa-los-angeles-1 usa-billings usa-boise "
        "usa-portland-oregon usa-anchorage usa-santa-monica usa-cheyenne usa-sioux-falls usa-los-angeles-5 canada-montreal canada-toronto canada-toronto-2 "
        "canada-vancouver canada-calgary greenland bermuda cuba honduras trinidad-and-tobago cayman-islands dominican-republic jamaica puerto-rico bahamas "
        "costa-rica mexico india-(via-uk) india-(via-singapore) uk-london uk-docklands uk-east-london uk-midlands uk-tottenham uk-manchester uk-wembley "
        "netherlands-rotterdam netherlands-the-hague netherlands-amsterdam isle-of-man ghana france-paris-1 france-marseille france-strasbourg france-paris-2 "
        "france-alsace andorra belarus morocco colombia bosnia-and-herzegovina armenia germany-nuremberg germany-frankfurt-3 germany-berlin gaming-europe "
        "germany-frankfurt-1 egypt liechtenstein cyprus uzbekistan algeria turkey kenya jersey montenegro lebanon monaco malta italy-naples italy-milan "
        "italy-cosenza belgium spain-barcelona-2 spain-madrid spain-valencia spain-barcelona nigeria luxembourg slovenia sweden sweden-2 switzerland "
        "switzerland-2 estonia finland czech-republic croatia poland albania ukraine ireland denmark latvia austria romania peru lithuania iceland serbia "
        "moldova norway venezuela north-macedonia panama bulgaria guatemala ecuador portugal uruguay bolivia brazil brazil-2 chile hungary slovakia greece "
        "israel japan-tokyo japan-osaka japan-shibuya japan-yokohama georgia south-korea-2 new-zealand azerbaijan hong-kong-1 hong-kong-2 australia-brisbane "
        "australia-melbourne australia-adelaide australia-perth australia-sydney australia-sydney-2 australia-woolloomooloo saudi-arabia guam indonesia "
        "vietnam philippines singapore-cbd singapore-jurong singapore-marina-bay qatar united-arab-emirates taiwan-3 malaysia thailand kazakhstan bangladesh "
        "nepal cambodia pakistan laos sri-lanka mongolia bhutan myanmar macau south-africa brunei oman kuwait angola belize botswana burkina-faso cameroon "
        "cape-verde chad comoros côte-d’ivoire el-salvador gambia jordan kyrgyzstan libya madagascar malawi maldives mauritania mauritius mozambique "
        "papua-new-guinea rwanda senegal sierra-leone tajikistan togo tunisia fiji barbados saint-lucia china argentina ";
    return core::vpn::expressPlaces(q(ids).replace(QLatin1Char(' '), QLatin1Char('\n')));
}

VpnClient::State express(bool on)
{
    VpnClient::State s;
    s.installed = s.known = true;
    s.phase = on ? Phase::On : Phase::Off;
    s.chosen = s.smart = q("usa-washington-dc");
    if (on) {
        s.here = s.chosen;
        s.hereName = q("USA - Washington DC");
    }
    s.protocol = q("Lightway UDP");
    s.address = on ? q("198.51.100.7") : q("203.0.113.24");
    s.addressIsVpn = on;
    s.lock = 1;
    s.values = {{q("networklock"), q("true")}, {q("allowlan"), q("true")}, {q("blockAds"), q("true")}, {q("blockTrackers"), q("true")}, {q("blockMalicious"), q("true")}, {q("blockAdult"), q("false")},
                {q("lightwayTurbo"), q("false")}, {q("autoconnect"), q("false")}, {q("splittunnel"), q("true")}, {q("protocol"), q("auto")}};
    s.apps = {q("C:\\Program Files\\Mozilla Firefox\\firefox.exe"), q("C:\\Program Files\\VideoLAN\\VLC\\vlc.exe")};
    s.version = q("14.3.1");
    return s;
}

core::vpn::Speed speed()
{
    core::vpn::Speed s;
    s.down = 412;
    s.up = 38.6;
    s.latency = 21;
    s.jitter = 2.4;
    s.loss = 0;
    return s;
}

VpnClient::State windscribe(bool on)
{
    VpnClient::State s;
    s.installed = s.known = true;
    s.phase = on ? Phase::On : Phase::Off;
    s.chosen = q("Red Light");
    s.smart = q("Tulip");
    if (on) {
        s.here = s.chosen;
        s.hereName = q("Netherlands - Amsterdam");
    }
    s.protocol = q("WireGuard");
    s.address = on ? q("198.51.100.42") : q("203.0.113.24");
    s.addressIsVpn = on;
    s.lock = 0;
    s.dataLeft = 7.4 * 1024 * 1024 * 1024;
    s.dataMost = 10.0 * 1024 * 1024 * 1024;
    s.version = q("2.17.10");
    return s;
}

QList<Place> windscribePlaces()
{
    // The free plan's ten countries, and a few that need the paid one.
    return core::vpn::windscribePlaces(q("US East - New York - Empire\nUS East - Washington DC - Precedent\nUS East - Miami - Snow\nUS Central - Dallas - Ranch\nUS West - Los Angeles - Dogg\n"
                                         "Canada East - Toronto - The 6\nCanada East - Montreal - Bagel Poutine\nUnited Kingdom - London - Crumpets\nHong Kong - Hong Kong - Victoria\nFrance - Paris - Seine\n"
                                         "Germany - Frankfurt - Wurstchen\nNetherlands - Amsterdam - Red Light\nNetherlands - Amsterdam - Tulip\nSwitzerland - Zurich - Alphorn\nNorway - Oslo - Fjord\nRomania - Bucharest - No Vampires\n"
                                         "Japan - Tokyo - Wabi-sabi (Pro)\nAustralia - Sydney - Squidney (Pro)\nBrazil - Sao Paulo - Pinheiros (Pro)\nSpain - Madrid - Real (Pro)\n"));
}

QList<OwnVpns::Vpn> own(bool on)
{
    OwnVpns::Vpn home, work, travel;
    home.kind = q("wireguard");
    home.name = q("Home WireGuard");
    home.file = q("home.conf");
    home.server = q("vpn.example.org");
    home.address = q("10.8.0.2");
    if (on) {
        home.phase = Phase::On;
        home.since = QDateTime::currentDateTime().addSecs(-(2 * 3600 + 14 * 60));
        home.received = 1288490188;
        home.sent = 188743680;
    }
    work.kind = q("openvpn");
    work.name = q("Work");
    work.file = q("work.ovpn");
    work.server = q("gate.example.com");
    travel.kind = q("windows");
    travel.name = q("Travel");
    travel.server = q("eu.example.net");
    travel.system = true;
    return {home, travel, work};
}

}  // namespace vpnsample
