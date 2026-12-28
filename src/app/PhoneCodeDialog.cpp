#include "PhoneCodeDialog.h"

#include "core/QrCode.h"
#include "core/ServerCare.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QVBoxLayout>

QImage PhoneCodeDialog::picture(const QString& text, int side)
{
    const core::qr::Code c = core::qr::encode(text.toUtf8());
    if (!c.isValid()) return {};
    constexpr int border = 4;                                    // the standard's white margin, in modules
    const int modules = c.size + 2 * border, cell = qMax(1, side / modules);
    QImage img(modules * cell, modules * cell, QImage::Format_RGB32);
    for (int y = 0; y < img.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const int mx = x / cell - border, my = y / cell - border;
            const bool dark = mx >= 0 && my >= 0 && mx < c.size && my < c.size && c.at(mx, my);
            line[x] = dark ? qRgb(0, 0, 0) : qRgb(255, 255, 255);   // in every theme: cameras read black on white
        }
    }
    return img;
}

PhoneCodeDialog::PhoneCodeDialog(const core::SshProfile& p, const QString& fingerprint, QWidget* parent)
    : QDialog(parent), m_code(core::care::toPhoneCode(p, fingerprint))
{
    setWindowTitle(QStringLiteral("Add %1 to the Phone").arg(p.name));
    auto* v = new QVBoxLayout(this);
    v->setSpacing(12);
    auto text = [&](const QString& t, bool muted) {
        auto* l = new QLabel(t);
        l->setTextFormat(Qt::PlainText);
        l->setWordWrap(true);
        if (muted) l->setObjectName(QStringLiteral("muted"));
        v->addWidget(l);
        return l;
    };
    text(QStringLiteral("In the phone app: Add a Server, Scan the Code From the PC."), false);
    auto* code = new QLabel;
    code->setAlignment(Qt::AlignCenter);
    code->setAccessibleName(QStringLiteral("QR Code"));
    const qreal dpr = devicePixelRatioF();
    QImage img = picture(m_code, int(340 * dpr));
    if (img.isNull()) {
        code->setText(QStringLiteral("These settings are too long for a code: type them in on the phone."));
    } else {
        img.setDevicePixelRatio(dpr);
        code->setPixmap(QPixmap::fromImage(img));
    }
    v->addWidget(code);
    QStringList holds{QStringLiteral("The code holds the server's name, its addresses, the user name and the media folder. No password: the phone asks "
                                     "for it once, adds a key of its own to the server, and forgets it.")};
    if (p.tailscaleHost.isEmpty())
        holds << QStringLiteral("No Tailscale address is set, so the phone reaches the server at home only. The Network page's Use for Server sets one.");
    if (fingerprint.isEmpty())
        holds << QStringLiteral("Connect to the server here first, and the phone knows its key too; otherwise the phone asks whether to trust it.");
    text(holds.join(QStringLiteral("\n\n")), true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(buttons);
    setFixedWidth(440);
    adjustSize();
}
