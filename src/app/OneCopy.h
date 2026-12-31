// The app is started once for each app data folder: started again, the copy that runs already (its window may be closed, beside
// the clock) shows its window, and the new one ends.
#pragma once

#include <QObject>
#include <QString>

class QLocalServer;

class OneCopy : public QObject {
    Q_OBJECT
public:
    explicit OneCopy(const QString& folder, QObject* parent = nullptr);
    // True: another copy has this folder, and was asked to show itself. False: this is the one now.
    bool another();

signals:
    void startedAgain();

private:
    QString m_name;
    QLocalServer* m_server = nullptr;
};
