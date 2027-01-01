// "Where Should These Go?": the shows and films that can go to several target folders, one line for each with a drop-down of
// its folders: the free space there, and which seasons of it are there already. Nothing is chosen in advance; the drop-down
// at the top sets all lines at once. A folder without enough room is greyed out and says why: what goes to the same drive is
// counted together. Transfer and On the Way to Jellyfin ask with it.
#pragma once

#include "FolderFlow.h"

#include <QDialog>
#include <QHash>
#include <QList>

class QComboBox;
class QLabel;
class QPushButton;

class TargetDialog : public QDialog {
    Q_OBJECT
public:
    struct Item {
        core::links::Source source;
        QString item;                                          // "TV/Bonanza (1959)"
        QStringList names;                                     // its files, in the source folder
        qint64 bytes = 0;
        QList<core::links::Target> targets;
        std::optional<core::links::Target> chosen;
    };
    // also: what goes to a folder without a question; it takes room too.
    TargetDialog(Settings& s, const QList<Item>& items, const QList<std::pair<core::links::Target, qint64>>& also, const QString& note, const QString& button, QWidget* parent);
    ~TargetDialog() override;

    QList<Item> items() const { return m_items; }
    QComboBox* boxFor(int item) const { return m_boxes.value(item); }
    QComboBox* allBox() const { return m_all; }
    QPushButton* startButton() const { return m_start; }

private:
    void choose(int item, const std::optional<core::links::Target>& t);
    void fill();                                               // what each folder says, and what has room
    void look();                                               // what is there: asked quietly, without a sign-in
    QString driveOf(const core::links::Target& t) const;
    QString nameOf(const core::links::Target& t) const;       // the server's name only where there are several
    QString hasText(const Item& it, const core::links::Target& t) const;

    Settings& m_s;
    QList<Item> m_items;
    QList<std::pair<core::links::Target, qint64>> m_also;
    QList<QComboBox*> m_boxes;
    QComboBox* m_all = nullptr;
    QLabel* m_line = nullptr;
    QPushButton* m_start = nullptr;
    QHash<QString, QStringList> m_seen;                        // the folder of a show at a target -> the seasons in it
    bool m_filling = false;
    bool m_oneServer = false;
};

// "Season 1-3, 5", from the names of the folders or files; empty: none.
QString seasonsText(const QStringList& names);
// Both folders are for the same show or film: "Bonanza (1959)" and "Bonanza (1959) [imdbid-tt0052451]".
bool sameTitle(const QString& a, const QString& b);
