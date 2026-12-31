#include "JobsSample.h"

#include "Jobs.h"
#include "core/Format.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QTimer>

#include <memory>

namespace {

struct One {
    Jobs::Job job;
    qint64 bytes = 0;                        // of the whole job
    double speed = 0;
    QString words;                           // "%1 of 33 files to Media Server", its number goes with the share
    int parts = 0;
};

class SampleJobs : public QObject {
public:
    explicit SampleJobs(QObject* parent) : QObject(parent)
    {
        const qint64 mb = 1024 * 1024, gb = 1024 * mb;
        const QDateTime now = Jobs::it()->now();
        const qint64 today = now.time().msecsSinceStartOfDay() / 1000;      // (soon after midnight it all was a moment ago)
        const auto done = [&](const char* id, const char* page, const char* title, const char* detail, int minutesAgo, const char* place = "") {
            Jobs::Job j;
            j.id = QString::fromLatin1(id);
            j.page = QString::fromLatin1(page);
            j.title = QString::fromUtf8(title);
            j.detail = QString::fromUtf8(detail);
            j.state = Jobs::State::Done;
            j.at = now.addSecs(-qMin<qint64>(60 * minutesAgo, today * minutesAgo / 240));
            if (*place) {
                j.server = QStringLiteral("Media Server");
                j.place = QString::fromLatin1(place);
            }
            Jobs::it()->set(this, j);
        };
        done("s/d1", "youtube", "Orbital Workshop", "5 videos, 2.4 GB", 230);
        done("s/d2", "librarycheck", "Library Check", "67 need attention", 190);
        done("s/d3", "docker", "Updating jellyfin", "Media Server", 160);
        done("s/d4", "server", "Copying Music to Backup", "On Media Server", 120, "/srv/media/Backup/Music");
        done("s/d5", "torrents", "Nosferatu (1922)", "4.4 GB", 100);
        done("s/d6", "space", "What Takes Up Space", "Media Drive scanned, 1,775 files", 44);
        done("s/d7", "transfer", "Sherlock Jr. (1924)", "Uploaded to Movies, 5.1 GB", 30, "/srv/media/Movies/Sherlock Jr. (1924)");
        Jobs::Job f;
        f.id = QStringLiteral("s/faust");
        f.page = QStringLiteral("transfer");
        f.title = QStringLiteral("Faust (1926)");
        f.detail = QStringLiteral("Upload: Media Server didn't answer for 2 minutes");
        f.state = Jobs::State::Failed;
        f.at = now.addSecs(-600);
        f.again = [this] { add("s/faust", "transfer", "up", "Faust (1926)", "To Media Server", 0, 6 * gb, 74 * mb, 0); };
        Jobs::it()->set(this, f);
        add("s/bonanza", "transfer", "up", "Bonanza, Season 2", "%1 of 33 files to Media Server", 0.64, 102 * gb, 88 * mb, 33);
        add("s/night", "torrents", "download", "Night of the Living Dead (1968)", "Torrent", 0.23, 6 * gb, 6.2 * mb, 0);
        add("s/space", "space", "space", "What Takes Up Space", "Scanning Media Drive", 0.41, 0, 0, 0);
        Jobs::Job w;
        w.id = QStringLiteral("s/copy");
        w.page = QStringLiteral("server");
        w.icon = QStringLiteral("copy");
        w.title = QStringLiteral("Copying Shows to Backup");
        w.detail = QStringLiteral("Starts when the jobs before it are done");
        w.state = Jobs::State::Waiting;
        w.stop = [] { Jobs::it()->drop(QStringLiteral("s/copy")); };
        Jobs::it()->set(this, w);
        Jobs::Job s;
        s.id = QStringLiteral("s/music");
        s.page = QStringLiteral("transfer");
        s.icon = QStringLiteral("transfer");
        s.title = QStringLiteral("Sync: Music");
        s.state = Jobs::State::Waiting;
        s.at = QDateTime(now.date().addDays(1), QTime(3, 0));
        s.start = [this] { add("s/music", "transfer", "transfer", "Sync: Music", "To Media Server", 0, 2 * 1024LL * 1024 * 1024, 61.0 * 1024 * 1024, 0); };
        Jobs::it()->set(this, s);
        auto* t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this] { step(); });
        t->start(500);
    }

private:
    void add(const char* id, const char* page, const char* icon, const char* title, const char* words, double share, qint64 bytes, double speed, int parts)
    {
        One o;
        o.job.id = QString::fromLatin1(id);
        o.job.page = QString::fromLatin1(page);
        o.job.icon = QString::fromLatin1(icon);
        o.job.title = QString::fromUtf8(title);
        o.job.share = share;
        o.words = QString::fromUtf8(words);
        o.bytes = bytes;
        o.speed = speed;
        o.parts = parts;
        const QString key = o.job.id;
        const auto state = [this, key](Jobs::State s) {
            for (One& x : m_all)
                if (x.job.id == key) {
                    x.job.state = s;
                    show(x);
                }
        };
        if (speed > 0) {
            o.job.pause = [state] { state(Jobs::State::Paused); };
            o.job.resume = [state] { state(Jobs::State::Running); };
        }
        o.job.stop = [this, key] {
            m_all.removeIf([&key](const One& x) { return x.job.id == key; });
            Jobs::it()->drop(key);
        };
        m_all << o;
        show(o);
    }
    void show(One& o)
    {
        const double part = o.job.share;
        QStringList l{o.parts ? o.words.arg(int(part * o.parts)) : o.words};
        const bool runs = o.job.state == Jobs::State::Running;
        if (runs && o.speed > 0) l << core::fmt::speed(o.speed);
        o.job.detail = l.join(QStringLiteral(", "));
        o.job.left = runs && o.speed > 0 ? qint64(double(o.bytes) * (1 - part) / o.speed) : -1;
        Jobs::it()->set(this, o.job);
    }
    void step()
    {
        for (qsizetype i = m_all.size() - 1; i >= 0; --i) {
            One& o = m_all[i];
            if (o.job.state != Jobs::State::Running) continue;
            o.job.share += o.speed > 0 ? o.speed * 0.5 / double(o.bytes) : 0.004;
            if (o.job.share < 1) {
                show(o);
                continue;
            }
            const One was = m_all.takeAt(i);
            Jobs::it()->done(was.job.id, was.bytes ? core::fmt::size(was.bytes) : QStringLiteral("Media Drive scanned"));
        }
    }
    QList<One> m_all;
};

}  // namespace

void sampleJobs(QObject* owner) { new SampleJobs(owner); }
