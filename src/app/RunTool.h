// Runs a program without waiting for it (expressvpnctl, tailscale) and brings what it wrote. It belongs to `owner`: gone
// with it. One that takes longer than timeoutMs is stopped. input: what it reads, for one that asks questions.
#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <functional>

// As administrator (Windows asks first), without waiting for it. False: it couldn't start, or was declined.
bool runElevated(const QString& program, const QStringList& args);

inline void runTool(QObject* owner, const QString& program, const QStringList& args, int timeoutMs,
                    std::function<void(int code, QString out, QString err)> done,   // -1: not started, -2: stopped or crashed
                    const QByteArray& input = {})
{
    auto* p = new QProcess(owner);
    auto* timer = new QTimer(p);
    timer->setSingleShot(true);
    QObject::connect(timer, &QTimer::timeout, p, [p] { p->kill(); });
    QObject::connect(p, &QProcess::finished, owner, [p, done](int code, QProcess::ExitStatus st) {
        const QString out = QString::fromUtf8(p->readAllStandardOutput());
        const QString err = QString::fromUtf8(p->readAllStandardError());
        p->deleteLater();
        done(st == QProcess::CrashExit ? -2 : code, out, err.isEmpty() && st == QProcess::CrashExit ? QStringLiteral("It didn't answer in time.") : err);
    });
    QObject::connect(p, &QProcess::errorOccurred, owner, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        done(-1, QString(), QStringLiteral("It couldn't be started."));
    });
    timer->start(timeoutMs);
    p->start(program, args);
    if (!input.isEmpty()) p->write(input);
    p->closeWriteChannel();   // a program that asks something gets no answer instead of waiting for one
}
