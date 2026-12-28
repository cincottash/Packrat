// Add to Phone: a server's settings as a QR code the phone app scans (Add a Server, Scan the Code From the PC). Never
// the password or a key; the fingerprint of the server's key, so the phone knows the right server at once.
#pragma once

#include "core/Ssh.h"

#include <QDialog>
#include <QImage>

class PhoneCodeDialog : public QDialog {
    Q_OBJECT
public:
    // fingerprint: of the server's key, when it's known (connected now); else the phone asks once.
    PhoneCodeDialog(const core::SshProfile& p, const QString& fingerprint, QWidget* parent = nullptr);
    QString code() const { return m_code; }
    static QImage picture(const QString& text, int side);   // black on white with its white border; null: too long

private:
    QString m_code;
};
