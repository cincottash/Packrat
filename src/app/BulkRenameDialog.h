// Rename Several (F2 with more than one selected), as Thunar's bulk renamer: one rule for all of them, every new name
// shown before anything changes; names that would clash are marked and left as they are.
#pragma once

#include "core/BulkRename.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;

class BulkRenameDialog : public QDialog {
    Q_OBJECT
public:
    // names: those chosen, in the list's order; others: the rest of the folder's names.
    BulkRenameDialog(const QStringList& names, const QStringList& others, QWidget* parent = nullptr);
    QList<QPair<QString, QString>> renames() const;   // (old, new), only those that change and have no problem
    core::bulkrename::Rule rule() const;
    void setRule(const core::bulkrename::Rule& r);    // tests

protected:
    void showEvent(QShowEvent* e) override;

private:
    void showPage(int i);
    void updatePreview();
    QStringList m_names, m_others;
    QComboBox* m_mode;
    QStackedWidget* m_pages;
    QList<QFormLayout*> m_forms;                      // their labels are equally wide, so all fields begin at the same place
    QLineEdit *m_find, *m_replace, *m_insert, *m_numberText, *m_start;
    QCheckBox *m_regex, *m_matchCase, *m_includeExt;
    QComboBox *m_insertWhere, *m_numberWhere, *m_case, *m_step, *m_digits, *m_from, *m_count;
    QLabel* m_wrong;                                  // the pattern can't be used
    QTableWidget* m_table;
    QLabel* m_summary;
    QPushButton* m_ok;
    QList<core::bulkrename::Result> m_results;
};
