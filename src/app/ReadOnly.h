// Read Only: a server that is looked at and copied from, but on which nothing is changed. The connections refuse it by
// themselves (core::SshSession); here is what every page needs to say so beforehand: is it, why, and when it changes.
#pragma once

#include <QColor>
#include <QIcon>
#include <QObject>
#include <QPointer>

#include <functional>

class QAction;
class QComboBox;

class ReadOnly : public QObject {
    Q_OBJECT
public:
    static ReadOnly& all();

    // Why nothing may be changed on that server, as a sentence for a tip or a message; empty: it may.
    static QString why(const QString& server);
    // At once, for every page and every open connection. (Its settings are saved by the one who asks for it.)
    void set(const QString& server, bool on);
    // The server has another name now: its lock, and the connections that are open, go with it.
    void rename(const QString& from, const QString& to);
    // Asks once before it's turned off.
    static bool mayTurnOff(QWidget* parent, const QString& server);

    // Something that changes a server right now ("Copying Movies to Documents") would be cut in half by a lock: it can't
    // be turned on before that has ended. A page says here what it does; empty: nothing on that server.
    void addWork(QObject* page, std::function<QString(const QString& server)> doing);
    QString whyNotOn(const QString& server) const;

    // The padlock beside a server's name. In a list of servers (their names are the entries' data) it comes and goes by itself.
    static QIcon padlock();
    static QColor color();                                    // amber, as the theme has it for what needs a look
    static QColor ground();                                   // and, soft, behind the words and around them
    static QColor edge();
    static void mark(QComboBox* servers);
    static void mark(QAction* entry, const QString& server);

signals:
    void changed(const QString& server);
    void renamed(const QString& from, const QString& to);

private:
    struct Work {
        QPointer<QObject> page;
        std::function<QString(const QString&)> doing;
    };
    QList<Work> m_work;
};
