// The folder's path as a breadcrumb (as Dolphin's and File Explorer's): each part a button that opens that folder;
// a click on the free space beside it, or Ctrl+L, turns it into a text box to type a path in (Enter opens it, Esc
// puts the breadcrumb back). Parts that don't fit are behind a "…" button at the start.
#pragma once

#include <QFrame>

class QCompleter;
class QHBoxLayout;
class QLineEdit;
class QMimeData;
class QStackedLayout;
class QToolButton;

class PathBar : public QFrame {
    Q_OBJECT
public:
    explicit PathBar(QWidget* parent = nullptr);
    void setPath(const QString& path);             // a server path ("/mnt/Media"); "" shows nothing
    void setPlace(const QString& name, const QString& icon);   // no folder: the Trash
    QString path() const { return m_path; }
    // quiet: small, without a box, starting with the server's name (the Files page's quiet look).
    void setLook(bool quiet, const QString& serverName);
    void edit();                                   // the text box, with the path selected (Ctrl+L)
    bool editing() const;
    // What was typed can't be opened: it stays there, marked, to be put right. why: its tooltip.
    void refuse(const QString& typed, const QString& why);
    // The folders inside what's typed before its last "/", to choose from while typing.
    void setSuggestions(const QString& typedFolder, const QStringList& names);
    QLineEdit* field() const { return m_edit; }                 // tests
    QList<QToolButton*> crumbs() const { return m_buttons; }   // tests: the parts shown
    QList<QToolButton*> arrows() const { return m_arrows; }    // tests: the "›" after each part
    // The folders inside `folder` for the "›" after it (as File Explorer's): the menu is shown under that "›".
    void showChildren(const QString& folder, const QStringList& names);
    QMenu* childrenMenu(const QString& folder, const QStringList& names);   // tests: the menu itself (not shown)

signals:
    void openPath(const QString& path);
    void typed(const QString& text);               // Enter in the text box: a path, "~", a folder's name...
    void left();                                   // Esc in it: the keys belong to the list again
    void suggestionsWanted(const QString& typedFolder);
    void childrenWanted(const QString& folder);    // a "›" was clicked: list its folders, then showChildren()
    // A drop on a part (files dragged from the list): moved (or copied, with Ctrl) into that folder.
    void dropped(const QString& folder, const QMimeData* data, Qt::DropAction action);

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;
    void changeEvent(QEvent* e) override;

private:
    void rebuild();
    void setBad(bool on);                          // the red edge of a path that can't be opened
    void dressRoot(QToolButton* b);
    bool m_quiet = false;
    QString m_server;
    void fit();
    QString m_path;
    QStackedLayout* m_stack = nullptr;
    QWidget* m_crumbPage = nullptr;
    QHBoxLayout* m_row = nullptr;
    QLineEdit* m_edit = nullptr;
    QCompleter* m_completer = nullptr;
    QString m_suggestedFor;
    bool m_asked = false;                          // the folders of m_suggestedFor
    QToolButton* m_place = nullptr;
    QToolButton* m_more = nullptr;                 // "…": the parts that don't fit
    QList<QToolButton*> m_buttons;
    QList<QToolButton*> m_arrows;                  // m_arrows[i]: after m_buttons[i]
    QMenu* m_childMenu = nullptr;
};
