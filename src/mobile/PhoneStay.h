// Staying connected while another app is in front (Settings): when there's something to keep, and what Android's
// notification says about it. The service itself: StayConnected.java. The user is asked once, after the first connection.
#pragma once

#include "AndroidSystem.h"
#include "PhoneConsole.h"
#include "PhoneFiles.h"

#include <QTimer>

class PhoneStay : public QObject {
    Q_OBJECT
public:
    PhoneStay(PhoneStore& store, PhoneServer& server, PhoneFiles& files, PhoneConsole& console, std::function<void(const Question&, Answer)> ask,
              QObject* parent = nullptr);

    bool on() const { return android_system::canStay() && m_store.on(QStringLiteral("stay_connected"), false); }
    void setOn(bool on);
    void askToNotify();

private:
    void firstTime();
    void tell();

    PhoneStore& m_store;
    PhoneServer& m_server;
    PhoneFiles& m_files;
    PhoneConsole& m_console;
    std::function<void(const Question&, Answer)> m_ask;
    QTimer m_soon;                                             // a transfer's progress: no more than once a second
    QString m_done;                                            // how the last transfer ended, until something else begins
};
