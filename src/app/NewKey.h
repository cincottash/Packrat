// A server shows another key than the known one: what that means, both fingerprints, and the way back first.
// (The phone app asks the same: src/mobile/qml/NewKeyPage.qml.)
#pragma once

#include "core/Ssh.h"

#include <QDialog>
#include <QString>

class NewKeyDialog : public QDialog {
public:
    NewKeyDialog(const core::SshProfile& p, const core::SshRoute& route, const QString& before, const QString& now, QWidget* parent = nullptr);
};

// True: p carries the yes to this very key at this address, for the next try (SshProfile::newKey). It is only kept once the
// server has let them in with it. False: nothing has changed, and nothing was sent to the server.
bool askNewKey(QWidget* parent, core::SshProfile* p, const core::SshRoute& route, const QString& before, const QString& now);
