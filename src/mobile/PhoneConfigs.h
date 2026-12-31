// The Config Files screen (pinned files, and those found on the server) and the editor of one file.
#pragma once

#include "PhoneServer.h"

#include "core/ConfigFiles.h"

#include <QVariantList>

class PhoneConfigs : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.configs")
    Q_PROPERTY(QVariantList pinned READ pinned NOTIFY listChanged)
    Q_PROPERTY(QVariantList found READ found NOTIFY listChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY listChanged)
    Q_PROPERTY(bool looked READ looked NOTIFY listChanged)           // the server was looked through at least once

    Q_PROPERTY(QString path READ path NOTIFY fileChanged)            // the file in the editor; empty: none
    Q_PROPERTY(QString name READ name NOTIFY fileChanged)
    Q_PROPERTY(bool opening READ opening NOTIFY fileChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY fileChanged)
    Q_PROPERTY(bool writable READ writable NOTIFY fileChanged)
    Q_PROPERTY(bool canUndoSave READ canUndoSave NOTIFY fileChanged)
    Q_PROPERTY(bool pinnedFile READ pinnedFile NOTIFY listChanged)
public:
    PhoneConfigs(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);

    QVariantList pinned() const;
    QVariantList found() const;
    bool loading() const { return m_loading; }
    bool looked() const { return m_looked; }
    QString path() const { return m_file.path; }
    QString name() const { return m_file.path.section(QLatin1Char('/'), -1); }
    bool opening() const { return m_opening; }
    bool saving() const { return m_saving; }
    bool writable() const { return m_file.writable && m_server.readOnly().isEmpty(); }
    bool canUndoSave() const { return m_hasOlder && writable(); }
    bool changing() const { return m_saving || m_starting; }         // something on the server, at the moment
    bool pinnedFile() const { return m_store.pinnedConfigs(m_store.current()).contains(m_file.path); }

    Q_INVOKABLE void look();                                         // through the server's usual places
    Q_INVOKABLE void togglePin(const QString& path);
    Q_INVOKABLE void addFile();                                      // a path typed in

    Q_INVOKABLE void open(const QString& path);
    Q_INVOKABLE void save(const QString& text);
    Q_INVOKABLE void undoSave();
    Q_INVOKABLE void close();
    // Asked first when a saved compose file is to be applied: true when that took it over.
    void setApply(std::function<bool(const QString& path)> f) { m_apply = std::move(f); }

signals:
    void listChanged();
    void fileChanged();
    void textReady(const QString& text);                             // opened, or brought back: into the editor
    void saved(const QString& text);                                 // what the server has now
    void written(const QString& path);                               // saved or undone: its folder has changed
    void said(const QString& text);
    void openFailed();

private:
    void askPath(const QString& typed, const QString& trouble);
    void saveNow(const QString& text, bool force);
    void offerToApply(const QString& otherwise);                     // the text to say when nothing uses the file
    QVariantMap row(const core::config::ConfigFile& f, bool known) const;

    PhoneStore& m_store;
    PhoneServer& m_server;
    std::function<void(const Question&, Answer)> m_ask;
    std::function<bool(const QString&)> m_apply;
    QList<core::config::ConfigFile> m_all;
    bool m_loading = false, m_looked = false;
    core::config::OpenFile m_file;
    bool m_opening = false, m_saving = false, m_hasOlder = false;
    bool m_starting = false;                                         // what uses the saved file is being started again
    int m_round = 0;
};
