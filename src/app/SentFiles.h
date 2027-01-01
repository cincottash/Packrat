// What was sent, and where it went (transfer.json in the app data folder). Transfer doesn't offer it as new again, and
// Staging knows it when it isn't in the source folder any more. The files on the server themselves are not looked at here.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

class SentFiles : public QObject {
    Q_OBJECT
public:
    struct One {
        QString to;                 // "Media Server:/Media_10/Movies/Faust (1926)/Faust (1926).avi"; here: its path
        QString name;               // in the folder it was sent from: "Movies/Faust (1926)/Faust (1926).avi"
        qint64 size = 0;
        QDateTime when;
    };
    static SentFiles& all();

    const One* sentTo(const QString& to, qint64 size);       // this file is there; nullptr: not known
    const One* sentAs(const QString& name, qint64 size);     // a file of this name went somewhere: the last time
    QStringList under(const QString& folder);               // the files known to be in it ("Media Server:/srv/media/TV/Bonanza (1959)/")
    void add(const QList<One>& files);
    void forget(const QStringList& to);                      // not known any more
    // Send Again: they are written once more, also over a file of the same size. True until they have arrived.
    void sendAgain(const QList<One>& files);
    bool wantsAgain(const QString& to);

signals:
    void changed();

private:
    void look();                                             // reads the file, once for each app data folder
    void save() const;
    QString m_file;
    QHash<QString, One> m_all;                               // by `to`
    QHash<QString, QString> m_names;                         // name -> `to`, the latest
};
