// The downloads of one run: which video is next, how many run at once, Pause (kept in memory only), Stop, and the
// numbers the Progress card shows (speed, time left).
#pragma once

#include "Engine.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QTimer>
#include <QObject>
#include <QPair>

namespace core {

class DownloadQueue : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Running, Paused };
    struct Active {
        Job job;
        qint64 done = 0, total = 0;
        bool heard = false;                  // the engine has reported on it since it (re)started
    };

    explicit DownloadQueue(Engine* engine, QObject* parent = nullptr);

    void setParallel(int n);                 // applies at once, also mid-run
    int parallel() const { return m_parallel; }
    void setRetries(int n) { m_retries = qBound(0, n, 10); }        // a failed video is tried again this often
    void setPauseSeconds(int s) { m_pauseMs = qBound(0, s, 600) * 1000; }   // between two videos starting
    void setSpeedWindow(int seconds);        // the speed shown is averaged over this long (View > Units)
    int speedWindowSeconds() const { return int(m_speedWindowMs / 1000); }
    void start(const QList<Job>& jobs);
    void pause();                            // active downloads stop; their partial files stay for Resume
    void resume();
    void stop();                             // ends the run; what's left stays chosen for the next one

    State state() const { return m_state; }
    int total() const { return m_total; }
    int finishedCount() const { return m_ok; }
    int failedCount() const { return m_failed; }
    int remaining() const { return int(m_pending.size() + m_active.size()); }
    qint64 bytesTotal() const;               // estimated bytes of the whole run
    qint64 bytesDone() const;                // finished videos, the active ones' progress, and what paused ones have
    double speed() const;                    // bytes per second over the speed window (0 while paused)
    qint64 secondsLeft() const;              // from the last two minutes' progress; -1 while unknown
    const QList<Active>& active() const { return m_active; }
    // The videos in work: the active ones; while paused the ones Resume goes on with, with what they have already.
    const QList<Active>& inWork() const { return m_state == State::Paused ? m_halted : m_active; }
    int percentOf(const QString& videoId) const;   // how far it is, also paused or waiting to be tried again; -1: not begun

signals:
    void jobStarted(const core::Job& job);
    void jobFinished(const core::Job& job, const core::Outcome& outcome);
    void jobRetrying(const core::Job& job, const QString& error, int attempt);
    void changed();
    void allDone(bool stopped);

private:
    void fill();
    void sample();
    void onProgress(const QString& videoId, qint64 done, qint64 total);
    void onFinished(const QString& videoId, const Outcome& outcome);

    Engine* m_engine;
    int m_parallel = 2;
    int m_retries = 3;
    int m_pauseMs = 0;
    qint64 m_speedWindowMs = 10000;
    QHash<QString, int> m_attempts;          // video id -> failed attempts in this run
    QElapsedTimer m_sinceStart;              // since the last video started (the pause between videos)
    QTimer m_pauseTimer;
    State m_state = State::Idle;
    QList<Job> m_pending;
    QList<Active> m_active;
    QList<Active> m_halted;                  // what was active when Pause was clicked
    QHash<QString, QPair<qint64, qint64>> m_partial;   // half-done, not running now: video id -> (bytes, of how many)
    qint64 m_received = 0;                   // bytes that came in during this run: speed and time left go by these
    int m_total = 0, m_ok = 0, m_failed = 0;
    qint64 m_bytesTotal = 0, m_bytesFinished = 0;
    QElapsedTimer m_clock;                   // runs only while Running: a pause never counts as slow
    qint64 m_clockOffset = 0;                // time run before the last pause
    QList<QPair<qint64, qint64>> m_samples;  // (run time ms, bytes received), the last two minutes
    qint64 m_lastLeft = -1;                  // the estimate shown while paused
};

}  // namespace core
