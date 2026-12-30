// A text file of the server, to read: a window beside the app's own, so one can go on working. Nothing is changed in it.
#pragma once

#include <QDialog>

class ElideLabel;
class QLabel;
class QPlainTextEdit;

class TextWindow : public QDialog {
    Q_OBJECT
public:
    TextWindow(const QString& name, const QString& path, QWidget* parent);
    void setText(const QString& text, const QString& note = {});   // note: "Only the first 2 MB are shown."
    void setProblem(const QString& why);
    QString text() const;                                           // tests

signals:
    void downloadWanted();

private:
    QPlainTextEdit* m_text;
    ElideLabel* m_note;
};
