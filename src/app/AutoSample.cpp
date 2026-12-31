#include "AutoSample.h"

#include <QCryptographicHash>

namespace ad = core::autodl;
namespace feed = core::feed;

namespace autosample {

namespace {

constexpr double kHour = 1, kDay = 24;

struct Made {
    const char* title;
    double gb, hours;                          // how large, how old
};

ad::Feed feedOf(const QString& id, const QString& name, const QString& host, const QList<Made>& list, const QDateTime& read)
{
    ad::Feed f;
    f.id = id;
    f.name = name;
    f.address = QStringLiteral("https://%1.example/rss").arg(host);
    feed::Doc d;
    d.ok = true;
    for (const Made& m : list) {
        feed::Entry e;
        e.title = QString::fromUtf8(m.title);
        const QByteArray hash = QCryptographicHash::hash(e.title.toUtf8() + host.toUtf8(), QCryptographicHash::Sha1).toHex();
        e.id = QString::fromLatin1(hash.left(16));
        e.hash = QString::fromLatin1(hash);
        e.bytes = qint64(m.gb * double(1LL << 30));
        e.when = read.addSecs(-qint64(m.hours * 3600));
        e.link = QStringLiteral("https://%1.example/%2.torrent").arg(host, e.id.left(8));
        d.entries << e;
    }
    ad::take(f, d, read);
    return f;
}

}  // namespace

QString shownRule() { return QStringLiteral("bonanza"); }

ad::Library library()
{
    ad::Library l;
    l.from = ad::Library::Server;
    l.server = QStringLiteral("Media Server");
    const auto show = [&l](const QString& plain, const QString& name, int seasons, int episodes) {
        ad::Show s;
        s.name = name;
        for (int n = 1; n <= seasons; ++n)
            for (int e = 1; e <= episodes; ++e) s.have[n].insert(e);
        l.shows.insert(plain, s);
        l.asked.insert(plain);
    };
    show(QStringLiteral("bonanza"), QStringLiteral("Bonanza"), 3, 34);
    show(QStringLiteral("one step beyond"), QStringLiteral("One Step Beyond"), 2, 35);
    l.films.insert(QStringLiteral("the general|1926"), QStringLiteral("The General"));
    l.films.insert(QStringLiteral("nosferatu|1922"), QStringLiteral("Nosferatu"));
    l.asked << QStringLiteral("the general") << QStringLiteral("nosferatu") << QStringLiteral("sherlock jr") << QStringLiteral("the kid") << QStringLiteral("the gold rush");
    return l;
}

ad::Book book(const QDateTime& now)
{
    ad::Book b;
    const QDateTime read = now.addSecs(-8 * 60);
    ad::Feed films = feedOf(QStringLiteral("films"), QStringLiteral("Public Domain Torrents"), QStringLiteral("films"),
                            {{"Bonanza.S04E01.DUBBED.1080p.x264", 2.2, 5}, {"Night.of.the.Living.Dead.1968.1080p.BluRay.x264-GRP", 7.9, 9}, {"His.Girl.Friday.1940.1080p.WEB.x264", 4.1, 14},
                             {"Charade.1963.1080p.BluRay.x264-GRP", 8.8, 20}, {"Detour.1945.720p.WEB.x264", 1.3, 27}, {"Bonanza.S04E01.480p.DVDRip.x264", 0.4, 74}, {"The.General.1926.1080p.BluRay", 8.4, 76},
                             {"Nosferatu.1922.1080p.BluRay.x264-GRP", 6.6, 90}, {"Metropolis.1927.2160p.WEB.x265", 14.2, 100}, {"The.Phantom.of.the.Opera.1925.1080p.WEB", 5.2, 5 * kDay},
                             {"The.Lost.World.1925.720p.WEB.x264", 1.6, 5 * kDay}, {"The.Cabinet.of.Dr.Caligari.1920.1080p.BluRay", 5.9, 6 * kDay}, {"The.Hitch-Hiker.1953.1080p.WEB.x264", 3.3, 6 * kDay},
                             {"D.O.A.1950.720p.WEB.x264", 1.4, 7 * kDay}, {"Scarlet.Street.1945.1080p.WEB.x264", 4.6, 7 * kDay}, {"The.Stranger.1946.1080p.BluRay.x264", 6.1, 8 * kDay},
                             {"Plan.9.from.Outer.Space.1959.720p.WEB", 1.2, 8 * kDay}, {"The.Little.Shop.of.Horrors.1960.1080p.WEB", 3.0, 9 * kDay}, {"Carnival.of.Souls.1962.1080p.BluRay.x264", 6.3, 9 * kDay},
                             {"House.on.Haunted.Hill.1959.1080p.WEB.x264", 3.4, 10 * kDay}, {"The.Last.Man.on.Earth.1964.720p.WEB", 1.5, 10 * kDay}, {"My.Man.Godfrey.1936.1080p.BluRay", 6.7, 11 * kDay},
                             {"Meet.John.Doe.1941.720p.WEB.x264", 1.9, 11 * kDay}, {"Royal.Wedding.1951.1080p.WEB.x264", 4.0, 12 * kDay}, {"Angel.and.the.Badman.1947.720p.WEB", 1.7, 12 * kDay},
                             {"The.Man.with.the.Golden.Arm.1955.1080p.WEB", 5.0, 13 * kDay}, {"Suddenly.1954.720p.WEB.x264", 1.2, 13 * kDay}, {"Beat.the.Devil.1953.1080p.WEB.x264", 3.9, 14 * kDay},
                             {"Father's.Little.Dividend.1951.720p.WEB", 1.3, 15 * kDay}, {"Dementia.13.1963.1080p.BluRay.x264", 5.5, 16 * kDay}, {"The.Ape.Man.1943.480p.DVDRip", 0.6, 17 * kDay},
                             {"White.Zombie.1932.1080p.BluRay.x264", 4.9, 18 * kDay}, {"The.Vampire.Bat.1933.720p.WEB.x264", 1.0, 19 * kDay}, {"Reefer.Madness.1936.720p.WEB.x264", 1.1, 20 * kDay},
                             {"The.39.Steps.1935.1080p.BluRay.x264", 6.2, 21 * kDay}, {"The.Lady.Vanishes.1938.1080p.BluRay", 6.8, 22 * kDay}, {"Sabotage.1936.720p.WEB.x264", 1.4, 23 * kDay},
                             {"Of.Human.Bondage.1934.720p.WEB.x264", 1.3, 24 * kDay}, {"Little.Lord.Fauntleroy.1936.720p.WEB", 1.6, 25 * kDay}, {"A.Star.Is.Born.1937.1080p.WEB.x264", 4.7, 26 * kDay},
                             {"Nothing.Sacred.1937.720p.WEB.x264", 1.2, 27 * kDay}, {"The.Snows.of.Kilimanjaro.1952.720p.WEB", 1.8, 28 * kDay}},
                            read);
    ad::Feed shows = feedOf(QStringLiteral("shows"), QStringLiteral("Classic TV Archive"), QStringLiteral("shows"),
                            {{"Bonanza.S04E03.720p.WEB.x264-GRP", 1.2, 1.1 * kHour}, {"Bonanza.S04E01.1080p.WEB.x264-GRP", 2.1, 2.2 * kHour}, {"Bonanza.S04E02.1080p.WEB.x264-GRP", 2.0, 2.1 * kHour},
                             {"Bonanza.S04E02.720p.WEB.x264-GRP", 1.1, 2.3 * kHour}, {"Bonanza.S03E12.1080p.WEB.x264-GRP", 2.0, 30}, {"One.Step.Beyond.S03E06.1080p.WEB.x264-GRP", 1.3, 40},
                             {"Bonanza.S02.COMPLETE.1080p.x264", 61, 75}, {"Dragnet.S01E04.720p.WEB.x264", 0.63, 4 * kDay + 2}, {"One.Step.Beyond.S03E05.1080p.WEB.x264-GRP", 1.3, 4 * kDay + 5},
                             {"The.Lone.Ranger.S01E09.720p.WEB.x264", 0.7, 5 * kDay}, {"Dragnet.S01E03.720p.WEB.x264", 0.65, 5 * kDay}, {"Annie.Oakley.S01E11.720p.WEB.x264", 0.6, 6 * kDay},
                             {"The.Beverly.Hillbillies.S01E22.1080p.WEB", 1.2, 6 * kDay}, {"The.Lone.Ranger.S01E08.720p.WEB.x264", 0.7, 7 * kDay}, {"Sherlock.Holmes.1954.S01E17.720p.WEB", 0.8, 8 * kDay},
                             {"Dragnet.S01E02.720p.WEB.x264", 0.64, 8 * kDay}, {"The.Beverly.Hillbillies.S01E21.1080p.WEB", 1.2, 9 * kDay}, {"Annie.Oakley.S01E10.720p.WEB.x264", 0.6, 10 * kDay},
                             {"One.Step.Beyond.S02E31.1080p.WEB.x264-GRP", 1.3, 11 * kDay}, {"The.Lone.Ranger.S01E07.720p.WEB.x264", 0.7, 12 * kDay}, {"Sherlock.Holmes.1954.S01E16.720p.WEB", 0.8, 13 * kDay},
                             {"The.Cisco.Kid.S02E05.480p.DVDRip", 0.3, 14 * kDay}, {"Annie.Oakley.S01E09.720p.WEB.x264", 0.6, 15 * kDay}, {"The.Beverly.Hillbillies.S01E20.1080p.WEB", 1.2, 16 * kDay},
                             {"Flash.Gordon.S01.COMPLETE.720p.WEB", 9.4, 18 * kDay}, {"The.Cisco.Kid.S02E04.480p.DVDRip", 0.3, 19 * kDay}, {"The.Lone.Ranger.S01E06.720p.WEB.x264", 0.7, 20 * kDay},
                             {"Dragnet.S01E01.720p.WEB.x264", 0.66, 21 * kDay}, {"Sherlock.Holmes.1954.S01E15.720p.WEB", 0.8, 22 * kDay}, {"The.Cisco.Kid.S02E03.480p.DVDRip", 0.3, 24 * kDay}},
                            read);
    ad::Feed silent;
    silent.id = QStringLiteral("silent");
    silent.name = QStringLiteral("Silent Film Club");
    silent.address = QStringLiteral("https://silent.example/feed");
    silent.tried = read;
    silent.since = now.time() > QTime(15, 30) ? QDateTime(now.date(), QTime(15, 0)) : now.addSecs(-3 * 3600);
    silent.fails = 3;
    silent.problem = QStringLiteral("silent.example doesn't answer.");
    silent.trouble = QStringLiteral("No answer");
    b.feeds << films << shows << silent;

    const auto rule = [&](const QString& id, const QString& name, const QString& look, qint64 gb, bool on) {
        ad::Rule r;
        r.id = id;
        r.name = name;
        r.lookFor = look;
        r.notWith = QStringLiteral("dubbed, cam, sample");
        r.qualities = {1080, 720};
        r.most = gb << 30;
        r.on = on;
        if (on) r.since = now.addDays(-20);
        return r;
    };
    ad::Rule beyond = rule(QStringLiteral("beyond"), QStringLiteral("One Step Beyond"), QStringLiteral("one step beyond"), 3, true);
    beyond.which = ad::Which::New;
    beyond.fromSeason = 3;
    ad::Rule keaton = rule(QStringLiteral("keaton"), QStringLiteral("Buster Keaton, 1080p"), QStringLiteral("buster keaton, sherlock jr, steamboat bill"), 10, true);
    keaton.qualities = {1080};
    ad::Rule bonanza = rule(shownRule(), QStringLiteral("Bonanza"), QStringLiteral("bonanza"), 3, false);
    bonanza.which = ad::Which::New;
    bonanza.fromSeason = 4;
    ad::Rule chaplin = rule(QStringLiteral("chaplin"), QStringLiteral("New Chaplin restorations"), QStringLiteral("chaplin restored"), 20, false);
    chaplin.qualities = {2160, 1080};
    b.rules << beyond << keaton << bonanza << chaplin;

    int back = 2;
    for (const char* title : {"One.Step.Beyond.S03E05.1080p.WEB.x264-GRP", "One.Step.Beyond.S03E06.1080p.WEB.x264-GRP"}) {
        for (const ad::Item& i : std::as_const(b.feeds.at(1).items)) {
            if (i.entry.title != QLatin1String(title)) continue;
            ad::Taken t;
            t.item = i.id();
            t.rule = beyond.id;
            t.title = i.entry.title;
            t.feed = shows.name;
            t.hash = i.entry.hash;
            t.keys = i.read.keys();
            t.bytes = i.entry.bytes;
            t.at = now.date().day() > 4 ? now.addSecs(-back * 45 * 3600) : now.addSecs(-back * 1800);   // (in this month)
            b.taken << t;
        }
        --back;
    }
    b.touched();
    return b;
}

}  // namespace autosample
