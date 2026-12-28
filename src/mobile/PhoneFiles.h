// The Files screen: one folder of the server as a list, with what can be done in it. Nothing is ever written over: a
// name that's taken gets a number. Deleting exists only when the user turned it on in Settings, and then moves to the
// server's Trash.
#pragma once

#include "PhoneServer.h"

#include "core/FolderHistory.h"
#include "core/RemoteOps.h"

#include <QAbstractListModel>
#include <QSet>
#include <QUrl>

class PhoneFiles : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("App.files")
    Q_PROPERTY(QString folder READ folder NOTIFY folderChanged)
    Q_PROPERTY(QString title READ title NOTIFY folderChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY folderChanged)
    Q_PROPERTY(bool pinned READ pinned NOTIFY placesChanged)
    Q_PROPERTY(QVariantList places READ places NOTIFY placesChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY countChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY folderChanged)       // the list shows what a search below found
    Q_PROPERTY(int selected READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(QString clipboard READ clipboard NOTIFY clipboardChanged)
    Q_PROPERTY(QString work READ work NOTIFY workChanged)                // "Copying 3 items..."
    Q_PROPERTY(double progress READ progress NOTIFY workChanged)         // 0 to 1; below 0: unknown
    Q_PROPERTY(bool hiddenFiles READ hiddenFiles WRITE setHiddenFiles NOTIFY viewChanged)
    Q_PROPERTY(QString sortBy READ sortBy WRITE setSortBy NOTIFY viewChanged)
public:
    enum Role { NameRole = Qt::UserRole + 1, InfoRole, IsDirRole, PathRole, SelectedRole, EditableRole, KindRole };

    PhoneFiles(PhoneStore& store, PhoneServer& server, std::function<void(const Question&, Answer)> ask, QObject* parent = nullptr);
    ~PhoneFiles() override;

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(m_shown.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString folder() const { return m_folder; }
    QString title() const;
    bool canGoUp() const { return !m_folder.isEmpty() && m_folder != QLatin1String("/"); }
    bool pinned() const;
    QVariantList places() const;
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    int count() const { return int(m_shown.size()); }
    int hiddenCount() const { return m_hiddenCount; }
    QString filter() const { return m_filter; }
    void setFilter(const QString& f);
    bool searching() const { return !m_searchText.isEmpty(); }
    int selectedCount() const { return int(m_selected.size()); }
    QString clipboard() const;
    QString work() const { return m_work; }
    double progress() const { return m_progress; }
    bool hiddenFiles() const { return m_store.on(QStringLiteral("hidden_files"), false); }
    void setHiddenFiles(bool on);
    QString sortBy() const { return m_store.text(QStringLiteral("sort"), QStringLiteral("name")); }
    void setSortBy(const QString& s);

    Q_INVOKABLE void start();                                 // the media folder, or the home folder
    Q_INVOKABLE void open(const QString& path);
    Q_INVOKABLE void up();
    Q_INVOKABLE bool back();                                  // false: nowhere to go back to
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void searchBelow();                           // the filter's text, in every folder below this one
    Q_INVOKABLE void endSearch();
    Q_INVOKABLE void togglePin();

    Q_INVOKABLE void toggleSelected(int row);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectOnly(int row);

    // These work on what's selected.
    Q_INVOKABLE void copy(bool cut);
    Q_INVOKABLE void paste();
    Q_INVOKABLE void forgetClipboard();
    Q_INVOKABLE void rename();
    Q_INVOKABLE void duplicate();
    Q_INVOKABLE void trash();
    Q_INVOKABLE void properties();
    Q_INVOKABLE void copyPath();
    Q_INVOKABLE QString selectedName() const;

    Q_INVOKABLE void newFolder();
    Q_INVOKABLE void newFile();
    Q_INVOKABLE void upload(const QList<QUrl>& files);
    Q_INVOKABLE void saveToPhone(const QUrl& to);             // the one file selected
    Q_INVOKABLE void stopWork();

signals:
    void folderChanged();
    void placesChanged();
    void loadingChanged();
    void countChanged();
    void filterChanged();
    void selectionChanged();
    void clipboardChanged();
    void workChanged();
    void viewChanged();
    void said(const QString& text);
    void propertiesReady(const QVariantMap& p);

private:
    struct Item {
        core::RemoteEntry entry;
        QString path;
        QString under;                                        // the folder a search found it in
    };
    enum class How { Go, Back, Quiet };
    void load(const QString& path, How how);
    void show();                                              // m_all, filtered and sorted, as the list
    QList<Item> chosen() const;
    void job(const QString& text, const QString& command, const QString& done);
    void setWork(const QString& text, double progress = -1);
    // A connection of its own for uploads and downloads, so the folders go on answering.
    void transfer(const QString& text, std::function<QString(core::SshSession&, std::shared_ptr<std::atomic_bool>)> work, const QString& done);

    PhoneStore& m_store;
    PhoneServer& m_server;
    std::function<void(const Question&, Answer)> m_ask;
    QString m_folder, m_error, m_filter, m_searchText;
    QList<Item> m_all, m_shown;
    QSet<QString> m_selected;                                 // paths
    int m_hiddenCount = 0;
    bool m_loading = false;
    int m_round = 0;
    core::FolderHistory m_history;
    QStringList m_clip;
    bool m_cut = false;
    QHash<QString, bool> m_clipDirs;
    QString m_work;
    double m_progress = -1;
    std::unique_ptr<SshConnection> m_side;                    // for transfers
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
};
