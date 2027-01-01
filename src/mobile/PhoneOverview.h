// The Overview screen: what needs attention on the server in use, with what can be done about it, how busy it is and how
// full its drives are. What is wrong, and how that is said, comes from the same code as on the PC (core/Health.h,
// core/Smart.h, core/ServerFacts.h). It asks only while the screen is open, and it only reads: starting a container is the
// Docker part's.
#pragma once

#include "PhoneConsole.h"
#include "PhoneDocker.h"
#include "PhoneServer.h"
#include "PhoneServices.h"

#include "core/Health.h"
#include "core/ServerFacts.h"
#include "core/Smart.h"

#include <QSet>
#include <QVariantList>

class PhoneOverview : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.overview")
    Q_PROPERTY(bool sample READ sample NOTIFY changed)
    Q_PROPERTY(QString server READ server NOTIFY changed)            // its name
    Q_PROPERTY(bool looking READ looking NOTIFY changed)
    Q_PROPERTY(bool looked READ looked NOTIFY changed)               // the server has answered since it was opened
    Q_PROPERTY(QString problem READ problem NOTIFY changed)          // why there is nothing to see, or nothing new
    Q_PROPERTY(QString summary READ summary NOTIFY changed)          // "2 alerts"; empty: none, or not known yet
    Q_PROPERTY(QString fine READ fine NOTIFY changed)                // under "Nothing needs attention"
    // Each: key, icon, tone (err, warn), title, text, does (each: key, text, changes: not with Read Only)
    Q_PROPERTY(QVariantList alerts READ alerts NOTIFY alertsChanged)
    Q_PROPERTY(QString starting READ starting NOTIFY changed)        // the key of the one that is being started
    Q_PROPERTY(QVariantList drives READ drives NOTIFY drivesChanged) // name, path, free, used in %, full
    Q_PROPERTY(QVariantMap load READ load NOTIFY loadChanged)        // cpu, cpuShare, memory, memoryShare
public:
    PhoneOverview(PhoneStore& store, PhoneServer& server, PhoneServices& services, PhoneDocker& docker, PhoneConsole& console,
                  std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);

    bool sample() const { return m_sample; }
    QString server() const { return m_sample ? QStringLiteral("Media Server") : m_store.current(); }
    bool looking() const { return m_looking; }
    bool looked() const { return m_look.ok; }
    QString problem() const { return m_problem; }
    QString summary() const;
    QString fine() const;
    QVariantList alerts() const { return m_alerts; }
    QString starting() const { return m_starting; }
    QVariantList drives() const { return m_drives; }
    QVariantMap load() const { return m_load; }

    Q_INVOKABLE void look();                                         // the screen is there
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void tick();                                         // every 5 seconds while it shows
    Q_INVOKABLE void act(const QString& key, const QString& what);   // one of an alert's `does`

    void showSample();                                               // a made-up server, for pictures

signals:
    void changed();
    void alertsChanged();
    void drivesChanged();
    void loadChanged();
    void pageWanted(const QString& page);                            // LogPage of the services, ConsolePage
    void folderWanted(const QString& path);                          // in Files
    void said(const QString& text);

private:
    void ask();
    void askDrives();                                                // what they say about themselves: once a day
    void sampleNow();
    void took(const core::health::Look& l);
    void fill();
    void fillDrives();
    void fillLoad();
    void forget();
    void recall();
    void remember();
    QDateTime now() const { return QDateTime::currentDateTime(); }

    PhoneStore& m_store;
    PhoneServer& m_server;
    PhoneServices& m_services;
    PhoneDocker& m_docker;
    PhoneConsole& m_console;
    std::function<void(const Question&, Answer)> m_ask;

    const core::health::Rules m_rules;                               // as they are at first on the PC
    core::health::Look m_look;
    core::health::Memory m_memory;
    QList<core::smart::Disk> m_disks, m_before;                      // today's, and the day before's
    QDateTime m_disksAsked;
    QList<core::health::Finding> m_found;
    QSet<QString> m_open;                                            // their keys: what is there already goes a little later
    core::facts::Meter m_meter;
    QDateTime m_last, m_lastSample;
    QString m_problem, m_starting;
    QVariantList m_alerts, m_drives;
    QVariantMap m_load;
    int m_round = 0;                                                 // counts servers: an answer of an earlier one is left alone
    bool m_sample = false, m_looking = false, m_sampling = false, m_askingDrives = false;
};
