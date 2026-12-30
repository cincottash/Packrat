// Countries and cities with their places on the map (VPN page). Written by hand: a degree more or less can't be seen there.
#include "Vpn.h"

#include <QHash>

namespace core::vpn {

const QList<Country>& countries()
{
#define C(code, name, lat, lon) Country{QStringLiteral(code), QStringLiteral(name), lat, lon}
    static const QList<Country> all = {
        C("us", "USA", 39.5, -98.5), C("ca", "Canada", 56, -106), C("gl", "Greenland", 72, -40), C("bm", "Bermuda", 32.3, -64.8),
        C("mx", "Mexico", 23.5, -102), C("gt", "Guatemala", 15.6, -90.3), C("bz", "Belize", 17.2, -88.6), C("sv", "El Salvador", 13.7, -88.9),
        C("hn", "Honduras", 14.8, -86.6), C("ni", "Nicaragua", 12.9, -85.2), C("cr", "Costa Rica", 9.9, -84.1), C("pa", "Panama", 8.6, -80.1),
        C("cu", "Cuba", 21.9, -79), C("jm", "Jamaica", 18.1, -77.3), C("ky", "Cayman Islands", 19.3, -81.3), C("bs", "Bahamas", 24.7, -78),
        C("ht", "Haiti", 19, -72.6), C("do", "Dominican Republic", 18.8, -70.3), C("pr", "Puerto Rico", 18.2, -66.4), C("tt", "Trinidad and Tobago", 10.5, -61.3),
        C("bb", "Barbados", 13.2, -59.5), C("lc", "Saint Lucia", 13.9, -61), C("dm", "Dominica", 15.4, -61.3), C("gd", "Grenada", 12.1, -61.7),
        C("gp", "Guadeloupe", 16.2, -61.5),
        C("co", "Colombia", 4.1, -73.1), C("ve", "Venezuela", 7.1, -66.2), C("gy", "Guyana", 5, -58.9), C("sr", "Suriname", 4, -56),
        C("gf", "French Guiana", 4, -53), C("ec", "Ecuador", -1.4, -78.4), C("pe", "Peru", -9.2, -74.4), C("bo", "Bolivia", -16.7, -64.7),
        C("br", "Brazil", -10.8, -53), C("py", "Paraguay", -23.2, -58.4), C("uy", "Uruguay", -32.8, -56), C("ar", "Argentina", -35.4, -65.2),
        C("cl", "Chile", -33.5, -70.7),
        C("uk", "UK", 52.8, -1.6), C("ie", "Ireland", 53.2, -8.1), C("im", "Isle of Man", 54.2, -4.5), C("je", "Jersey", 49.2, -2.1),
        C("gg", "Guernsey", 49.5, -2.6), C("fr", "France", 46.6, 2.5), C("mc", "Monaco", 43.7, 7.4), C("be", "Belgium", 50.6, 4.7),
        C("nl", "Netherlands", 52.2, 5.5), C("lu", "Luxembourg", 49.8, 6.1), C("de", "Germany", 51.1, 10.4), C("ch", "Switzerland", 46.8, 8.2),
        C("li", "Liechtenstein", 47.2, 9.5), C("at", "Austria", 47.6, 14.1), C("it", "Italy", 42.8, 12.6), C("sm", "San Marino", 43.9, 12.5),
        C("va", "Vatican City", 41.9, 12.5), C("mt", "Malta", 35.9, 14.4), C("es", "Spain", 40.2, -3.6), C("pt", "Portugal", 39.6, -8.1),
        C("ad", "Andorra", 42.5, 1.6), C("gi", "Gibraltar", 36.1, -5.4), C("dk", "Denmark", 56, 9.7), C("no", "Norway", 61.5, 9),
        C("se", "Sweden", 62, 15.5), C("fi", "Finland", 63.5, 26), C("is", "Iceland", 65, -18.6), C("ee", "Estonia", 58.7, 25.5),
        C("lv", "Latvia", 56.9, 24.9), C("lt", "Lithuania", 55.3, 23.9), C("pl", "Poland", 52.1, 19.4), C("cz", "Czech Republic", 49.8, 15.3),
        C("sk", "Slovakia", 48.7, 19.5), C("hu", "Hungary", 47.2, 19.4), C("si", "Slovenia", 46.1, 14.8), C("hr", "Croatia", 45.4, 16),
        C("ba", "Bosnia and Herzegovina", 44.2, 17.8), C("rs", "Serbia", 44.2, 20.8), C("me", "Montenegro", 42.8, 19.2), C("xk", "Kosovo", 42.6, 20.9),
        C("al", "Albania", 41.1, 20.1), C("mk", "North Macedonia", 41.6, 21.7), C("gr", "Greece", 39.1, 22), C("bg", "Bulgaria", 42.8, 25.2),
        C("ro", "Romania", 45.9, 24.9), C("md", "Moldova", 47.2, 28.5), C("ua", "Ukraine", 49, 31.4), C("by", "Belarus", 53.5, 28),
        C("ru", "Russia", 60, 90), C("tr", "Turkey", 39.1, 35.2), C("cy", "Cyprus", 35, 33.2), C("ge", "Georgia", 42.2, 43.5),
        C("am", "Armenia", 40.3, 44.9), C("az", "Azerbaijan", 40.3, 47.6),
        C("il", "Israel", 31.4, 35), C("ps", "Palestine", 32, 35.3), C("lb", "Lebanon", 33.9, 35.9), C("jo", "Jordan", 31.3, 36.8),
        C("iq", "Iraq", 33, 43.7), C("ir", "Iran", 32.6, 54.3), C("kw", "Kuwait", 29.3, 47.6), C("sa", "Saudi Arabia", 24.1, 44.6),
        C("qa", "Qatar", 25.3, 51.2), C("ae", "United Arab Emirates", 23.9, 54.3), C("om", "Oman", 20.6, 56.1), C("ye", "Yemen", 15.9, 47.6),
        C("bh", "Bahrain", 26, 50.5), C("af", "Afghanistan", 33.8, 66), C("pk", "Pakistan", 30, 69.4), C("in", "India", 22.9, 79.6),
        C("np", "Nepal", 28.2, 83.9), C("bt", "Bhutan", 27.4, 90.4), C("bd", "Bangladesh", 23.9, 90.2), C("lk", "Sri Lanka", 7.6, 80.7),
        C("mv", "Maldives", 3.7, 73.4), C("kz", "Kazakhstan", 48.2, 67.3), C("uz", "Uzbekistan", 41.7, 63.1), C("kg", "Kyrgyzstan", 41.5, 74.5),
        C("tj", "Tajikistan", 38.5, 71), C("tm", "Turkmenistan", 39.1, 59.4), C("mn", "Mongolia", 46.8, 103.1), C("cn", "China", 35, 104),
        C("hk", "Hong Kong", 22.3, 114.2), C("mo", "Macau", 22.2, 113.5), C("tw", "Taiwan", 23.7, 121), C("kr", "South Korea", 36.4, 127.8),
        C("jp", "Japan", 36.6, 138.2), C("mm", "Myanmar", 21.2, 96.5), C("th", "Thailand", 15.1, 101), C("la", "Laos", 18.5, 103.8),
        C("kh", "Cambodia", 12.7, 104.9), C("vn", "Vietnam", 16, 107.8), C("my", "Malaysia", 3.8, 102.2), C("sg", "Singapore", 1.35, 103.8),
        C("bn", "Brunei", 4.5, 114.7), C("id", "Indonesia", -2.5, 117.5), C("ph", "Philippines", 13, 122), C("gu", "Guam", 13.4, 144.8),
        C("au", "Australia", -25.7, 134.5), C("nz", "New Zealand", -41.6, 173), C("pg", "Papua New Guinea", -6.6, 144), C("fj", "Fiji", -17.8, 178),
        C("ma", "Morocco", 31.9, -6.3), C("dz", "Algeria", 28.2, 2.6), C("tn", "Tunisia", 34.1, 9.6), C("ly", "Libya", 27, 18),
        C("eg", "Egypt", 26.5, 29.9), C("sd", "Sudan", 16, 30), C("mr", "Mauritania", 20.3, -10.3), C("ml", "Mali", 17.3, -3.5),
        C("ne", "Niger", 17.4, 9.4), C("td", "Chad", 15.3, 18.6), C("sn", "Senegal", 14.4, -14.5), C("gm", "Gambia", 13.4, -15.4),
        C("gn", "Guinea", 10.4, -10.9), C("sl", "Sierra Leone", 8.6, -11.8), C("lr", "Liberia", 6.4, -9.3), C("ci", "Côte d’Ivoire", 7.6, -5.6),
        C("bf", "Burkina Faso", 12.3, -1.8), C("gh", "Ghana", 7.9, -1.2), C("tg", "Togo", 8.5, 1), C("bj", "Benin", 9.6, 2.3),
        C("ng", "Nigeria", 9.6, 8.1), C("cm", "Cameroon", 5.7, 12.7), C("cv", "Cape Verde", 15.1, -23.7), C("ga", "Gabon", -0.6, 11.8),
        C("cg", "Congo", -0.8, 15.2), C("cd", "DR Congo", -2.9, 23.6), C("ao", "Angola", -12.3, 17.5), C("na", "Namibia", -22.1, 17.2),
        C("bw", "Botswana", -22.2, 23.8), C("za", "South Africa", -29, 25.1), C("ls", "Lesotho", -29.6, 28.2), C("sz", "Eswatini", -26.6, 31.5),
        C("zw", "Zimbabwe", -19, 29.9), C("zm", "Zambia", -13.5, 27.8), C("mw", "Malawi", -13.2, 34.3), C("mz", "Mozambique", -17.3, 35.5),
        C("tz", "Tanzania", -6.3, 34.8), C("ke", "Kenya", 0.5, 37.9), C("ug", "Uganda", 1.3, 32.4), C("rw", "Rwanda", -2, 29.9),
        C("et", "Ethiopia", 8.6, 39.6), C("so", "Somalia", 4.8, 45.7), C("dj", "Djibouti", 11.7, 42.6), C("mg", "Madagascar", -19.4, 46.7),
        C("km", "Comoros", -11.9, 43.7), C("mu", "Mauritius", -20.3, 57.6), C("sc", "Seychelles", -4.7, 55.5),
    };
#undef C
    return all;
}

const Country* countryOf(const QString& code)
{
    for (const Country& c : countries())
        if (c.code == code) return &c;
    return nullptr;
}

const Country* countryNamed(const QString& name)
{
    // The other names they go by: Windscribe's regions, and what other tools say.
    static const QHash<QString, QString> also = {
        {QStringLiteral("united states"), QStringLiteral("us")},      {QStringLiteral("united states of america"), QStringLiteral("us")},
        {QStringLiteral("us east"), QStringLiteral("us")},            {QStringLiteral("us central"), QStringLiteral("us")},
        {QStringLiteral("us west"), QStringLiteral("us")},            {QStringLiteral("us"), QStringLiteral("us")},
        {QStringLiteral("canada east"), QStringLiteral("ca")},        {QStringLiteral("canada west"), QStringLiteral("ca")},
        {QStringLiteral("united kingdom"), QStringLiteral("uk")},     {QStringLiteral("great britain"), QStringLiteral("uk")},
        {QStringLiteral("bosnia"), QStringLiteral("ba")},             {QStringLiteral("czechia"), QStringLiteral("cz")},
        {QStringLiteral("macedonia"), QStringLiteral("mk")},          {QStringLiteral("korea"), QStringLiteral("kr")},
        {QStringLiteral("uae"), QStringLiteral("ae")},                {QStringLiteral("türkiye"), QStringLiteral("tr")},
        {QStringLiteral("ivory coast"), QStringLiteral("ci")},        {QStringLiteral("macao"), QStringLiteral("mo")},
        {QStringLiteral("cabo verde"), QStringLiteral("cv")},         {QStringLiteral("the bahamas"), QStringLiteral("bs")},
    };
    const QString low = name.trimmed().toLower();
    for (const Country& c : countries())
        if (c.name.toLower() == low) return &c;
    return countryOf(also.value(low));
}

namespace places {

// The cities VPNs have, for the map and for how their names are written: "portland-maine" is Portland, Maine.
struct City {
    const char* code;
    const char* name;
    double lat, lon;
};

const City kCities[] = {
    {"us", "Charleston, West Virginia", 38.3, -81.6}, {"us", "Washington DC", 38.9, -77}, {"us", "Baltimore", 39.3, -76.6}, {"us", "Indianapolis", 39.8, -86.2},
    {"us", "Des Moines", 41.6, -93.6}, {"us", "Louisville", 38.3, -85.8}, {"us", "St. Louis", 38.6, -90.2}, {"us", "Virginia Beach", 36.9, -76},
    {"us", "Lincoln Park", 40.9, -74.3}, {"us", "Minneapolis", 45, -93.3}, {"us", "Omaha", 41.3, -96}, {"us", "Charlotte", 35.2, -80.8},
    {"us", "Chicago", 41.9, -87.6}, {"us", "New Jersey", 40.7, -74.2}, {"us", "Bridgeport", 41.2, -73.2}, {"us", "Portland, Maine", 43.7, -70.3},
    {"us", "Detroit", 42.3, -83}, {"us", "Manchester", 43, -71.5}, {"us", "Fargo", 46.9, -96.8}, {"us", "Philadelphia", 40, -75.2},
    {"us", "Providence", 41.8, -71.4}, {"us", "Milwaukee", 43, -87.9}, {"us", "Brooklyn", 40.7, -73.9}, {"us", "Burlington", 44.5, -73.2},
    {"us", "New York", 40.7, -74}, {"us", "Columbus", 40, -83}, {"us", "Wilmington", 39.7, -75.5}, {"us", "Boston", 42.4, -71.1},
    {"us", "Atlanta", 33.7, -84.4}, {"us", "Birmingham", 33.5, -86.8}, {"us", "Charleston, South Carolina", 32.8, -79.9}, {"us", "Nashville", 36.2, -86.8},
    {"us", "Little Rock", 34.7, -92.3}, {"us", "Jackson", 32.3, -90.2}, {"us", "Dallas", 32.8, -96.8}, {"us", "New Orleans", 30, -90.1},
    {"us", "Oklahoma City", 35.5, -97.5}, {"us", "Miami", 25.8, -80.2}, {"us", "Wichita", 37.7, -97.3}, {"us", "Albuquerque", 35.1, -106.7},
    {"us", "Denver", 39.7, -105}, {"us", "Houston", 29.8, -95.4}, {"us", "Tampa", 28, -82.5}, {"us", "Salt Lake City", 40.8, -111.9},
    {"us", "Los Angeles", 34.1, -118.2}, {"us", "Seattle", 47.6, -122.3}, {"us", "Phoenix", 33.4, -112.1}, {"us", "Honolulu", 21.3, -157.9},
    {"us", "Las Vegas", 36.2, -115.1}, {"us", "San Francisco", 37.8, -122.4}, {"us", "Billings", 45.8, -108.5}, {"us", "Boise", 43.6, -116.2},
    {"us", "Portland, Oregon", 45.5, -122.7}, {"us", "Portland", 45.5, -122.7}, {"us", "Anchorage", 61.2, -149.9}, {"us", "Santa Monica", 34, -118.5},
    {"us", "Cheyenne", 41.1, -104.8}, {"us", "Sioux Falls", 43.5, -96.7}, {"us", "Buffalo", 42.9, -78.9}, {"us", "Cleveland", 41.5, -81.7},
    {"us", "Orlando", 28.5, -81.4}, {"us", "Raleigh", 35.8, -78.6}, {"us", "South Bend", 41.7, -86.3}, {"us", "Kansas City", 39.1, -94.6},
    {"us", "Bend", 44.1, -121.3}, {"us", "San Jose", 37.3, -121.9}, {"us", "Santa Clara", 37.4, -122}, {"us", "Ashburn", 39, -77.5},
    {"us", "San Diego", 32.7, -117.2}, {"us", "Pittsburgh", 40.4, -80},
    {"ca", "Montreal", 45.5, -73.6}, {"ca", "Toronto", 43.7, -79.4}, {"ca", "Vancouver", 49.3, -123.1}, {"ca", "Calgary", 51, -114.1},
    {"ca", "Halifax", 44.6, -63.6}, {"ca", "Ottawa", 45.4, -75.7}, {"ca", "Winnipeg", 49.9, -97.1},
    {"uk", "London", 51.5, -0.1}, {"uk", "Docklands", 51.5, 0}, {"uk", "East London", 51.5, 0.1}, {"uk", "Midlands", 52.5, -1.9},
    {"uk", "Tottenham", 51.6, -0.1}, {"uk", "Manchester", 53.5, -2.2}, {"uk", "Wembley", 51.6, -0.3}, {"uk", "Edinburgh", 56, -3.2}, {"uk", "Glasgow", 55.9, -4.3},
    {"nl", "Rotterdam", 51.9, 4.5}, {"nl", "The Hague", 52.1, 4.3}, {"nl", "Amsterdam", 52.4, 4.9},
    {"fr", "Paris", 48.9, 2.4}, {"fr", "Marseille", 43.3, 5.4}, {"fr", "Strasbourg", 48.6, 7.8}, {"fr", "Alsace", 48.3, 7.4},
    {"de", "Nuremberg", 49.5, 11.1}, {"de", "Frankfurt", 50.1, 8.7}, {"de", "Berlin", 52.5, 13.4}, {"de", "Munich", 48.1, 11.6},
    {"it", "Naples", 40.9, 14.3}, {"it", "Milan", 45.5, 9.2}, {"it", "Cosenza", 39.3, 16.3}, {"it", "Rome", 41.9, 12.5},
    {"es", "Barcelona", 41.4, 2.2}, {"es", "Madrid", 40.4, -3.7}, {"es", "Valencia", 39.5, -0.4},
    {"ch", "Zurich", 47.4, 8.5}, {"ch", "Geneva", 46.2, 6.1}, {"no", "Oslo", 59.9, 10.8}, {"ro", "Bucharest", 44.4, 26.1}, {"ro", "Cluj", 46.8, 23.6},
    {"at", "Vienna", 48.2, 16.4}, {"be", "Brussels", 50.8, 4.4}, {"bg", "Sofia", 42.7, 23.3}, {"hr", "Zagreb", 45.8, 16}, {"cz", "Prague", 50.1, 14.4},
    {"dk", "Copenhagen", 55.7, 12.6}, {"ee", "Tallinn", 59.4, 24.8}, {"fi", "Helsinki", 60.2, 24.9}, {"gr", "Athens", 38, 23.7}, {"hu", "Budapest", 47.5, 19},
    {"is", "Reykjavik", 64.1, -21.9}, {"ie", "Dublin", 53.3, -6.3}, {"il", "Ashdod", 31.8, 34.6}, {"il", "Jerusalem", 31.8, 35.2}, {"il", "Tel Aviv", 32.1, 34.8},
    {"lv", "Riga", 56.9, 24.1}, {"lt", "Siauliai", 55.9, 23.3}, {"lt", "Vilnius", 54.7, 25.3}, {"lu", "Luxembourg", 49.6, 6.1}, {"md", "Chisinau", 47, 28.9},
    {"pl", "Warsaw", 52.2, 21}, {"pt", "Lisbon", 38.7, -9.1}, {"rs", "Belgrade", 44.8, 20.5}, {"sk", "Bratislava", 48.1, 17.1}, {"si", "Ljubljana", 46.1, 14.5},
    {"se", "Stockholm", 59.3, 18.1}, {"tr", "Istanbul", 41, 29}, {"ua", "Kyiv", 50.5, 30.5}, {"ua", "Kharkiv", 50, 36.2}, {"ru", "Moscow", 55.8, 37.6},
    {"ru", "Saint Petersburg", 59.9, 30.3}, {"al", "Tirana", 41.3, 19.8}, {"ba", "Sarajevo", 43.9, 18.4}, {"mk", "Skopje", 42, 21.4},
    {"jp", "Tokyo", 35.7, 139.7}, {"jp", "Osaka", 34.7, 135.5}, {"jp", "Shibuya", 35.7, 139.7}, {"jp", "Yokohama", 35.4, 139.6},
    {"kr", "Seoul", 37.6, 127}, {"tw", "Taipei", 25, 121.5}, {"hk", "Victoria", 22.3, 114.2}, {"my", "Kuala Lumpur", 3.1, 101.7}, {"th", "Bangkok", 13.8, 100.5},
    {"vn", "Hanoi", 21, 105.8}, {"id", "Jakarta", -6.2, 106.8}, {"ph", "Manila", 14.6, 121}, {"ph", "Cebu", 10.3, 123.9}, {"in", "Mumbai", 19.1, 72.9},
    {"in", "Pune", 18.5, 73.9}, {"in", "Chennai", 13.1, 80.3}, {"ae", "Dubai", 25.2, 55.3}, {"pk", "Karachi", 24.9, 67}, {"kh", "Phnom Penh", 11.6, 104.9},
    {"sg", "CBD", 1.28, 103.85}, {"sg", "Jurong", 1.33, 103.7}, {"sg", "Marina Bay", 1.28, 103.86},
    {"au", "Brisbane", -27.5, 153}, {"au", "Melbourne", -37.8, 145}, {"au", "Adelaide", -34.9, 138.6}, {"au", "Perth", -32, 115.9},
    {"au", "Sydney", -33.9, 151.2}, {"au", "Woolloomooloo", -33.9, 151.2}, {"au", "Canberra", -35.3, 149.1}, {"nz", "Auckland", -36.8, 174.8},
    {"za", "Johannesburg", -26.2, 28}, {"za", "Cape Town", -33.9, 18.4}, {"eg", "Cairo", 30, 31.2}, {"ke", "Nairobi", -1.3, 36.8}, {"gh", "Accra", 5.6, -0.2},
    {"ng", "Lagos", 6.5, 3.4}, {"mx", "Mexico City", 19.4, -99.1}, {"mx", "Guadalajara", 20.7, -103.3}, {"mx", "Queretaro", 20.6, -100.4},
    {"br", "Sao Paulo", -23.6, -46.6}, {"br", "Rio de Janeiro", -22.9, -43.2}, {"ar", "Buenos Aires", -34.6, -58.4}, {"cl", "Santiago", -33.4, -70.7},
    {"co", "Bogota", 4.7, -74.1}, {"pe", "Lima", -12, -77}, {"pa", "Panama City", 9, -79.5}, {"cr", "San Jose", 9.9, -84.1}, {"ec", "Quito", -0.2, -78.5},
};

// "Portland, Maine" as ExpressVPN's tool writes it: "portland-maine".
QString asId(const QString& name)
{
    QString s = name.toLower();
    s.remove(QLatin1Char(','));
    s.replace(QLatin1Char(' '), QLatin1Char('-'));
    return s;
}

const City* city(const QString& code, const QString& id)
{
    static const QHash<QString, const City*> all = [] {
        QHash<QString, const City*> h;
        for (const City& c : kCities) h.insert(QLatin1String(c.code) + QLatin1Char('/') + asId(QString::fromUtf8(c.name)), &c);
        return h;
    }();
    return all.value(code + QLatin1Char('/') + id);
}

}  // namespace places

// Where a city is; without one, or for one that isn't in the table: its country.
bool locate(Place& p, const QString& cityId)
{
    if (const places::City* c = places::city(p.code, cityId)) {
        p.lat = c->lat;
        p.lon = c->lon;
        p.located = true;
        p.city = QString::fromUtf8(c->name);
        return true;
    }
    if (const Country* c = countryOf(p.code)) {
        p.lat = c->lat;
        p.lon = c->lon;
        p.located = true;
    }
    return false;
}

}  // namespace core::vpn
