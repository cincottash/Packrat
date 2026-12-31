// The inside of the player (libmpv, 50 MB) isn't part of the program: it is fetched once, when something is played here for
// the first time, from this project's own releases, and only used if it is byte for byte the one expected. On Linux it is
// the system's.
#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

class PlayerLibrary : public QObject {
    Q_OBJECT
public:
    struct From {
        QString address, sha256;
        qint64 bytes = 0;
    };
    explicit PlayerLibrary(const QString& toolsFolder, QObject* parent = nullptr);
    static From usual();                                      // what is fetched on this system; empty address: nothing is
    void setFrom(const From& f) { m_from = f; }               // tests: another place
    void setMissingForTests(const QString& why) { m_missing = why; }

    bool ready(QString* why = nullptr);                       // it's here, and loaded now
    static bool canFetch();                                   // false: only the system can install it
    void fetch();                                             // progress(), then done()
    void stop();
    bool busy() const { return m_busy; }
    QString file() const;

signals:
    void progress(qint64 got, qint64 of);                     // got == of: it's being unpacked
    void done(bool ok, const QString& error);                 // stopped: false, without words

private:
    void unpack(const QString& archive);
    void end(bool ok, const QString& error);
    void report(qint64 got, qint64 of);                       // in the window's list of jobs

    QString m_folder, m_missing;
    From m_from;
    QNetworkAccessManager* m_net = nullptr;
    QPointer<QNetworkReply> m_reply;
    bool m_busy = false, m_stopped = false;
};
