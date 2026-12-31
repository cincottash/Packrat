// What is inside the server's films and sound files (core/MediaInfo), asked for while they are looked at: a few files at a
// time and one question after the other, over a connection of its own that is opened with the first one, at the server's
// lowest priority. Who shows files says which ones are in view (want), or chosen (ask); what isn't in view any more isn't
// asked about. Answers are kept in memory, by path, size and time: a file that was changed is read again.
#pragma once

#include "core/MediaInfo.h"

#include <QCache>
#include <QObject>
#include <QSet>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

class SshConnection;

class MediaProbe : public QObject {
    Q_OBJECT
public:
    explicit MediaProbe(QObject* parent = nullptr);
    ~MediaProbe() override;

    struct File {
        QString path;
        qint64 size = 0, modified = 0;
        QString key() const { return path + QLatin1Char('\n') + QString::number(size) + QLatin1Char('\n') + QString::number(modified); }
        bool operator==(const File&) const = default;
    };
    void start(SshConnection* first);                         // the page is connected; nothing is asked yet
    void stop();                                              // disconnected: everything is forgotten
    const core::media::Info* known(const File& f) const;      // nullptr: not known yet
    const core::media::Brief* brief(const File& f) const;     // the same in the words of a list's row
    void want(const QList<File>& inView);                     // these and no others, the first one first
    void ask(const File& f);                                  // the chosen one, before all others
    void need(const File& f);                                 // a window waits for it: before that, whatever is chosen next
    void makeWay();                                           // the page needs its line, if that is the one that is used
    void forget(const File& f);                               // to be read again
    void give(const File& f, const core::media::Info& i);     // the README's pictures and tests: this one, no server
    bool pending(const File& f) const;                        // it was asked for, and there is no answer yet
    int programs() const { return m_read; }                   // tests: files read on the server

    static constexpr int kAtOnce = 4;                         // files for one question

signals:
    void arrived(const QString& path);                        // known() has it now, or it wasn't told
    void stopped();

private:
    void next();
    SshConnection* line();
    void failed(const QList<File>& of);

    SshConnection* m_first = nullptr;
    SshConnection* m_own = nullptr;
    bool m_opening = false;
    core::media::Tools m_tools;
    struct Known {
        core::media::Info info;
        core::media::Brief brief;
    };
    void keep(const File& f, const core::media::Info& i);
    mutable QCache<QString, Known> m_known;
    QList<File> m_wanted, m_needed, m_running;
    File m_chosen;
    QSet<QString> m_failed;                                   // the line broke, or the server didn't answer: not again and again
    std::shared_ptr<std::atomic_bool> m_stop;                 // of the question that runs
    int m_round = 0, m_read = 0;
};

// One file of this PC, with the ffprobe that came with ffmpeg.
namespace localmedia {
QString program(const QString& ffmpegFolder);                 // empty: it isn't there
void read(QObject* owner, const QString& program, const QString& file, std::function<void(const core::media::Info&)> done);
}  // namespace localmedia
