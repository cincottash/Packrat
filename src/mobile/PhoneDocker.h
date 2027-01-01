// The Docker screens: the server's containers, Compose stacks, images, volumes and networks, and what can be done with
// them. What the PC app's Docker page asks and says comes from the same code (app/DockerHost.h, core/Docker.h).
//
// As in the Tailscale screens: what can be done with a thing is one list, actions(kind, id), shown as a sheet, and
// act(kind, id, key) does it. Stopping asks first; removing also needs Allow Deleting in the app's settings.
#pragma once

#include "PhoneConsole.h"
#include "PhoneServer.h"

#include "app/DockerHost.h"

#include <QVariantList>

class PhoneDocker : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.docker")
    Q_PROPERTY(bool ready READ ready NOTIFY changed)                 // Docker has answered
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool sample READ sample NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)          // why there is nothing to see, or nothing new
    Q_PROPERTY(QString summary READ summary NOTIFY changed)          // "4 of 5 running": it stands beside three buttons
    Q_PROPERTY(QString facts READ facts NOTIFY loadsChanged)         // "Docker 29.1.3, CPU 14%, memory 2.1 GB"
    Q_PROPERTY(bool checking READ checking NOTIFY updatesChanged)
    Q_PROPERTY(QString updates READ updates NOTIFY updatesChanged)   // what the last check for updates came to
    Q_PROPERTY(QString doingNow READ doingNow NOTIFY doingsChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY searchChanged)

    Q_PROPERTY(QVariantList containers READ containers NOTIFY containersChanged)
    Q_PROPERTY(QVariantList stacks READ stacks NOTIFY stacksChanged)
    Q_PROPERTY(QVariantList images READ images NOTIFY imagesChanged)
    Q_PROPERTY(QVariantList volumes READ volumes NOTIFY volumesChanged)
    Q_PROPERTY(QVariantList networks READ networks NOTIFY networksChanged)
    // These two change every few seconds, so they aren't in the lists: a list that changes is built anew under the finger.
    Q_PROPERTY(QVariantMap loads READ loads NOTIFY loadsChanged)     // container's id -> text, cpu, memory, share
    Q_PROPERTY(QVariantMap doings READ doings NOTIFY doingsChanged)  // id, "stack:name", "image:id" -> "Stopping web"

    Q_PROPERTY(QVariantMap container READ container NOTIFY containerChanged)   // the open one
    Q_PROPERTY(QVariantMap stack READ stack NOTIFY stackChanged)
    Q_PROPERTY(QVariantList variables READ variables NOTIFY variablesChanged)
    Q_PROPERTY(QString variablesNote READ variablesNote NOTIFY variablesChanged)

    Q_PROPERTY(QVariantList leftovers READ leftovers NOTIFY leftoversChanged)
    Q_PROPERTY(QVariantMap ticks READ ticks NOTIFY ticksChanged)
    Q_PROPERTY(QString ticked READ ticked NOTIFY ticksChanged)       // "3 items, up to 1.2 GB"; empty: none
    Q_PROPERTY(bool measuring READ measuring NOTIFY leftoversChanged)

    Q_PROPERTY(QString logTitle READ logTitle NOTIFY logChanged)     // the words of App.services: LogPage.qml shows either
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(bool logLoading READ logLoading NOTIFY logChanged)
public:
    PhoneDocker(PhoneStore& store, PhoneServer& server, PhoneConsole& console, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    DockerHost& host() { return m_d; }

    bool ready() const { return !m_d.host().version.isEmpty(); }
    bool loading() const { return m_d.looking(); }
    bool sample() const { return m_d.sample(); }
    QString problem() const { return m_d.problem(); }
    QString summary() const { return ready() ? m_d.host().summary().remove(QStringLiteral(" containers")) : QString(); }
    QString facts() const;
    bool checking() const { return m_d.checking(); }
    QString updates() const { return m_d.checkedForUpdates() ? m_d.updatesText() : QString(); }
    QString doingNow() const { return m_d.doingNow(); }
    QString search() const { return m_search; }
    void setSearch(const QString& text);
    QVariantList containers() const { return m_containers; }
    QVariantList stacks() const { return m_stacks; }
    QVariantList images() const { return m_images; }
    QVariantList volumes() const { return m_volumes; }
    QVariantList networks() const { return m_networks; }
    QVariantMap loads() const { return m_loads; }
    QVariantMap doings() const;
    QVariantMap container() const { return m_container; }
    QVariantMap stack() const { return m_stack; }
    QVariantList variables() const { return m_variables; }
    QString variablesNote() const { return m_variablesNote; }
    QVariantList leftovers() const { return m_leftovers; }
    QVariantMap ticks() const { return m_ticks; }
    QString ticked() const;
    bool measuring() const { return m_d.measuring(); }
    QString logTitle() const { return m_logTitle; }
    QString log() const { return m_log; }
    bool logLoading() const { return m_logLoading; }

    Q_INVOKABLE void look();                                         // a Docker screen is there: connects, asks again
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void tick();                                         // every 5 seconds while one of them shows
    void rest() { m_d.rest(); }                                      // the app went to the back
    Q_INVOKABLE void openContainer(const QString& id);
    Q_INVOKABLE void openStack(const QString& name);
    Q_INVOKABLE void readVariables();
    Q_INVOKABLE void copy(const QString& text);

    // [{key, text, icon, info, note, off, danger, checked}]; info: why it can't be done when it's off
    Q_INVOKABLE QVariantList actions(const QString& kind, const QString& id) const;
    Q_INVOKABLE void act(const QString& kind, const QString& id, const QString& key);

    Q_INVOKABLE void prepareClean();                                 // the Clean Up screen opens
    Q_INVOKABLE void setTick(const QString& key, bool on);
    Q_INVOKABLE void clean();                                        // what's ticked, after a question

    Q_INVOKABLE void refreshLog();
    Q_INVOKABLE void copyLog();

    // For the Overview screen, which knows a container by its name only
    void startByName(const QString& name, std::function<void(bool under_way)> then);   // after a question; then(false): it is over, whatever came of it
    void showLogOf(const QString& name);

    // A compose file in the editor
    Q_INVOKABLE bool knows(const QString& path) const;               // may Docker be asked about this file?
    Q_INVOKABLE void check(const QString& path, const QString& text);
    bool apply(const QString& path);                                 // starts the stack of this file; false: there is none

    void showSample();                                               // a made-up server, for pictures

signals:
    void changed();
    void loadsChanged();
    void updatesChanged();
    void doingsChanged();
    void searchChanged();
    void containersChanged();
    void stacksChanged();
    void imagesChanged();
    void volumesChanged();
    void networksChanged();
    void containerChanged();
    void stackChanged();
    void variablesChanged();
    void leftoversChanged();
    void ticksChanged();
    void logChanged();
    void sheetWanted(const QString& title, const QString& info, const QString& kind, const QString& id);   // actions() of these next
    void pageWanted(const QString& page);
    void fileWanted(const QString& path);                            // into the editor
    void webWanted(const QString& address);
    void cleaned();                                                  // Clean Up was started
    void said(const QString& text);

private:
    void connectToServer();
    void whenKnown(std::function<void()> then);                      // once Docker has said what is there
    void fill();
    void fillLists();
    void fillLoads();
    void fillOpen();
    void fillLeftovers();
    bool found(const QStringList& in) const;                         // by what's searched for
    QString whyNotRemoving() const;
    DockerHost::Done told(const QString& good);
    void sure(const core::ts::Ask& ask, std::function<void()> yes, bool gone = false);
    void type(const QString& title, const QString& text, const QString& typed, const QString& yes, std::function<QString(const QString&)> problem, std::function<void(const QString&)> then);
    void openLog(const QString& title, std::function<QString()> command);
    void run(const core::docker::Container& c, core::docker::Do what);
    void run(const core::docker::Stack& s, core::docker::StackDo what);
    void actContainer(const core::docker::Container& c, const QString& key);
    void actStack(const core::docker::Stack& s, const QString& key);
    void actPage(const QString& key);
    void newStack();
    const core::docker::Stack* stackOf(const QString& path) const;

    PhoneStore& m_store;
    PhoneServer& m_server;
    PhoneConsole& m_console;
    std::function<void(const Question&, Answer)> m_ask;
    DockerHost m_d;
    bool m_wanted = false, m_set = false;                            // a Docker screen was opened; the server is given to m_d
    int m_ticks5 = 0;
    QString m_search;
    QVariantList m_containers, m_stacks, m_images, m_volumes, m_networks, m_variables, m_leftovers;
    QVariantMap m_loads, m_container, m_stack, m_ticks;
    QString m_open, m_openStack;                                     // the open container's id, the open stack's name
    QString m_variablesNote;
    QString m_logTitle, m_log;
    std::function<QString()> m_logCommand;
    bool m_logLoading = false;
    int m_logRound = 0;
};
