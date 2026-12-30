#include "TextWindow.h"

#include "FilesChrome.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

TextWindow::TextWindow(const QString& name, const QString& path, QWidget* parent) : QDialog(parent)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName(QStringLiteral("textWindow"));
    setWindowTitle(name);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 16);
    v->setSpacing(10);
    auto* head = new ElideLabel(Qt::ElideMiddle);
    head->setObjectName(QStringLiteral("detailsName"));
    head->setText(name);
    auto* where = new ElideLabel(Qt::ElideMiddle);
    where->setObjectName(QStringLiteral("muted"));
    where->setText(path);
    v->addWidget(head);
    v->addWidget(where);
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPointSizeF(font().pointSizeF() + 0.5);
    m_text->setFont(f);
    m_text->setPlaceholderText(QStringLiteral("Reading…"));
    v->addWidget(m_text, 1);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    m_note = new ElideLabel;
    m_note->setObjectName(QStringLiteral("muted"));
    auto* download = new QPushButton(QStringLiteral("Download…"));
    auto* close = new QPushButton(QStringLiteral("Close"));
    close->setObjectName(QStringLiteral("primary"));
    close->setDefault(true);
    connect(download, &QPushButton::clicked, this, &TextWindow::downloadWanted);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    row->addWidget(m_note, 1);
    row->addWidget(download);
    row->addWidget(close);
    v->addLayout(row);
    resize(780, 620);
}

void TextWindow::setText(const QString& text, const QString& note)
{
    m_text->setPlainText(text);
    m_text->setPlaceholderText(QStringLiteral("This file is empty."));
    m_note->setText(note);
}

void TextWindow::setProblem(const QString& why)
{
    m_text->setPlaceholderText(QString());
    m_note->setProperty("tone", QStringLiteral("err"));
    m_note->style()->unpolish(m_note);
    m_note->style()->polish(m_note);
    m_note->setText(why);
}

QString TextWindow::text() const { return m_text->toPlainText(); }
