// Starts one of the programs the app works with (ExpressVPN, Windscribe, qBittorrent, Tailscale) in the background: it runs,
// and only the app's own page is seen. Then it waits until the program answers.
//
// How its window stays away, on Windows:
//   Switch     the program has a switch for that, the one its makers use when it starts with Windows
//   Minimized  it has none (qBittorrent): Windows tells it to start minimized, and a window that comes up all the same is
//              minimized as soon as it is there
//   Watched    likewise, without telling it (Windscribe: its makers do it this way too; started minimized, it doesn't react)
// Minimized, never hidden from outside: a program whose window was hidden behind its back takes it for shown, and neither
// its icon beside the clock nor a second start brings it back.
// Elsewhere only the switch is there. Nothing is ever told to close, and no program's settings are touched.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

class QuietStart : public QObject {
    Q_OBJECT
public:
    enum class Way { Switch, Minimized, Watched };
    struct Program {
        QString name;                        // "qBittorrent"
        QString path;                        // empty: not installed
        QStringList args;                    // for a quiet start only
        Way way = Way::Switch;
        QString file() const;                // what its process is called: "qbittorrent.exe"
    };
    static Program qBittorrent();
    static Program tailscale();              // its app; Windows only
    static Program expressVpn(const QString& path);
    static Program windscribe(const QString& path);

    static bool runs(const Program& p);      // now, started by whomever
    static bool isQuiet(const Program& p);   // false: here its window comes up as well
    static bool launch(const Program& p, QString* error = nullptr);   // quietly; the caller has looked whether it runs
    static bool show(const Program& p);      // its own window: started as with a double-click, which brings up one that runs

    enum class End {
        Ready,                               // it answers
        TooLong,                             // it runs, but didn't answer in time
        NotStarted,                          // Windows didn't start it
        Gone,                                // it ended again
        Stopped,                             // stopWaiting(): the program goes on
    };
    using Answer = std::function<void(bool there)>;
    using Ask = std::function<void(const Answer& answer)>;   // is it there? Asked each second, one question at a time

    explicit QuietStart(QObject* parent = nullptr);
    void start(const Program& p, Ask ask);   // started only if it doesn't run yet
    void wait(Ask ask);                      // only the waiting
    void stopWaiting();
    void startClockAgain() { m_since.start(); }   // Windows asked for permission meanwhile
    bool isWaiting() const { return m_waiting; }
    static int seconds();                    // how long it waits at most, for the words on a page

    // Tests: these instead of Windows; what is left empty stays as it is.
    struct Os {
        std::function<QString(const QString& name)> find;                    // where the program is
        std::function<bool(const Program&)> runs;
        std::function<bool(const Program&, bool quiet, QString* error)> launch;
        std::function<bool(const QString& program, const QStringList& args)> elevated;
    };
    static void setOsForTests(const Os& os);
    static void setRunsForTests(const QString& name, std::function<bool()> runs);   // for one program; before Os::runs
    static void setTimesForTests(int askMs, int waitMs);
    static bool elevated(const QString& program, const QStringList& args);   // runElevated(), or the tests' own

signals:
    void ended(QuietStart::End end, const QString& why);   // why: what Windows said (NotStarted)

private:
    void ask();
    void finish(End end, const QString& why = {});

    Ask m_ask;
    Program m_program;
    QTimer m_timer;
    QElapsedTimer m_since;
    bool m_waiting = false, m_asking = false;
    int m_round = 0;                         // an answer to an earlier wait is left aside
    int m_missing = 0;                       // looks in a row that didn't find its process
};
