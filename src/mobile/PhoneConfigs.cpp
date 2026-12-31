#include "PhoneConfigs.h"

#include "core/Format.h"
#include "core/ServerCare.h"

#include <QLocale>

namespace config = core::config;
namespace care = core::care;

PhoneConfigs::PhoneConfigs(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_ask(std::move(ask))
{
    connect(&store, &PhoneStore::configsChanged, this, &PhoneConfigs::listChanged);
    connect(&store, &PhoneStore::serversChanged, this, &PhoneConfigs::fileChanged);   // Read Only may have been switched
    connect(&store, &PhoneStore::currentChanged, this, [this] {
        ++m_round;
        m_all.clear();
        m_loading = m_looked = false;
        emit listChanged();
    });
}

QVariantMap PhoneConfigs::row(const config::ConfigFile& f, bool known) const
{
    QStringList info{f.folder()};
    if (known) {
        info << core::fmt::size(f.size);
        if (f.modified.isValid()) info << core::fmt::when(f.modified);
        if (!f.writable) info << QStringLiteral("read only");
    } else if (m_looked) {
        info << QStringLiteral("not there now");
    }
    return {{QStringLiteral("path"), f.path}, {QStringLiteral("name"), f.name()}, {QStringLiteral("info"), info.join(QStringLiteral(", "))}};
}

QVariantList PhoneConfigs::pinned() const
{
    QVariantList l;
    for (const QString& p : m_store.pinnedConfigs(m_store.current())) {
        config::ConfigFile f;
        f.path = p;
        bool known = false;
        for (const config::ConfigFile& a : m_all)
            if (a.path == p) {
                f = a;
                known = true;
            }
        l << row(f, known);
    }
    return l;
}

QVariantList PhoneConfigs::found() const
{
    QVariantList l;
    const QStringList pins = m_store.pinnedConfigs(m_store.current());
    for (const config::ConfigFile& f : m_all)
        if (!pins.contains(f.path)) l << row(f, true);
    return l;
}

void PhoneConfigs::look()
{
    if (!m_server.isOn() || m_loading) return;
    m_loading = true;
    emit listChanged();
    const QStringList pins = m_store.pinnedConfigs(m_store.current());
    const int round = ++m_round;
    m_server.run<QByteArray>([pins](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(config::findCommand(pins), &out, nullptr, nullptr, &e);
        return out;
    }, [this, round](QByteArray out) {
        if (round != m_round) return;
        m_loading = false;
        m_looked = true;
        m_all = config::parseFound(QString::fromUtf8(out));
        emit listChanged();
    });
}

void PhoneConfigs::togglePin(const QString& path)
{
    if (path.isEmpty()) return;
    QStringList pins = m_store.pinnedConfigs(m_store.current());
    if (!pins.removeOne(path)) pins << path;
    m_store.setPinnedConfigs(m_store.current(), pins);
}

void PhoneConfigs::addFile() { askPath(QStringLiteral("/"), QString()); }

void PhoneConfigs::askPath(const QString& typed, const QString& trouble)
{
    m_ask(Question{QStringLiteral("Add a File"), QStringLiteral("The file's full path on the server. (Files can also be pinned from the editor.)"),
                   QStringLiteral("text"), typed, {QStringLiteral("Add"), QStringLiteral("Cancel")}, false,
                   [](const QString& now) {
                       const QString path = now.trimmed();
                       return path.startsWith(QLatin1Char('/')) && !path.endsWith(QLatin1Char('/')) ? QString()
                                                                                                    : QStringLiteral("Type the file's full path, starting with a slash.");
                   }, trouble},
          [this](int button, const QString& now) {
              const QString path = now.trimmed();
              if (button != 0) return;
              m_server.run<QString>([path](core::SshSession& s) {
                  QString error;
                  core::RemoteEntry e;
                  if (!s.stat(path, &e, &error)) return error;
                  return e.isDir ? QStringLiteral("That's a folder.") : QString();
              }, [this, path](QString error) {
                  if (!error.isEmpty()) return askPath(path, error);
                  if (!m_store.pinnedConfigs(m_store.current()).contains(path)) togglePin(path);
                  look();
              });
          });
}

// ---------------------------------------------------------------------------------------------------------------
// The editor

void PhoneConfigs::open(const QString& path)
{
    m_file = {};
    m_file.path = path;
    m_opening = true;
    m_saving = m_hasOlder = false;
    emit fileChanged();
    emit listChanged();
    struct Opened {
        config::OpenFile file;
        bool older = false;
        QString error;
    };
    m_server.run<Opened>([path](core::SshSession& s) {
        Opened o;
        if (config::open(s, path, &o.file, &o.error)) o.older = config::hasOlderVersion(s, path);
        return o;
    }, [this, path](Opened o) {
        if (m_file.path != path) return;
        m_opening = false;
        if (!o.error.isEmpty() || o.file.path.isEmpty()) {
            close();
            emit said(o.error.isEmpty() ? QStringLiteral("The connection was lost.") : o.error);
            emit openFailed();
            return;
        }
        m_file = o.file;
        m_hasOlder = o.older;
        emit textReady(m_file.text);
        emit fileChanged();
    });
}

void PhoneConfigs::close()
{
    m_file = {};
    m_opening = m_saving = false;
    emit fileChanged();
    emit listChanged();
}

void PhoneConfigs::save(const QString& text)
{
    if (m_saving || !m_file.writable || !m_server.mayChange()) return;
    if (!m_server.isOn()) {
        emit said(QStringLiteral("Not connected: nothing was saved. What you typed is still here."));
        return;
    }
    saveNow(text, false);
}

void PhoneConfigs::saveNow(const QString& text, bool force)
{
    struct Done {
        config::Saved how = config::Saved::Failed;
        config::OpenFile file;
        QString error;
    };
    m_saving = true;
    emit fileChanged();
    const config::OpenFile file = m_file;
    m_server.run<Done>([file, text, force](core::SshSession& s) {
        Done d;
        d.file = file;
        d.how = config::save(s, &d.file, text, force, &d.error);
        return d;
    }, [this, text, path = file.path](Done d) {
        if (m_file.path != path) return;
        m_saving = false;
        if (d.how == config::Saved::Yes) {
            m_file = d.file;
            m_hasOlder = true;
            emit fileChanged();
            emit saved(text);
            emit written(path);
            offerToApply(QStringLiteral("Saved."));
            return;
        }
        emit fileChanged();
        if (d.how == config::Saved::ChangedMeanwhile) {
            m_ask(Question{QStringLiteral("Changed on the Server"),
                           QStringLiteral("%1 was changed on the server since you opened it. Save your version anyway (the one there is kept as %2), "
                                          "or load the one that's there now?").arg(name(), config::olderVersionOf(name())),
                           {}, {}, {QStringLiteral("Save Mine"), QStringLiteral("Load the New One"), QStringLiteral("Cancel")}},
                  [this, text, path](int button, const QString&) {
                      if (m_file.path != path) return;
                      if (button == 0) saveNow(text, true);
                      else if (button == 1) open(path);
                  });
            return;
        }
        emit said(QStringLiteral("Not saved: %1").arg(d.error.isEmpty() ? QStringLiteral("the connection was lost.") : d.error));
    });
}

void PhoneConfigs::undoSave()
{
    if (m_saving || m_file.path.isEmpty() || !m_server.mayChange()) return;
    m_ask(Question{QStringLiteral("Undo the Last Save?"),
                   QStringLiteral("%1 becomes what it was before the last save. The version there now is kept, so this can be undone the same way.").arg(name()), {}, {},
                   {QStringLiteral("Undo Last Save"), QStringLiteral("Cancel")}},
          [this, path = m_file.path](int button, const QString&) {
              if (button != 0 || m_file.path != path) return;
              struct Done {
                  bool ok = false;
                  config::OpenFile file;
                  QString error;
              };
              m_saving = true;
              emit fileChanged();
              const config::OpenFile file = m_file;
              m_server.run<Done>([file](core::SshSession& s) {
                  Done d;
                  d.file = file;
                  d.ok = config::undoSave(s, &d.file, &d.error);
                  return d;
              }, [this, path](Done d) {
                  if (m_file.path != path) return;
                  m_saving = false;
                  if (d.ok) {
                      m_file = d.file;
                      emit textReady(m_file.text);
                      emit written(path);
                      offerToApply(QStringLiteral("The version before is back."));
                  } else {
                      emit said(d.error.isEmpty() ? QStringLiteral("The connection was lost.") : d.error);
                  }
                  emit fileChanged();
              });
          });
}

// After a save: what uses the file goes on with the old settings until it's started again.
void PhoneConfigs::offerToApply(const QString& otherwise)
{
    const QString path = m_file.path;
    if (care::isComposeFile(path)) {
        m_ask(Question{QStringLiteral("Saved. Apply It Now?"),
                       QStringLiteral("Docker makes the containers of %1 again where their settings changed (docker compose up -d). They are off for a moment.")
                           .arg(core::parentRemote(path)),
                       {}, {}, {QStringLiteral("Apply Now"), QStringLiteral("Later")}},
              [this, path](int button, const QString&) {
                  if (button != 0) return;
                  if (!m_server.mayChange() || (m_apply && m_apply(path))) return;
                  emit said(QStringLiteral("Applying…"));
                  m_starting = true;
                  m_server.run<QString>([path](core::SshSession& s) {
                      QByteArray out;
                      QString error;
                      int code = -1;
                      if (!s.exec(care::composeApplyCommand(path), &out, nullptr, &code, &error)) return error;
                      return code == 0 ? QString() : QString::fromUtf8(out).trimmed().right(600);
                  }, [this](QString error) {
                      m_starting = false;
                      if (error.isEmpty()) emit said(QStringLiteral("Applied: Docker runs the new settings."));
                      else m_ask(Question{QStringLiteral("Docker Didn't Apply It"), error, {}, {}, {QStringLiteral("Close")}}, {});
                  });
              });
        return;
    }
    m_server.run<QByteArray>([](core::SshSession& s) {
        QByteArray out;
        QString e;
        s.look(care::servicesCommand(), &out, nullptr, nullptr, &e);
        return out;
    }, [this, path, otherwise](QByteArray out) {
        const care::Service sv = care::serviceForFile(path, care::parseServices(QString::fromUtf8(out)));
        if (sv.name.isEmpty() || m_file.path != path) {
            emit said(otherwise);
            return;
        }
        m_ask(Question{QStringLiteral("Saved. Restart %1?").arg(sv.title()), QStringLiteral("%1 uses the new settings after a restart. It's off for a moment.").arg(sv.title()), {}, {},
                       {QStringLiteral("Restart Now"), QStringLiteral("Later")}},
              [this, sv](int button, const QString&) {
                  if (button != 0 || !m_server.mayChange()) return;
                  emit said(QStringLiteral("Restarting %1…").arg(sv.title()));
                  m_starting = true;
                  m_server.run<QString>([sv](core::SshSession& s) {
                      QByteArray out, err;
                      QString error;
                      int code = -1;
                      if (!s.exec(care::actionCommand(sv, care::Action::Restart), &out, &err, &code, &error)) return error;
                      return code == 0 ? QString() : care::actionError(sv, QString::fromUtf8(err));
                  }, [this, sv](QString error) {
                      m_starting = false;
                      emit said(error.isEmpty() ? QStringLiteral("%1 was restarted.").arg(sv.title()) : error);
                  });
              });
    });
}
