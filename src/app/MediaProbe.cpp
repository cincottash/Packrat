#include "MediaProbe.h"

#include "SshConnection.h"
#include "core/RemoteOps.h"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

namespace media = core::media;

MediaProbe::MediaProbe(QObject* parent) : QObject(parent)
{
    m_known.setMaxCost(6000);                                 // a few KB each
}

MediaProbe::~MediaProbe() { stop(); }

void MediaProbe::start(SshConnection* first)
{
    stop();
    m_first = first;
}

void MediaProbe::stop()
{
    ++m_round;                                                // what is on its way is for nobody
    if (m_stop) *m_stop = true;
    m_stop.reset();
    if (m_own) {
        m_own->cut();
        m_own->deleteLater();
        m_own = nullptr;
    }
    m_first = nullptr;
    m_opening = false;
    m_tools = {};
    m_known.clear();
    m_wanted.clear();
    m_needed.clear();
    m_running.clear();
    m_failed.clear();
    m_chosen = {};
    emit stopped();
}

const media::Info* MediaProbe::known(const File& f) const
{
    const Known* k = m_known.object(f.key());
    return k ? &k->info : nullptr;
}

const media::Brief* MediaProbe::brief(const File& f) const
{
    const Known* k = m_known.object(f.key());
    return k ? &k->brief : nullptr;
}

void MediaProbe::keep(const File& f, const media::Info& i) { m_known.insert(f.key(), new Known{i, media::brief(i)}); }

bool MediaProbe::pending(const File& f) const { return !known(f) && (m_chosen == f || m_wanted.contains(f) || m_needed.contains(f) || m_running.contains(f)); }

void MediaProbe::give(const File& f, const media::Info& i)
{
    keep(f, i);
    emit arrived(f.path);
}

void MediaProbe::forget(const File& f)
{
    m_known.remove(f.key());
    m_failed.remove(f.key());
}

void MediaProbe::want(const QList<File>& inView)
{
    m_wanted = inView;
    m_wanted.removeIf([this](const File& f) { return known(f) || m_running.contains(f) || m_failed.contains(f.key()); });
    // Nobody looks at what is being read any more: another folder, or scrolled on.
    const bool looked = std::any_of(m_running.cbegin(), m_running.cend(), [&](const File& f) { return f == m_chosen || inView.contains(f) || m_needed.contains(f); });
    if (!m_running.isEmpty() && !looked && m_stop) *m_stop = true;
    next();
}

void MediaProbe::ask(const File& f)
{
    m_chosen = f;
    if (!f.path.isEmpty()) m_failed.remove(f.key());
    next();
}

void MediaProbe::need(const File& f)
{
    m_failed.remove(f.key());
    if (!m_needed.contains(f)) m_needed << f;
    next();
}

void MediaProbe::makeWay()
{
    if (!m_running.isEmpty() && m_stop && !(m_own && m_own->isOpen())) *m_stop = true;
}

SshConnection* MediaProbe::line()
{
    if (m_own && m_own->isOpen()) return m_own;
    if (!m_first || !m_first->isOpen()) return nullptr;
    if (m_own && !m_opening) return m_first;                  // the server takes no more connections: over the page's
    if (!m_own) {
        m_opening = true;
        m_own = new SshConnection(this);
        QPointer<MediaProbe> self(this);
        m_own->openLike(*m_first, [self, round = m_round](const SshConnection::Opened&) {
            if (!self || round != self->m_round) return;
            self->m_opening = false;
            self->next();
        });
    }
    return nullptr;
}

void MediaProbe::next()
{
    if (!m_first || !m_running.isEmpty() || m_opening) return;
    QList<File> now;
    const auto open = [this](const File& f) { return !f.path.isEmpty() && !known(f) && !m_failed.contains(f.key()); };
    m_needed.removeIf([&](const File& f) { return !open(f); });
    if (!open(m_chosen)) m_chosen = {};
    m_wanted.removeIf([&](const File& f) { return !open(f); });
    // What a window waits for and what is chosen are asked for alone, so that they are there soon.
    if (!m_needed.isEmpty()) now << m_needed.first();
    else if (open(m_chosen)) now << m_chosen;
    else now = m_wanted.mid(0, kAtOnce);
    if (now.isEmpty()) return;
    SshConnection* c = line();
    if (!c) return;                                           // it is being opened: then again
    if (c == m_first) now = now.mid(0, 1);                    // (the page may need its line any moment)
    m_running = now;
    m_stop = std::make_shared<std::atomic_bool>(false);
    struct Answer {
        media::Tools tools;
        QHash<QString, QString> cannot;
        QHash<QString, QByteArray> said;
        bool ok = false;
    };
    QStringList paths;
    for (const File& f : std::as_const(now)) paths << f.path;
    QPointer<MediaProbe> self(this);
    c->run<Answer>([paths, tools = m_tools, stop = m_stop](core::SshSession& s) {
        Answer a;
        a.tools = tools;
        const auto stopped = [&stop] { return stop->load(); };
        if (stopped()) return a;
        QByteArray out;
        int code = 0;
        QString error;
        if (!a.tools.asked) {
            if (!s.look(media::findCommand(), &out, nullptr, &code, &error, stopped)) return a;
            a.tools = media::parseTools(QString::fromUtf8(out));
            out.clear();
        }
        const QString command = media::readCommand(a.tools, paths, &a.cannot);
        // (Stopped: what runs on the server ends as well.)
        a.ok = command.isEmpty() || s.look(core::remote::stoppable(command), &out, nullptr, &code, &error, stopped);
        a.said = media::answers(out, paths);
        return a;
    }, [self, round = m_round, now, stop = m_stop](const Answer& a) {
        if (!self || round != self->m_round) return;
        self->m_running.clear();
        const bool given = *stop;                             // it was stopped: what is still wanted is asked for again
        if (a.tools.asked) self->m_tools = a.tools;
        for (const File& f : now) {
            media::Info i;
            if (const QString why = a.cannot.value(f.path); !why.isEmpty()) {
                i.path = f.path;
                i.size = f.size;
                i.why = why;
            } else if (a.said.contains(f.path) && (a.ok || !a.said.value(f.path).trimmed().isEmpty())) {
                ++self->m_read;
                i = media::parse(a.said.value(f.path), f.path, f.size);
                if ((!a.ok || given) && !i.ok()) continue;    // cut off in the middle of its answer
            } else {
                continue;
            }
            self->keep(f, i);
            emit self->arrived(f.path);
        }
        if (!given) self->failed(now);
        self->next();
    });
}

// The line broke or the server didn't answer: whoever waits is told once, and the next look at the file asks again.
void MediaProbe::failed(const QList<File>& of)
{
    for (const File& f : of) {
        if (known(f)) continue;
        m_failed.insert(f.key());
        m_needed.removeAll(f);
        m_wanted.removeAll(f);
        if (f == m_chosen) m_chosen = {};
        emit arrived(f.path);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// This PC

namespace localmedia {

QString program(const QString& ffmpegFolder)
{
#ifdef Q_OS_WIN
    const QString name = QStringLiteral("ffprobe.exe");
#else
    const QString name = QStringLiteral("ffprobe");
#endif
    if (const QString p = QDir(ffmpegFolder).filePath(name); !ffmpegFolder.isEmpty() && QFileInfo::exists(p)) return p;
    return QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
}

void read(QObject* owner, const QString& program, const QString& file, std::function<void(const media::Info&)> done)
{
    auto* p = new QProcess(owner);
    auto* timer = new QTimer(p);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, p, [p] { p->kill(); });
    QObject::connect(p, &QProcess::finished, owner, [p, file, done](int, QProcess::ExitStatus st) {
        const QByteArray out = st == QProcess::CrashExit ? QByteArray() : p->readAllStandardOutput();
        p->deleteLater();
        done(media::parse(out, file, QFileInfo(file).size()));
    });
    QObject::connect(p, &QProcess::errorOccurred, owner, [p, file, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        media::Info i;
        i.path = file;
        i.size = QFileInfo(file).size();
        i.why = QStringLiteral("ffprobe, the program that reads it, couldn't be started.");
        done(i);
    });
#ifdef Q_OS_WIN
    p->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= 0x00004000; });   // BELOW_NORMAL_PRIORITY_CLASS
#endif
    timer->start(30000);
    p->start(program, media::arguments() << QStringLiteral("--") << QDir::toNativeSeparators(file));
    p->closeWriteChannel();
}

}  // namespace localmedia
