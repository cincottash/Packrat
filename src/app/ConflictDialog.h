// "Already There": something of the same name is where an item is to go. Both are shown side by side (size, date, which one
// is newer), so one can decide; with several, one answer can count for all the others too.
#pragma once

#include "core/Ssh.h"

#include <QDialog>
#include <QList>

class QCheckBox;
class QGridLayout;
class QLabel;
class QPushButton;

struct Clash {
    core::RemoteEntry there, coming;       // name, size, date, folder or not
    QString keepName;                      // what Keep Both calls the new one
};

class ConflictDialog : public QDialog {
    Q_OBJECT
public:
    enum class Answer { Replace, KeepBoth, Skip };
    // in: the folder's name; from: where the new ones come from ("Documents", "this computer"); trash: what is replaced goes
    // to the Trash (else it is gone for good, and the window says so).
    ConflictDialog(const QList<Clash>& clashes, const QString& in, const QString& from, bool trash, QWidget* parent = nullptr);
    QList<Answer> answers() const { return m_answers; }   // one for each clash, once accepted

private:
    struct Side {
        QLabel *icon, *size, *when, *mark;
    };
    QWidget* side(const QString& title, Side* s);
    void show(int i);
    void take(Answer a);
    QList<Clash> m_clashes;
    QString m_in;
    QList<Answer> m_answers;
    int m_at = 0;
    bool m_trash;
    QLabel *m_head, *m_note, *m_gone;
    Side m_there, m_coming;
    QCheckBox* m_all;
    QPushButton *m_replace, *m_both, *m_skip;
};
