#include "ServerDialog.h"

#include "core/Format.h"
#include "FileDialogs.h"
#include "FilesChrome.h"
#include "Net.h"
#include "MediaFoldersBox.h"
#include "MenuHelp.h"
#include "NewKey.h"
#include "PathField.h"
#include "ReadOnly.h"
#include "FileIcons.h"
#include "VpnParts.h"
#include "core/SshKeys.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStyle>
#include <QSysInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

ServerDialog::ServerDialog(const core::SshProfile& p, const QStringList& existingNames, QWidget* parent)
    : QDialog(parent), m_names(existingNames)
{
    setWindowTitle(p.name.isEmpty() ? QStringLiteral("Add a Server") : QStringLiteral("Server Settings"));
    auto* v = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    form->setHorizontalSpacing(14);
    m_name = new QLineEdit(p.name);
    m_name->setPlaceholderText(QStringLiteral("Media Server"));
    m_host = new QLineEdit(p.host);
    m_host->setPlaceholderText(QStringLiteral("192.168.1.20 or media.example.org"));
    m_host->setToolTip(QStringLiteral("The server's address on the home network (its IP or its name), or a public name."));
    m_tailscale = new QLineEdit(p.tailscaleHost);
    m_tailscale->setPlaceholderText(QStringLiteral("Optional: 100.101.102.103"));
    m_tailscale->setToolTip(QStringLiteral("The same server in Tailscale's network, for when you aren't at home: its 100.x address or its "
                                           "Tailscale name. The Network page's Use for Server fills it in."));
    m_through = new QComboBox;
    m_through->addItem(QStringLiteral("Automatic: Home First, Then Tailscale"), QStringLiteral("auto"));
    m_through->addItem(QStringLiteral("Home Address Only"), QStringLiteral("address"));
    m_through->addItem(QStringLiteral("Tailscale Only"), QStringLiteral("tailscale"));
    m_through->setCurrentIndex(qMax(0, m_through->findData(p.through)));
    m_through->setToolTip(QStringLiteral("Automatic uses whichever address answers, the home one first. Another machine that happens to "
                                         "have the home address (in someone else's network) is noticed by its key and left alone."));
    auto throughNow = [this] {   // one address: nothing to choose
        const bool both = !m_host->text().trimmed().isEmpty() && !m_tailscale->text().trimmed().isEmpty();
        m_through->setEnabled(both);
    };
    connect(m_host, &QLineEdit::textChanged, this, throughNow);
    connect(m_tailscale, &QLineEdit::textChanged, this, throughNow);
    throughNow();
    m_port = new QLineEdit(QString::number(p.port));
    m_port->setPlaceholderText(QStringLiteral("22"));
    m_port->setToolTip(QStringLiteral("Where the server listens for SSH: 22 unless it was changed there."));
    m_user = new QLineEdit(p.user);
    m_user->setPlaceholderText(QStringLiteral("User Name on the Server"));
    m_auth = new QComboBox;
    m_auth->addItem(QStringLiteral("SSH Key"), QStringLiteral("key"));
    m_auth->addItem(QStringLiteral("Password"), QStringLiteral("password"));
    m_auth->addItem(QStringLiteral("SSH Agent (Pageant, OpenSSH Agent)"), QStringLiteral("agent"));
    m_auth->setCurrentIndex(qMax(0, m_auth->findData(p.auth)));
    m_key = new PathField(QDir::toNativeSeparators(p.keyFile));
    m_key->setPlaceholderText(QDir::toNativeSeparators(core::SshSession::defaultKeyFile().isEmpty() ? QStringLiteral("Choose the Key File")
                                                                                                    : core::SshSession::defaultKeyFile()));
    m_browse = new QPushButton(QStringLiteral("Choose…"));
    auto* keyRow = new QWidget;
    auto* kr = new QHBoxLayout(keyRow);
    kr->setContentsMargins(0, 0, 0, 0);
    kr->addWidget(m_key, 1);
    kr->addWidget(m_browse);
    m_wslKey = p.wslKey;
    m_keyNote = new ElideLabel(Qt::ElideMiddle);   // one line whatever it says: the window doesn't move while a path is typed
    m_keyNote->setObjectName(QStringLiteral("muted"));
    m_keyNote->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_setUpKey = new QPushButton(QStringLiteral("Set Up Key Sign-In…"));
    m_setUpKey->setToolTip(QStringLiteral("Signs in once with the password and adds this PC's key to the server, so no password is "
                                          "needed from then on. Makes the key (%1) if there's none; an existing key is used, never "
                                          "replaced. Also copies it into WSL for Transfer's rsync.")
                               .arg(core::fmt::breakable(QDir::toNativeSeparators(core::sshkeys::defaultKeyPath()))));
    // The button and the note on rows of their own: a wrapped note beside the button was cut off at the bottom.
    auto* setupRow = new QWidget;
    auto* sr = new QHBoxLayout(setupRow);
    sr->setContentsMargins(0, 0, 0, 0);
    sr->addWidget(m_setUpKey);
    sr->addStretch();
    m_secret = new QLineEdit;
    m_secret->setEchoMode(QLineEdit::Password);
    m_secretLabel = new QLabel;
    QList<core::MediaFolder> media = p.media();
    if (media.size() == 1 && media.first().holds.isEmpty()) media.first().holds = core::mediafolders::guessHolds(media.first().path);   // (from before there were several)
    m_media = new MediaFoldersBox(media);
    m_media->server = [this] { return profile(); };
    m_media->secret = [this] { return m_secret->isEnabled() ? m_secret->text() : QString(); };
    m_media->set = [this](const core::SshProfile& now) {   // a key was set up while it connected
        m_auth->setCurrentIndex(m_auth->findData(now.auth));
        m_key->setText(QDir::toNativeSeparators(now.keyFile));
        m_wslKey = now.wslKey;
    };
    connect(m_media, &MediaFoldersBox::changed, this, [this] { m_error->hide(); });
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setVerticalSpacing(8);
    const auto label = [](const QString& text) {   // in line with the text of a field, also when a line comes in under it
        auto* l = new QLabel(text);
        l->setFixedHeight(QLineEdit().sizeHint().height());
        l->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        return l;
    };
    form->addRow(label(QStringLiteral("Name")), withError(m_name, m_name));
    form->addRow(label(QStringLiteral("Address")), withError(m_host, m_host));
    form->addRow(label(QStringLiteral("Tailscale Address")), withError(m_tailscale, m_tailscale));
    form->addRow(label(QStringLiteral("Connect Through")), m_through);
    form->addRow(label(QStringLiteral("Port")), withError(m_port, m_port));
    form->addRow(label(QStringLiteral("User")), withError(m_user, m_user));
    form->addRow(label(QStringLiteral("Sign In With")), m_auth);
    form->addRow(label(QStringLiteral("Key File")), withError(keyRow, m_key));
    form->addRow(QString(), m_keyNote);
    form->addRow(QString(), setupRow);
    m_secretLabel->setFixedHeight(QLineEdit().sizeHint().height());
    form->addRow(m_secretLabel, m_secret);
    // The server at the left, its media folders at the right: one below the other they'd be taller than many a screen.
    auto* both = new QHBoxLayout;
    both->setSpacing(24);
    auto* left = new QVBoxLayout;
    left->addLayout(form);
    left->addStretch();
    both->addLayout(left, 10);
    both->addWidget(m_media, 9);
    v->addLayout(both, 1);
    m_error = new QLabel;
    m_error->setProperty("tone", QStringLiteral("err"));
    m_error->setWordWrap(true);
    m_error->hide();
    v->addWidget(m_error);
    m_lock = new QFrame;
    m_lock->setObjectName(QStringLiteral("lockStrip"));
    auto* lr = new QHBoxLayout(m_lock);
    lr->setContentsMargins(14, 10, 14, 10);
    lr->setSpacing(12);
    m_padlock = new QLabel;
    m_padlock->setFixedWidth(18);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    auto* title = new QLabel(QStringLiteral("Read Only"));
    title->setObjectName(QStringLiteral("value"));
    auto* about = new QLabel(QStringLiteral("Packrat can look at this server and copy from it, but can't change or delete anything on it."));
    about->setWordWrap(true);
    words->addWidget(title);
    words->addWidget(about);
    m_readOnly = new vpnparts::Switch;
    m_readOnly->setAccessibleName(QStringLiteral("Read Only"));
    m_readOnly->setChecked(p.readOnly);
    lr->addWidget(m_padlock);
    lr->addLayout(words, 1);
    lr->addWidget(m_readOnly);
    v->addSpacing(4);
    v->addWidget(m_lock);
    if (p.readOnly) m_lockName = p.name;
    else menus::setAvailable(m_readOnly, ReadOnly::all().whyNotOn(p.name).isEmpty(), ReadOnly::all().whyNotOn(p.name));
    connect(m_readOnly, &QAbstractButton::clicked, this, &ServerDialog::lockMoved);
#ifdef Q_OS_WIN
    auto* note = new QLabel(QStringLiteral("Passwords stay in %1, never in a file.").arg(secrets::where()));
#else
    auto* note = new QLabel(QStringLiteral("Passwords stay in %1.").arg(secrets::where()));
#endif
    note->setObjectName(QStringLiteral("muted"));
    note->setWordWrap(true);
    v->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_auth, &QComboBox::currentIndexChanged, this, &ServerDialog::updateAuth);
    connect(m_secret, &QLineEdit::textEdited, this, [this] { m_typed = true; });
    connect(m_browse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Choose the SSH Key"), QDir::home().filePath(QStringLiteral(".ssh")),
                                                       QString(), nullptr, filedialogs::options());
        if (!f.isEmpty()) m_key->setText(QDir::toNativeSeparators(f));
    });
    connect(m_key, &QLineEdit::textChanged, this, &ServerDialog::updateKeyNote);
    connect(m_setUpKey, &QPushButton::clicked, this, &ServerDialog::setUpKey);
    if (!p.name.isEmpty() && !secrets::load(serverSecretName(p)).isEmpty()) m_secret->setPlaceholderText(QStringLiteral("Saved: Type to Change"));
    updateAuth();
    showLock();
    resize(qMax(900, sizeHint().width()), sizeHint().height());
}

void ServerDialog::showEvent(QShowEvent* e)
{
    QDialog::showEvent(e);
    // A page is connected there now: then it is looked at too. Otherwise only when it is asked for.
    if (!e->spontaneous() && SshConnection::isAnyOpen(profile())) QTimer::singleShot(0, m_media, [this] { m_media->look(false); });
}

void ServerDialog::lockMoved(bool on)
{
    // Asked where it is done, once; it is off when the window's OK is pressed.
    if (!on && !m_lockName.isEmpty() && !m_readOnly->property("asked").toBool()) {
        if (!ReadOnly::mayTurnOff(this, m_lockName)) m_readOnly->setChecked(true);
        else m_readOnly->setProperty("asked", true);
    }
    showLock();
}

void ServerDialog::showLock()
{
    const bool on = m_readOnly->isChecked();
    m_lock->setStyleSheet(QStringLiteral("QFrame#lockStrip { background: %1; border: 1px solid %2; border-radius: 8px; }")
                              .arg(on ? ReadOnly::ground().name() : QStringLiteral("transparent"), (on ? ReadOnly::edge() : palette().color(QPalette::Mid)).name()));
    m_padlock->setPixmap(icons::pixmap(QStringLiteral("lock"), on ? ReadOnly::color() : palette().color(QPalette::PlaceholderText), 18, devicePixelRatioF()));
    if (m_setupRunning) return;
    menus::setAvailable(m_setUpKey, !on && ReadOnly::why(m_lockName).isEmpty(),
                        on ? QStringLiteral("It adds a key on the server, and Read Only allows no change there.") : QStringLiteral("Read Only is on until OK is pressed. Then the key can be added."));
}

QWidget* ServerDialog::withError(QWidget* row, QLineEdit* field)
{
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    v->addWidget(row);
    auto* line = new QLabel;
    line->setProperty("tone", QStringLiteral("err"));
    line->setWordWrap(true);
    line->hide();
    v->addWidget(line);
    m_errors.insert(field, line);
    connect(field, &QLineEdit::textEdited, this, &ServerDialog::allRight);
    return box;
}

void ServerDialog::allRight()
{
    m_error->hide();
    for (auto it = m_errors.cbegin(); it != m_errors.cend(); ++it) {
        it.value()->hide();
        if (!it.key()->property("bad").toBool()) continue;
        it.key()->setProperty("bad", false);
        it.key()->style()->unpolish(it.key());
        it.key()->style()->polish(it.key());
    }
}

void ServerDialog::refuse(QLineEdit* field, const QString& why)
{
    allRight();
    if (QLabel* line = m_errors.value(field)) {
        line->setText(why);
        line->show();
    }
    field->setProperty("bad", true);
    field->style()->unpolish(field);
    field->style()->polish(field);
    field->setFocus();
    field->selectAll();
}

void ServerDialog::showField(fixes::At field)
{
    using fixes::At;
    const bool key = m_auth->currentData().toString() == QLatin1String("key");
    QWidget* w = nullptr;
    switch (field) {
    case At::ServerAddress: w = m_host->text().trimmed().isEmpty() && !m_tailscale->text().trimmed().isEmpty() ? m_tailscale : m_host; break;
    case At::ServerPort: w = m_port; break;
    case At::ServerUser: w = m_user; break;
    case At::ServerSecret: w = m_secret->isEnabled() ? static_cast<QWidget*>(m_secret) : m_auth; break;
    case At::ServerKey: w = key ? static_cast<QWidget*>(m_key) : m_auth; break;
    case At::ServerMediaFolder: w = m_media->addButton(); break;
    case At::ServerReadOnly: w = m_readOnly; break;
    default: return;
    }
    fixes::focus(w);
}

bool ServerDialog::leadTo(const fixes::Place& p)
{
    if (!fixes::isServers(p.at)) return false;
    showField(p.at);
    return true;
}

void ServerDialog::updateAuth()
{
    allRight();
    const QString a = m_auth->currentData().toString();
    m_key->setEnabled(a == QLatin1String("key"));
    m_browse->setEnabled(a == QLatin1String("key"));
    m_secret->setEnabled(a != QLatin1String("agent"));
    m_secretLabel->setText(a == QLatin1String("password") ? QStringLiteral("Password") : QStringLiteral("Key Passphrase"));
    if (m_secret->placeholderText().isEmpty() || !m_secret->placeholderText().startsWith(QLatin1String("Saved")))
        m_secret->setPlaceholderText(a == QLatin1String("password") ? QStringLiteral("Asked When Connecting if Empty")
                                                                    : QStringLiteral("Only if the Key Has One"));
    updateKeyNote();
}

void ServerDialog::updateKeyNote()
{
    if (m_setupRunning) return;   // the setup's own progress is shown
    const QString typed = QDir::fromNativeSeparators(m_key->text().trimmed());
    const QString key = typed.isEmpty() ? core::SshSession::defaultKeyFile() : typed;
    if (m_auth->currentData().toString() != QLatin1String("key"))
        m_keyNote->setText(QStringLiteral("With a key, no password is needed."));
    else if (key.isEmpty() || !QFileInfo::exists(key))
        m_keyNote->setText(typed.isEmpty() ? QStringLiteral("No key on this PC yet: Set Up Key Sign-In makes one.") : QStringLiteral("There is no such file yet."));
    else   // (a file that was chosen stands in the field already)
        m_keyNote->setText(typed.isEmpty() ? QStringLiteral("Signs in with %1.").arg(QDir::toNativeSeparators(key)) : QStringLiteral("Signs in with this key."));
}

void ServerDialog::setUpKey()
{
    core::SshProfile p = profile();
    if (p.address().isEmpty()) return refuse(m_host, QStringLiteral("Type the server's address first."));
    if (p.user.isEmpty()) return refuse(m_user, QStringLiteral("Type the user name first."));
    allRight();
    const QString keyPath = keySetupPath(QDir::fromNativeSeparators(m_key->text().trimmed()));
    const QString password = askKeySetupPassword(this, p, keyPath, QString());
    if (password.isEmpty()) return;
    m_setUpKey->setEnabled(false);
    m_setupRunning = true;
    m_keyNote->setText(QStringLiteral("Signing in to %1 and adding the key…").arg(p.address()));
    QPointer<ServerDialog> self(this);
    setUpKeySignIn(this, p, password, keyPath, p.auth == QLatin1String("key") ? m_secret->text() : QString(), [self](KeySetup r) {
        if (!self) return;
        ServerDialog* d = self;
        d->m_setupRunning = false;
        d->showLock();
        if (!r.ok) {
            d->updateKeyNote();
            d->m_error->setText(r.error);
            d->m_error->show();
            d->showField(fixes::find(r.error).at);
            return;
        }
        d->m_auth->setCurrentIndex(d->m_auth->findData(QStringLiteral("key")));
        d->m_key->setText(QDir::toNativeSeparators(r.keyPath));
        if (r.wsl) d->m_wslKey = true;
        d->m_keyNote->setText(keySetupNote(r));
    });
}

QString keySetupPath(const QString& typed)
{
    if (!typed.isEmpty()) return typed;
    const QString existing = core::SshSession::defaultKeyFile();
    return existing.isEmpty() ? core::sshkeys::defaultKeyPath() : existing;
}

QString askKeySetupPassword(QWidget* parent, const core::SshProfile& p, const QString& keyPath, const QString& why)
{
    asks::Secret s;
    s.title = QStringLiteral("Set Up Key Sign-In");
    s.label = QStringLiteral("Password of %1 on %2").arg(p.user, p.address());
    s.about = QStringLiteral("%5%1 is added to %2 on %3, so no password is needed from then on.%4 The password is used this once and isn't kept.")
                  .arg(QFileInfo::exists(keyPath) ? QStringLiteral("This PC's key (%1)").arg(QDir::toNativeSeparators(keyPath))
                                                  : QStringLiteral("A new key for this PC (%1)").arg(QDir::toNativeSeparators(keyPath)),
                       p.user, p.address(),
                       QStandardPaths::findExecutable(QStringLiteral("wsl.exe")).isEmpty() ? QString() : QStringLiteral(" A copy goes into WSL too, for Transfer's rsync."),
                       why.isEmpty() ? QString() : why + QLatin1Char(' '));
    s.once = true;
    s.yes = QStringLiteral("Set Up");
    const auto t = asks::secret(parent, s);
    return t ? t->text : QString();
}

QString keySetupNote(const KeySetup& r)
{
    QString note = QStringLiteral("Key sign-in works: %1%2. No password is needed or kept.")
                       .arg(QDir::toNativeSeparators(r.keyPath), r.made ? QStringLiteral(" (made now)") : QString());
    if (r.wsl) note += QStringLiteral(" WSL has a copy for rsync.");
    else if (!r.wslNote.isEmpty()) note += QStringLiteral(" The copy for WSL failed: %1").arg(r.wslNote);
    return note;
}

void setUpKeySignIn(QWidget* parent, const core::SshProfile& p, const QString& password, const QString& keyPath,
                    const QString& passphrase, std::function<void(KeySetup)> done, bool accept)
{
    struct Result {
        bool ok = false;
        QString error;
        core::SshSession::HostKey hostKey = core::SshSession::HostKey::Known;
        QString fingerprint, keyBefore;
        core::SshRoute route;
        bool made = false;
        bool wsl = false;
        QString wslNote;
    };
    auto* conn = new SshConnection(parent);
    core::SshProfile withPassword = p;
    withPassword.auth = QStringLiteral("password");
    const bool wslThere = !QStandardPaths::findExecutable(QStringLiteral("wsl.exe")).isEmpty();
    const QString comment = QStringLiteral(APP_NAME " on %1").arg(QSysInfo::machineHostName());
    const QString kh = knownHostsFile();
    QPointer<QWidget> w(parent);
    conn->run<Result>([withPassword, password, keyPath, accept, passphrase, wslThere, comment, kh](core::SshSession& s) {
        Result r;
        if (!s.connect(withPassword, password, kh, accept, &r.error, &r.hostKey, &r.fingerprint)) {
            r.keyBefore = s.keyBefore();
            r.route = s.route();
            return r;
        }
        if (!core::sshkeys::makeKey(keyPath, comment, &r.error, &r.made)) {
            s.disconnect();
            return r;
        }
        const QString pub = core::sshkeys::publicKeyLine(keyPath, &r.error);
        if (pub.isEmpty()) {
            s.disconnect();
            return r;
        }
        QByteArray out, err;
        int code = -1;
        QString execError;
        if (!s.exec(core::sshkeys::installCommand(pub), &out, &err, &code, &execError) || code != 0) {
            const QString why = QString::fromUtf8(err).trimmed();
            r.error = QStringLiteral("The key couldn't be added on the server: %1").arg(!why.isEmpty() ? why : !execError.isEmpty() ? execError
                                                                                                                                 : QStringLiteral("exit code %1").arg(code));
            s.disconnect();
            return r;
        }
        s.disconnect();
        // Checked: signing in with the key alone.
        core::SshProfile withKey = withPassword;
        withKey.auth = QStringLiteral("key");
        withKey.keyFile = keyPath;
        QString keyError;
        if (!s.connect(withKey, r.made ? QString() : passphrase, kh, false, &keyError)) {   // a key made now has no passphrase
            r.error = QStringLiteral("The key was added, but signing in with it didn't work: %1").arg(keyError);
            return r;
        }
        s.disconnect();
        r.ok = true;
        if (wslThere) {
            QFile f(keyPath);
            QProcess wsl;
            if (f.open(QIODevice::ReadOnly)) {
                const QByteArray bytes = core::sshkeys::wslKeyBytes(f.readAll());
                wsl.start(QStringLiteral("wsl.exe"), core::sshkeys::wslCopyArgs());
                if (wsl.waitForStarted(15000)) {
                    wsl.write(bytes);
                    wsl.closeWriteChannel();
                    wsl.waitForFinished(90000);   // WSL may have to start first
                }
                r.wsl = wsl.state() == QProcess::NotRunning && wsl.exitStatus() == QProcess::NormalExit && wsl.exitCode() == 0;
                if (!r.wsl) {
                    if (wsl.state() != QProcess::NotRunning) wsl.kill();
                    r.wslNote = QString::fromLocal8Bit(wsl.readAllStandardError()).remove(QChar(0)).trimmed();
                }
            }
        }
        return r;
    }, [conn, w, p, password, keyPath, passphrase, done, accept](Result r) {
        conn->deleteLater();
        if (!r.ok && r.hostKey == core::SshSession::HostKey::Unknown && w) {
            if (askTrust(w, p, r.fingerprint)) {
                setUpKeySignIn(w, p, password, keyPath, passphrase, done, true);
                return;
            }
            r.error = QStringLiteral("Not set up: the server's key wasn't trusted.");
        }
        core::SshProfile anew = p;
        if (!r.ok && r.hostKey == core::SshSession::HostKey::Changed && w && askNewKey(w, &anew, r.route, r.keyBefore, r.fingerprint)) {
            if (w) setUpKeySignIn(w, anew, password, keyPath, passphrase, done, accept);
            return;
        }
        KeySetup k;
        k.ok = r.ok;
        k.error = r.error;
        k.keyPath = keyPath;
        k.made = r.made;
        k.wsl = r.wsl;
        k.wslNote = r.wslNote;
        if (done) done(k);
    });
}

core::SshProfile ServerDialog::profile() const
{
    core::SshProfile p;
    p.name = m_name->text().trimmed();
    p.host = m_host->text().trimmed();
    p.tailscaleHost = m_tailscale->text().trimmed();
    p.through = m_through->currentData().toString();
    p.port = m_port->text().trimmed().isEmpty() ? 22 : m_port->text().trimmed().toInt();
    p.user = m_user->text().trimmed();
    p.auth = m_auth->currentData().toString();
    p.keyFile = QDir::fromNativeSeparators(m_key->text().trimmed());
    p.setMedia(m_media->folders());
    p.wslKey = m_wslKey;
    p.readOnly = m_readOnly->isChecked();
    p.takeApart();
    return p;
}

bool askTrust(QWidget* parent, const core::SshProfile& p, const QString& fingerprint)
{
    QMessageBox box(QMessageBox::Question, QStringLiteral("Trust This Server?"),
                    QStringLiteral("First connection to %1 (%2).").arg(p.name.isEmpty() ? p.address() : p.name, p.address()), QMessageBox::NoButton, parent);
    box.setInformativeText(QStringLiteral("Its key:\n%1\n\nTrust it from now on? If the key ever changes, the app warns and won't connect.").arg(fingerprint));
    QPushButton* yes = box.addButton(QStringLiteral("Trust and Connect"), QMessageBox::AcceptRole);
    box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.exec();
    return box.clickedButton() == yes;
}

std::optional<asks::Typed> askSecret(QWidget* parent, const core::SshProfile& p, const QString& tried, bool typed, bool keep)
{
    const bool password = p.auth == QLatin1String("password");
    asks::Secret s;
    s.title = QStringLiteral("Sign In to %1").arg(p.name.isEmpty() ? p.address() : p.name);
    s.label = password ? QStringLiteral("Password") : QStringLiteral("Key Passphrase");
    s.about = password ? QStringLiteral("Password of %1 on %2").arg(p.user, p.address()) : QStringLiteral("Passphrase of the SSH key");
    if (!tried.isEmpty())
        s.error = password ? QStringLiteral("The server didn't accept %1 password.").arg(typed ? QStringLiteral("that") : QStringLiteral("the kept"))
                           : QStringLiteral("%1 passphrase doesn't open the key.").arg(typed ? QStringLiteral("That") : QStringLiteral("The kept"));
    s.keep = keep;
    return asks::secret(parent, s);
}

bool secretHelps(const core::SshProfile& p, const QString& error, const QString& tried)
{
    if (p.auth == QLatin1String("password")) return error.contains(QLatin1String("password"));
    return p.auth == QLatin1String("key") && error.contains(QLatin1String("didn't accept the key")) &&
           (tried.isEmpty() || error.contains(QLatin1String("passphrase"), Qt::CaseInsensitive));
}

QString ServerDialog::secret() const { return m_secret->text(); }
bool ServerDialog::secretTyped() const { return m_typed; }

void ServerDialog::accept()
{
    const core::SshProfile p = profile();
    // The letters an address can have; more isn't checked: whether it is the right one shows when it is used.
    static const QRegularExpression address(QStringLiteral("^[\\p{L}\\p{N}._:%\\[\\]-]+$"), QRegularExpression::UseUnicodePropertiesOption);
    const auto wrong = [](const QString& a) {
        return a.contains(QLatin1String("://")) ? QStringLiteral("Only the address, without what stands before it: %1").arg(a.section(QStringLiteral("://"), 1))
               : a.contains(QLatin1Char('@'))   ? QStringLiteral("The user name has a field of its own; here only the address: %1").arg(a.section(QLatin1Char('@'), 1))
                                                : QStringLiteral("That isn't an address. It looks like 192.168.1.20 or media.example.org.");
    };
    if (p.name.isEmpty()) return refuse(m_name, QStringLiteral("Give the server a name."));
    if (m_names.contains(p.name, Qt::CaseInsensitive)) return refuse(m_name, QStringLiteral("Another server already has that name."));
    if (p.address().isEmpty()) return refuse(m_host, QStringLiteral("Type the server's address."));
    if (!p.host.isEmpty() && !address.match(p.host).hasMatch()) return refuse(m_host, wrong(p.host));
    if (!p.tailscaleHost.isEmpty() && !address.match(p.tailscaleHost).hasMatch()) return refuse(m_tailscale, wrong(p.tailscaleHost));
    bool number = true;
    const int port = m_port->text().trimmed().isEmpty() ? 22 : m_port->text().trimmed().toInt(&number);
    if (!number || port < 1 || port > 65535) return refuse(m_port, QStringLiteral("The port is a number from 1 to 65535, most often 22."));
    if (p.user.isEmpty()) return refuse(m_user, QStringLiteral("Type the user name to sign in with."));
    if (p.user.contains(QRegularExpression(QStringLiteral("[\\s@:]")))) return refuse(m_user, QStringLiteral("A user name has no blanks, no @ and no colon in it."));
    if (p.auth == QLatin1String("key") && !p.keyFile.isEmpty() && !QFileInfo(p.keyFile).isFile())
        return refuse(m_key, QStringLiteral("There is no such file on this PC. Choose the key, or leave the field empty for the usual one."));
    if (const QString no = m_media->problem(); !no.isEmpty()) {
        m_error->setText(no);
        m_error->show();
        return;
    }
    QDialog::accept();
}

QString notSignedIn() { return QStringLiteral("Not signed in."); }
QString notTrusted() { return QStringLiteral("Not connected: the server's key wasn't trusted."); }
bool wasCancelled(const QString& error) { return error == notSignedIn() || error == notTrusted(); }
bool wantsSecret(const core::SshProfile& p, const QString& error)
{
    if (error == notSignedIn()) return true;
    return p.auth == QLatin1String("password") ? secretHelps(p, error, QString()) : error.contains(QLatin1String("passphrase"), Qt::CaseInsensitive);
}

namespace {
QHash<QString, QString>& typedSecrets()
{
    static QHash<QString, QString> all;
    return all;
}
QString typedKey(const core::SshProfile& p)
{
    return QStringList{p.name, p.auth, p.user, p.host, p.tailscaleHost, QString::number(p.port), p.keyFile}.join(QChar(0x1f));
}
}  // namespace

QString serverSecret(const core::SshProfile& p)
{
    const QString typed = typedSecrets().value(typedKey(p));   // (it has worked, and later than a kept one)
    return !typed.isEmpty() ? typed : secrets::load(serverSecretName(p));
}

void serverSecretWorked(const core::SshProfile& p, const QString& secret, bool keep)
{
    if (keep) secrets::save(serverSecretName(p), secret);
    if (!secret.isEmpty()) typedSecrets().insert(typedKey(p), secret);
    emit SignIns::all().worked(p.name);
}

void forgetTypedSecret(const core::SshProfile& p) { typedSecrets().remove(typedKey(p)); }

SignIns& SignIns::all()
{
    static SignIns one;
    return one;
}

void connectQuietly(SshConnection* conn, const core::SshProfile& p, std::function<void(bool, QString)> done)
{
    const QString secret = serverSecret(p);
    if (secret.isEmpty() && p.auth == QLatin1String("password")) {
        done(false, notSignedIn());
        return;
    }
    conn->open(p, secret, knownHostsFile(), false, [conn, p, secret, done](const SshConnection::Opened& o) {
        if (!o.ok && wantsSecret(p, o.error) && serverSecret(p) != secret) {   // typed on another page meanwhile
            connectQuietly(conn, p, done);
            return;
        }
        done(o.ok, !o.ok && o.hostKey == core::SshSession::HostKey::Unknown ? notTrusted() : o.error);
    });
}

void storeServer(QList<core::SshProfile>& servers, const core::SshProfile& p)
{
    for (core::SshProfile& s : servers)
        if (s.name == p.name) {
            s = p;
            return;
        }
    servers << p;
}

void connectServer(SshConnection* conn, const core::SshProfile& p, QWidget* parent, std::function<void(bool, QString)> done,
                   std::function<void(const core::SshProfile&)> updated, bool whileShown, const QString& typed)
{
    struct Try {
        // typed: the secret was typed now, not taken from the password store; keep: into the store once it has worked
        static void go(SshConnection* conn, core::SshProfile p, QWidget* parent, std::function<void(bool, QString)> done,
                       std::function<void(const core::SshProfile&)> updated, bool whileShown, QString secret, bool accept, int round, bool typed = false, bool keep = false)
        {
            QPointer<QWidget> w(parent);
            conn->open(p, secret, knownHostsFile(), accept, [conn, p, w, done, updated, whileShown, secret, accept, round, typed, keep](SshConnection::Opened o) {
                if (o.ok) {
                    if (typed) serverSecretWorked(p, secret, keep);
                    else if (round > 0) emit SignIns::all().worked(p.name);      // trusted now, or its key was set up
                    done(true, QString());
                    return;
                }
                if (!w || round > 3) {
                    done(false, o.error);
                    return;
                }
                const bool unseen = whileShown && !w->isVisible();
                if (o.hostKey == core::SshSession::HostKey::Unknown) {
                    if (unseen || !askTrust(w, p, o.fingerprint)) {
                        done(false, notTrusted());
                        return;
                    }
                    go(conn, p, w, done, updated, whileShown, secret, true, round + 1, typed, keep);
                    return;
                }
                // Another key than before: nothing was sent to it, and it is asked each time.
                if (o.hostKey == core::SshSession::HostKey::Changed) {
                    core::SshProfile anew = p;
                    if (unseen || !askNewKey(w, &anew, o.route, o.keyBefore, o.fingerprint)) {
                        done(false, o.error);
                        return;
                    }
                    go(conn, anew, w, done, updated, whileShown, secret, accept, round + 1, typed, keep);
                    return;
                }
                // Key sign-in that can't work yet: no key on this PC, or the server doesn't know the key (libssh2's
                // "Username/PublicKey combination invalid"; a wrong passphrase says something else). Set it up now,
                // with the password once, then connect with the key (2026-12-21: a new server failed with "No SSH key
                // found" and nothing to do about it).
                const bool noKey = o.error.startsWith(QLatin1String("No SSH key found"));
                const bool unknownKey = o.error.contains(QLatin1String("combination invalid"), Qt::CaseInsensitive);
                if (p.auth == QLatin1String("key") && (noKey || unknownKey) && !ReadOnly::why(p.name).isEmpty()) {
                    done(false, (noKey ? QStringLiteral("There's no SSH key on this PC") : QStringLiteral("%1 doesn't know this PC's key").arg(p.name)) +
                                    QStringLiteral(", and Read Only allows no new one on the server. Sign in with the password, or turn Read Only off in the server's settings first."));
                    return;
                }
                if (p.auth == QLatin1String("key") && (noKey || unknownKey)) {
                    const QString keyPath = keySetupPath(p.keyFile);
                    const QString password = unseen ? QString() : askKeySetupPassword(
                        w, p, keyPath,
                        noKey ? QStringLiteral("There's no SSH key on this PC yet, so key sign-in can't work. Set it up now?")
                              : QStringLiteral("%1 doesn't know this PC's key yet. Add it now?").arg(p.address()));
                    if (password.isEmpty()) {
                        done(false, notSignedIn());
                        return;
                    }
                    setUpKeySignIn(w, p, password, keyPath, secret, [conn, p, w, done, updated, whileShown, round](KeySetup r) {
                        if (!r.ok) {
                            done(false, r.error);
                            return;
                        }
                        core::SshProfile withKey = p;
                        withKey.keyFile = r.keyPath;
                        if (r.wsl) withKey.wslKey = true;
                        core::SshProfile saved = withKey;      // (a yes to a new key is for this connection only)
                        saved.newKeyAt.clear();
                        saved.newKey.clear();
                        if (updated) updated(saved);
                        go(conn, withKey, w, done, updated, whileShown, r.made ? QString() : serverSecret(p), false, round + 1);
                    });
                    return;
                }
                if (secretHelps(p, o.error, secret)) {
                    if (!secret.isEmpty()) forgetTypedSecret(p);
                    const auto t = unseen ? std::nullopt : askSecret(w, p, secret, typed, keep);
                    if (!t) {
                        done(false, notSignedIn());
                        return;
                    }
                    go(conn, p, w, done, updated, whileShown, t->text, accept, round + 1, true, t->keep);
                    return;
                }
                done(false, o.error);
            });
        }
    };
    Try::go(conn, p, parent, done, updated, whileShown, typed.isEmpty() ? serverSecret(p) : typed, false, 0, !typed.isEmpty());
}
