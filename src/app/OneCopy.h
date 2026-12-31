// The app is started once for each app data folder: started again, the copy that runs already (its window may be closed, beside
// the clock) shows its window, and the new one ends. The unattended update (--update-all) is one of them too: two would save
// the same list, and the later one would undo what the other has noted.
#pragma once

#include <QObject>
#include <QString>

class QLocalServer;

class OneCopy : public QObject {
    Q_OBJECT
public:
    explicit OneCopy(const QString& folder, QObject* parent = nullptr);
    enum class As { Window, Update };
    // True: another copy has this folder, and was asked to show itself (or to do the update). False: this is the one now.
    // An update that is under way makes room for a window: it stops, saves and ends, and tookOver() is true.
    bool another(As as = As::Window);
    bool tookOver() const { return m_tookOver; }

signals:
    void startedAgain();
    void updateWanted();
    void windowWanted();                          // (to an unattended update: end)

private:
    void listen(As as);
    bool m_tookOver = false;
    QString m_name;
    QLocalServer* m_server = nullptr;
};
