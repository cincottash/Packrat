#include "RoomSample.h"

#include "core/Jellyfin.h"
#include "core/LibraryCheck.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QTime>

#include <utility>

using namespace core::room;
namespace check = core::check;

namespace roomsample {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

const char* kMovies = "/srv/Media Drive/Movies";
const char* kDownloads = "/srv/Media Drive/Downloads";
const char* kDrive = "/srv/Media Drive";

qint64 bytes(double gb) { return qint64(gb * 1024 * 1024 * 1024); }

QDateTime at(int month, int day, int year = 2026) { return QDateTime(QDate(year, month, day), QTime(20, 15)); }

QString idOf(QString name)
{
    name.removeIf([](QChar c) { return !c.isLetterOrNumber(); });
    return name.toLower();
}

check::FilmFiles film(const QString& name, int year, double gb, const QDateTime& added)
{
    check::FilmFiles f;
    f.item = idOf(name);
    f.items = {f.item};
    f.name = name;
    f.year = year;
    f.added = added;
    const QString title = QStringLiteral("%1 (%2)").arg(name).arg(year);
    f.files << check::File{q(kMovies) + QLatin1Char('/') + title + QLatin1Char('/') + title + q(".mkv"), bytes(gb), added.toSecsSinceEpoch(), 'f', {}};
    return f;
}

struct Second {
    const char* name;
    int year;
    double stays, goes;
};
constexpr Second kSecond[] = {{"His Girl Friday", 1940, 47.0, 31.2}, {"Metropolis", 1927, 88.0, 28.4}, {"Charade", 1963, 52.3, 19.6}, {"Night of the Living Dead", 1968, 40.1, 15.6},
                               {"The General", 1926, 33.5, 12.9}, {"The Stranger", 1946, 45.1, 11.7}, {"Nosferatu", 1922, 38.4, 9.8}, {"D.O.A.", 1950, 22.4, 7.3}};

check::Finding left(const QString& path, const QString& what, double gb, const QDateTime& changed, int count = 0)
{
    check::Finding f;
    f.kind = check::Kind::LeftOver;
    f.id = q("leftover:") + path;
    f.name = path.section(QLatin1Char('/'), -1);
    f.path = path;
    f.what = what;
    f.size = bytes(gb);
    f.modified = changed.toSecsSinceEpoch();
    f.isDir = count > 0;
    f.count = qMax(1, count);
    return f;
}

}  // namespace

RoomRunner::Sample make()
{
    RoomRunner::Sample s;
    s.now = QDateTime(QDate(2026, 12, 30), QTime(14, 20));
    Input& in = s.in;
    in.server = q("Media Server");
    in.home = q("/home/sam");
    in.drive = q(kDrive);
    in.folders = {q(kMovies), q(kDownloads)};
    in.clock = s.now.toSecsSinceEpoch();

    for (const Second& t : kSecond) {
        check::FilmFiles w = film(q(t.name), t.year, t.stays, at(12, 2));
        const QString stem = w.files.first().path.chopped(4);
        w.files.first().path = stem + q(" - 4K.mkv");
        w.files << check::File{stem + q(" - 1080p.mkv"), bytes(t.goes), at(11, 20).toSecsSinceEpoch(), 'f', {}};
        check::Finding f;
        f.kind = check::Kind::Twice;
        f.id = q("twice:") + w.item;
        f.name = w.name;
        f.year = w.year;
        for (int i = 0; i < 2; ++i) {
            check::Version v;
            v.paths = {w.files.at(i).path};
            v.size = w.files.at(i).size;
            v.ticks = 60000000000;
            v.added = i ? at(11, 20) : at(12, 2);
            core::jelly::Stream picture;
            picture.type = q("Video");
            picture.width = i ? 1920 : 3840;
            picture.height = i ? 1080 : 2160;
            v.streams << picture;
            f.versions << v;
        }
        in.films << w;
        in.findings << f;
    }
    in.uses << Use{q(kMovies) + q("/The Stranger (1946)/The Stranger (1946) - 1080p.mkv"), {}, q("Still seeding, until January 5.")};

    const QString d = q(kDownloads) + QLatin1Char('/');
    in.findings << left(d + q("Sherlock Jr 1924.mkv.part"), q("Half Download"), 14.2, at(9, 3)) << left(d + q("safety_last_1923.mkv.part"), q("Half Download"), 9.6, at(10, 12))
                << left(d + q("Plan 9 from Outer Space"), q("Samples and Pictures"), 4.1, at(8, 27), 9) << left(d + q("Topper 1937"), q("Samples and Pictures"), 1.6, at(7, 19), 8)
                << left(q(kMovies) + q("/Charade (1963)/charade-sample.mkv"), q("Sample"), 0.9, at(11, 20)) << left(d + q("made-for-each-other.sample.mkv"), q("Sample"), 0.8, at(6, 6))
                << left(d + q("The.Bat.1959.part2.rar"), q("Packed Download"), 0.4, at(5, 11)) << left(d + q("The.Bat.1959.part1.rar"), q("Packed Download"), 0.2, at(5, 11));

    // On the server everything is as it was at the check.
    for (const QString& p : toLookAt(in)) in.now.insert(p, Now{.type = 'f', .count = 1, .number = QString::number(in.now.size() + 1), .mount = q(kDrive)});
    for (const check::FilmFiles& f : std::as_const(in.films))
        for (const check::File& x : f.files) {
            in.now[x.path].size = x.size;
            in.now[x.path].modified = x.modified;
        }
    for (const check::Finding& f : std::as_const(in.findings)) {
        if (f.kind != check::Kind::LeftOver) continue;
        Now& n = in.now[f.path];
        n.type = f.isDir ? 'd' : 'f';
        n.size = f.size;
        n.modified = f.modified;
        n.count = f.count;
    }

    core::facts::Drive media, archive;
    media.mount = q(kDrive);
    media.device = q("/dev/sdb1");
    media.total = bytes(3.63 * 1024);
    media.free = bytes(412);
    s.drives = {media};

    const auto kept = [&s](const QString& path, const char* why, double gb, int daysAgo) {
        Kept k;
        k.server = q("Media Server");
        k.drive = q(kDrive);
        k.item.trashDir = q("/srv/Media Drive/.Trash-1000");
        k.item.name = path.section(QLatin1Char('/'), -1);
        k.item.originalPath = path;
        k.was = Now{.type = 'f', .size = bytes(gb), .count = 1, .number = q("1")};
        k.why = q(why);
        k.put = s.now.addDays(-daysAgo);
        k.clock = k.put.toSecsSinceEpoch();
        k.note = path;
        s.kept << k;
    };
    const auto second = [](const char* film) { return QStringLiteral("%1/%2/%2 - 1080p.mkv").arg(q(kMovies), q(film)); };
    kept(second("The Man with the Golden Arm (1955)"), "Second copy, 4K stays", 11.6, 9);
    kept(second("Beat the Devil (1953)"), "Second copy, 4K stays", 7.4, 9);
    kept(d + q("horror.express.1972.mkv.part"), "Half Download", 12.7, 8);
    kept(d + q("dementia-13.sample.mkv"), "Sample", 0.9, 8);
    kept(second("The Terror (1963)"), "Second copy, 4K stays", 9.2, 2);
    kept(d + q("The.Ape.Man.1943.part1.rar"), "Packed Download", 4.9, 2);
    return s;
}

QStringList chosen(const Found& f)
{
    QStringList l;
    for (const Offer& o : f.offers)
        if (o.cannot.isEmpty() && (o.kind == Kind::Twice || o.size() > bytes(1)) && o.name != q("D.O.A. (1950)")) l << o.id;
    return l;
}

}  // namespace roomsample
