#include "AppData.h"
#include "Asks.h"
#include "FileDialogs.h"
#include "PathField.h"
#include "core/Folders.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QVBoxLayout>

#include <utility>

namespace appdata {

namespace {

const QString kNone = QStringLiteral("<none>");
QString g_folder;
struct Next {
    QString folder;
    bool theirs = false;
};
Next g_next;
bool g_given = false;              // --data-folder: nothing is remembered

QTemporaryDir* g_temp = nullptr;   // deleted (with its contents) when the app exits

#ifndef Q_OS_WIN
QString choiceFile()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath(QStringLiteral(APP_NAME "/data_folder"));
}
#endif

// Copies the folder `from` and everything in it to `to` (which must not exist yet). False if anything failed.
bool copyTree(const QString& from, const QString& to)
{
    if (!QDir().mkpath(to)) return false;
    const QDir src(from);
    for (const QFileInfo& fi : src.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        const QString target = QDir(to).filePath(fi.fileName());
        if (fi.isDir() && !fi.isSymLink()) {
            if (!copyTree(fi.filePath(), target)) return false;
        } else if (!QFile::copy(fi.filePath(), target)) {
            return false;
        }
    }
    return true;
}

#ifdef APP_OLD_NAME   // optional, for a renamed app: see AppData.h
// The folder choice remembered under the app's old name (empty if none)
QString oldNameChoice()
{
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\" APP_ORG "\\" APP_OLD_NAME), QSettings::NativeFormat);
    return reg.value(QStringLiteral("DataFolder")).toString();
#else
    QFile f(QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
                .filePath(QStringLiteral(APP_OLD_NAME "/data_folder")));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
#endif
}

#endif   // APP_OLD_NAME

// Ask where to keep app data. Returns the folder, kNone, or empty if cancelled.
QString ask(QWidget* parent, const QString& current, bool firstRun)
{
    QDialog d(parent);
    d.setWindowTitle(firstRun ? QStringLiteral("Welcome to " APP_NAME) : QStringLiteral("App Data Folder"));
    auto* lay = new QVBoxLayout(&d);
    lay->setSpacing(12);
    auto* intro = new QLabel(QStringLiteral(
        "The place for " APP_NAME "'s own small files: settings, the channel list, the record of downloaded videos and the "
        "download tools. Videos are saved in the library folder, not here."));
    intro->setWordWrap(true);
    lay->addWidget(intro);
    auto* row = new QHBoxLayout;
    auto* path = new PathField(current.isEmpty() || current == kNone ? suggestedFolder() : current);
    auto* browse = new QPushButton(QStringLiteral("Choose…"));
    row->addWidget(path, 1);
    row->addWidget(browse);
    lay->addLayout(row);
    auto* none = new QCheckBox(QStringLiteral("Don't Keep App Data"));
    none->setChecked(current == kNone);
    auto* means = new QLabel(QStringLiteral("Everything is forgotten when " APP_NAME " closes: settings, channels, servers, and which videos were downloaded."));
    means->setObjectName(QStringLiteral("muted"));
    means->setWordWrap(true);
    means->setContentsMargins(26, 0, 0, 0);
    auto* choice = new QVBoxLayout;
    choice->setSpacing(4);
    choice->addWidget(none);
    choice->addWidget(means);
    lay->addLayout(choice);
    if (!firstRun) {
        auto* then = new QLabel(QStringLiteral(APP_NAME " starts again with the new folder. All that is in the present one is taken along, and stays there too."));
        then->setObjectName(QStringLiteral("muted"));
        then->setWordWrap(true);
        lay->addWidget(then);
        const auto say = [then](bool nothing) {
            then->setText(nothing ? QStringLiteral(APP_NAME " starts again and forgets its settings, lists and sign-ins when it closes. What is in the present folder stays there.")
                                  : QStringLiteral(APP_NAME " starts again with the new folder. All that is in the present one is taken along, and stays there too."));
        };
        QObject::connect(none, &QCheckBox::toggled, then, say);
        say(none->isChecked());
    }
    auto* wrong = new QLabel;
    wrong->setProperty("tone", QStringLiteral("err"));
    wrong->setWordWrap(true);
    wrong->hide();
    lay->addWidget(wrong);
    QObject::connect(path, &QLineEdit::textChanged, wrong, &QWidget::hide);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    const auto nameOk = [buttons, none, firstRun] {
        buttons->button(QDialogButtonBox::Ok)->setText(firstRun ? QStringLiteral("Continue") : none->isChecked() ? QStringLiteral("Don't Keep") : QStringLiteral("Use This Folder"));
    };
    nameOk();
    QObject::connect(none, &QCheckBox::toggled, &d, nameOk);
    // The folder it is in already is no change.
    const auto canOk = [buttons, none, path, firstRun, current] {
        const QString p = path->text().trimmed();
        const bool same = !firstRun && (none->isChecked() ? current == kNone : current != kNone && !p.isEmpty() && core::sameFolder(p, current));
        const bool empty = !none->isChecked() && p.isEmpty();
        QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
        ok->setEnabled(!same && !empty);
        ok->setToolTip(empty ? QStringLiteral("Choose a folder first.") : same ? QStringLiteral("That is how it is now.") : QString());
    };
    canOk();
    QObject::connect(none, &QCheckBox::toggled, &d, canOk);
    QObject::connect(path, &QLineEdit::textChanged, &d, canOk);
    lay->addWidget(buttons);
    QObject::connect(browse, &QPushButton::clicked, &d, [&] {
        const QString f = QFileDialog::getExistingDirectory(&d, QStringLiteral("Choose App Data Folder"), path->text(),
                                                            filedialogs::options(QFileDialog::ShowDirsOnly));
        if (!f.isEmpty()) path->setText(QDir::toNativeSeparators(f));
    });
    QObject::connect(none, &QCheckBox::toggled, &d, [&](bool on) { path->setEnabled(!on); browse->setEnabled(!on); });
    path->setEnabled(!none->isChecked());
    browse->setEnabled(!none->isChecked());
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
        if (none->isChecked()) { d.accept(); return; }
        const QString p = path->text().trimmed();
        QString problem = core::folderProblem(p);
        const QString there = QDir::cleanPath(QDir(p).absolutePath()) + QLatin1Char('/'), now = QDir::cleanPath(QDir(current).absolutePath()) + QLatin1Char('/');
        if (problem.isEmpty() && !firstRun && current != kNone && there.compare(now, Qt::CaseInsensitive) != 0 && there.startsWith(now, Qt::CaseInsensitive))
            problem = QStringLiteral("This folder lies inside the present one. Choose one outside of it.");
        if (!problem.isEmpty()) {
            wrong->setText(problem);
            wrong->show();
            path->setFocus();
            path->selectAll();
            return;
        }
        if (!QDir(p).exists()) {
            if (!asks::sure(&d, {QStringLiteral("Make this folder?"), QStringLiteral("%1 doesn't exist yet.").arg(p), QStringLiteral("Make Folder")})) return;
            if (!QDir().mkpath(p)) {
                QMessageBox::warning(&d, QStringLiteral("Couldn't Create Folder"), QStringLiteral("Couldn't create %1.").arg(p));
                return;
            }
        }
        d.accept();
    });
    d.resize(560, lay->totalHeightForWidth(560));          // (a wrapped text's own guess is too high)
    if (d.exec() != QDialog::Accepted) return {};
    return none->isChecked() ? kNone : QDir::cleanPath(path->text().trimmed());
}

bool useFolder(const QString& choice)
{
    if (choice == kNone) {
        delete g_temp;
        g_temp = new QTemporaryDir(QDir::temp().filePath(QStringLiteral(APP_NAME "-XXXXXX")));
        if (!g_temp->isValid()) return false;
        g_folder = g_temp->path();
        return true;
    }
    if (!QDir().mkpath(choice)) return false;
    delete g_temp;
    g_temp = nullptr;
    g_folder = choice;
    return true;
}

}  // namespace

QString suggestedFolder()
{
    // The system's folder for app data, then the app's name: %LOCALAPPDATA%\<App> on Windows, ~/.local/share/<App>
    // on Linux. (Qt's own app folder, AppLocalDataLocation, would add the publisher's name in between.)
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir::toNativeSeparators(QDir(base).filePath(QStringLiteral(APP_NAME)));
}

QString rememberedChoice()
{
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\" APP_ORG "\\" APP_NAME), QSettings::NativeFormat);
    return reg.value(QStringLiteral("DataFolder")).toString();
#else
    QFile f(choiceFile());
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
#endif
}

void rememberChoice(const QString& folder)
{
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\" APP_ORG "\\" APP_NAME), QSettings::NativeFormat);
    reg.setValue(QStringLiteral("DataFolder"), folder);
#else
    QDir().mkpath(QFileInfo(choiceFile()).path());
    QFile f(choiceFile());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(folder.toUtf8());
#endif
}

QString resolve(const QString& override, QWidget* parent)
{
    g_given = !override.isEmpty();
    if (!override.isEmpty()) return useFolder(override) ? g_folder : QString();
    QString choice = rememberedChoice();
    if (choice.isEmpty() || (choice != kNone && !QDir(choice).exists() && !QDir().mkpath(choice))) {
        choice = ask(parent, choice, true);
        if (choice.isEmpty()) return {};
        rememberChoice(choice);
    }
    return useFolder(choice) ? g_folder : QString();
}

bool isTemporary() { return g_temp != nullptr; }
QString folder() { return g_folder; }
QString settingsFile() { return QDir(g_folder).filePath(QStringLiteral("settings.json")); }

#ifdef APP_OLD_NAME   // optional, for a renamed app: see AppData.h
QString adoptOldFolder(const QString& oldFolder)
{
    const QFileInfo old(QDir::cleanPath(oldFolder));
    if (old.fileName().compare(QStringLiteral(APP_OLD_NAME), Qt::CaseInsensitive) != 0) return oldFolder;   // the user's own name
    const QString renamed = QDir(old.path()).filePath(QStringLiteral(APP_NAME));
    if (QFileInfo::exists(renamed)) return QDir::toNativeSeparators(renamed);   // taken over before (or made by hand)
    if (!old.isDir()) return QDir::toNativeSeparators(renamed);                 // nothing to copy: start there
    const QString half = renamed + QStringLiteral(".part");      // (killed in the middle of it, the next start begins anew)
    QDir(half).removeRecursively();
    if (copyTree(old.filePath(), half) && QDir().rename(half, renamed)) return QDir::toNativeSeparators(renamed);
    QDir(half).removeRecursively();      // only the half-made copy; the old folder stays in use
    return oldFolder;
}

TakenOver takeOverOldName()
{
    TakenOver t;
    if (!rememberedChoice().isEmpty()) return t;   // taken over before, or chosen under the new name
    const QString old = oldNameChoice();
    if (old.isEmpty()) return t;
    t.any = true;
    if (old == kNone) {
        rememberChoice(kNone);
        return t;
    }
    t.from = QDir::toNativeSeparators(old);
    t.to = adoptOldFolder(old);
    rememberChoice(t.to);
    return t;
}

QString describe(const TakenOver& t)
{
    if (!t.any) return {};
    if (t.to.isEmpty())
        return QStringLiteral("Settings of %1 (the app's old name) taken over: app data isn't kept.").arg(QStringLiteral(APP_OLD_NAME));
    if (QDir::cleanPath(t.to) == QDir::cleanPath(t.from))
        return QStringLiteral("Settings of %1 (the app's old name) taken over: they stay in %2.").arg(QStringLiteral(APP_OLD_NAME), t.from);
    return QStringLiteral("Settings of %1 (the app's old name) copied to %2. The old folder %3 is no longer used.")
        .arg(QStringLiteral(APP_OLD_NAME), QDir::toNativeSeparators(t.to), t.from);
}
#endif   // APP_OLD_NAME

bool change(QWidget* parent, QString* message)
{
    const QString old = g_folder;
    const bool wasTemporary = isTemporary();
    const QString choice = ask(parent, wasTemporary ? kNone : old, false);
    if (choice.isEmpty() || (wasTemporary && choice == kNone)) return false;
    if (choice == kNone) {
        if (!useFolder(choice)) {
            if (message) *message = QStringLiteral("No temporary folder could be made, so app data is kept in %1 as before.").arg(QDir::toNativeSeparators(old));
            return false;
        }
        if (!g_given) rememberChoice(choice);
        // The lists go on as they are until the app is closed.
        for (const QFileInfo& f : QDir(old).entryInfoList({QStringLiteral("*.json"), QStringLiteral("known_hosts")}, QDir::Files)) QFile::copy(f.filePath(), QDir(g_folder).filePath(f.fileName()));
        if (message) *message = QStringLiteral("App data is no longer kept when " APP_NAME " is closed. What was kept until now stays in %1.").arg(QDir::toNativeSeparators(old));
        return true;
    }
    if (!wasTemporary && QFileInfo(choice).canonicalFilePath() == QFileInfo(old).canonicalFilePath()) return false;
    bool theirs = false;
    if (QFile::exists(QDir(choice).filePath(QStringLiteral("settings.json"))) || QFile::exists(QDir(choice).filePath(QStringLiteral("channels.json")))) {
        QMessageBox box(QMessageBox::Question, QStringLiteral("App Data Folder"), QStringLiteral("This folder has settings of " APP_NAME " already."), QMessageBox::NoButton, parent);
        box.setInformativeText(QStringLiteral("Use them as they are, or take the present ones along? Those that are there are then kept in a folder beside them."));
        auto* use = box.addButton(QStringLiteral("Use Those There"), QMessageBox::AcceptRole);
        auto* along = box.addButton(QStringLiteral("Take Along"), QMessageBox::AcceptRole);
        auto* no = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
        box.setEscapeButton(no);
        box.setDefaultButton(use);
        box.exec();
        if (box.clickedButton() != use && box.clickedButton() != along) return false;
        theirs = box.clickedButton() == use;
    }
    setNext(choice, theirs);
    return true;
}

bool changing() { return !g_next.folder.isEmpty(); }
void setNext(const QString& folder, bool useTheirs) { g_next = {QDir::cleanPath(folder), useTheirs}; }
void forgetNext() { g_next = {}; }

QString takeNext()
{
    const Next next = std::exchange(g_next, {});
    if (next.folder.isEmpty()) return {};
    const QString from = g_folder;
    if (!next.theirs) {
        QList<QPair<QString, QString>> aside;      // where it was, where it is
        QStringList made;
        const QDir to(next.folder);
        QString wrong, beside;
        QDir().mkpath(next.folder);
        for (const QFileInfo& f : QDir(from).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            const QString target = to.filePath(f.fileName());
            if ((QDir::cleanPath(from) + QLatin1Char('/')).startsWith(target + QLatin1Char('/'), Qt::CaseInsensitive)) {   // (the present folder itself)
                wrong = target;
                break;
            }
            if (QFileInfo::exists(target)) {
                if (beside.isEmpty()) beside = to.filePath(QStringLiteral("before-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
                const QString there = QDir(beside).filePath(f.fileName());
                if (!QDir().mkpath(beside) || !QDir().rename(target, there)) {
                    wrong = target;
                    break;
                }
                aside << qMakePair(target, there);
            }
            made << target;
            if (f.isDir() && !f.isSymLink() ? copyTree(f.filePath(), target) : QFile::copy(f.filePath(), target)) continue;
            wrong = target;
            break;
        }
        if (!wrong.isEmpty()) {
            // Only what was copied just now goes again; what was there has its name back.
            for (const QString& p : std::as_const(made)) QFileInfo(p).isDir() ? QDir(p).removeRecursively() : QFile::remove(p);
            for (const auto& [was, is] : std::as_const(aside)) QDir().rename(is, was);
            if (!beside.isEmpty()) QDir().rmdir(beside);
            return QStringLiteral("%1 couldn't be written, so the app data folder stays as it was: %2.").arg(QDir::toNativeSeparators(wrong), QDir::toNativeSeparators(from));
        }
    }
    if (!g_given) rememberChoice(next.folder);
    g_folder = next.folder;                         // (the temporary one goes with the app)
    return {};
}

QStringList startArguments()
{
    QStringList l;
    const QStringList now = QCoreApplication::arguments().mid(1);
    for (int i = 0; i < now.size(); ++i) {
        if (now.at(i) == QLatin1String("--data-folder")) ++i;
        else if (!now.at(i).startsWith(QLatin1String("--data-folder="))) l << now.at(i);
    }
    if (g_given) l << QStringLiteral("--data-folder") << g_folder;
    return l;
}

}  // namespace appdata
