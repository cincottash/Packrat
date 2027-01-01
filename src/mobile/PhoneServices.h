// The Services screen: Docker's containers and the server's own services, with starting, stopping, restarting and their
// logs. Stopping and restarting ask first.
#pragma once

#include "PhoneServer.h"

#include <QVariantList>

class PhoneServices : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.services")
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool looked READ looked NOTIFY changed)
    Q_PROPERTY(QString logTitle READ logTitle NOTIFY logChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(bool logLoading READ logLoading NOTIFY logChanged)
public:
    PhoneServices(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);

    QVariantList list() const;
    bool loading() const { return m_loading; }
    bool looked() const { return m_looked; }
    QString logTitle() const { return m_logOf.name.isEmpty() ? QString() : m_logOf.title(); }
    QString log() const { return m_log; }
    bool logLoading() const { return m_logLoading; }
    QString working() const { return m_working; }                    // the service that is being started or stopped

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void act(int row, const QString& what);              // start, stop, restart
    Q_INVOKABLE void openLog(int row);
    void openLogOf(const core::care::Service& s);                    // one that isn't in the list
    Q_INVOKABLE void refreshLog();
    Q_INVOKABLE void copyLog();

signals:
    void changed();
    void logChanged();
    void said(const QString& text);
    void stopping(const QStringList& containers);                    // the user stops these now: no reason for an alert

private:
    void actNow(const core::care::Service& s, core::care::Action a);

    PhoneServer& m_server;
    std::function<void(const Question&, Answer)> m_ask;
    QList<core::care::Service> m_list;
    QString m_working;                                               // the service something is being done to
    bool m_loading = false, m_looked = false, m_logLoading = false;
    bool m_keepOrder = false;                                        // the next look keeps the list's order
    core::care::Service m_logOf;
    QString m_log;
    int m_round = 0;
};
