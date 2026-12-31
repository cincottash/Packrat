// F2 in a list of files: the new name is typed right where the old one stands. Enter keeps it, Escape leaves it as it was, Tab
// keeps it and goes on to the next name, Shift+Tab to the one before; a click somewhere else keeps it as well. What is wrong
// with a name is said under the field, which then stays open. The list can be read again, sorted or scrolled meanwhile: the
// field stays with its file. Whose list it is says where the names are written and what may be a name.
#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>

#include <functional>

class QEvent;
class QLabel;
class QLineEdit;
class QWidget;

class RenameInList : public QObject {
    Q_OBJECT
public:
    explicit RenameInList(QObject* parent = nullptr);
    ~RenameInList() override;

    struct Place {
        QWidget* viewport = nullptr;                           // nullptr: the file isn't in the list any more
        QRect name;                                            // where its name is written, in the viewport
        bool under = false;                                    // under a picture: the field stands in the middle of it
    };
    std::function<Place(const QString& path)> placeOf;
    std::function<QString(const QString& path, const QString& name)> problem;   // why not that one; empty: fine
    std::function<void(const QString& path, const QString& name)> onSave;
    std::function<QString(const QString& path, bool back)> neighbour;           // the next one that can be renamed; empty: none
    std::function<void(const QString& path)> onGoOn;           // the next one is to be chosen and brought into view, then start()
    std::function<void()> onChanged;                           // opened, or closed

    // name: as it is; ending: a file's stays, only what is before it is chosen at first. typed: in the field instead.
    void start(const QString& path, const QString& name, bool ending, const QString& typed = {});
    bool isOpen() const { return m_field != nullptr; }
    QString path() const { return m_path; }
    QLineEdit* field() const { return m_field; }               // tests
    QString said() const;                                      // tests: what is wrong, as it is shown
    void follow();                                             // to where the name is now; closes when it is gone
    bool finish();                                             // as a click somewhere else; false: it was open with a wrong name
    void giveUp();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QString typed() const;
    QString wrong() const;
    bool keep(bool leaving);                                   // false: something is wrong with it, and it stays open
    void close();
    void check(bool asked);
    void goOn(bool back);

    QPointer<QLineEdit> m_field;
    QPointer<QLabel> m_line;
    QString m_path, m_name;
    bool m_closing = false;
};
