#include "BulkRenameDialog.h"

#include "Themes.h"

#include "core/Format.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace core::bulkrename;

namespace {
QComboBox* numbers(const QList<int>& values)
{
    auto* c = new QComboBox;
    for (const int v : values) c->addItem(QString::number(v), v);
    return c;
}

QComboBox* upTo(int most)
{
    QList<int> v;
    for (int i = 1; i <= most; ++i) v << i;
    QComboBox* c = numbers(v);
    c->setMaxVisibleItems(12);
    return c;
}

void choose(QComboBox* c, int value)
{
    if (c->findData(value) < 0) c->addItem(QString::number(value), value);
    c->setCurrentIndex(c->findData(value));
}
}  // namespace

BulkRenameDialog::BulkRenameDialog(const QStringList& names, const QStringList& others, QWidget* parent)
    : QDialog(parent), m_names(names), m_others(others)
{
    setWindowTitle(QStringLiteral("Rename %1 Items").arg(names.size()));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(10);
    auto form = [this](QWidget* on = nullptr) {
        auto* f = new QFormLayout(on);
        f->setContentsMargins(0, 0, 0, 0);
        f->setHorizontalSpacing(12);
        f->setVerticalSpacing(8);
        f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        m_forms << f;
        return f;
    };
    QFormLayout* top = form();
    m_mode = new QComboBox;
    m_mode->addItem(QStringLiteral("Find and Replace"), int(Mode::Replace));
    m_mode->addItem(QStringLiteral("Insert Text"), int(Mode::Insert));
    m_mode->addItem(QStringLiteral("Number"), int(Mode::Number));
    m_mode->addItem(QStringLiteral("Change Case"), int(Mode::Case));
    m_mode->addItem(QStringLiteral("Remove Characters"), int(Mode::RemoveChars));
    top->addRow(QStringLiteral("Rename By"), m_mode);
    v->addLayout(top);

    m_pages = new QStackedWidget;
    auto page = [this, form] {
        auto* w = new QWidget;
        QFormLayout* f = form(w);
        m_pages->addWidget(w);
        return f;
    };
    {   // Find and Replace
        QFormLayout* f = page();
        m_find = new QLineEdit;
        m_replace = new QLineEdit;
        m_wrong = new QLabel;
        m_wrong->setObjectName(QStringLiteral("value"));
        m_wrong->setProperty("tone", QStringLiteral("err"));
        m_wrong->setWordWrap(true);
        m_matchCase = new QCheckBox(QStringLiteral("Match Case"));
        m_regex = new QCheckBox(QStringLiteral("Regular Expression"));
        m_regex->setToolTip(QStringLiteral("Find is a pattern (\\d+ for digits, . for any character); Replace With can use \\1 for the first ( ) group."));
        auto* how = new QHBoxLayout;
        how->setSpacing(18);
        how->addWidget(m_matchCase);
        how->addWidget(m_regex);
        how->addStretch();
        f->addRow(QStringLiteral("Find"), m_find);
        f->addRow(QString(), m_wrong);
        f->addRow(QStringLiteral("Replace With"), m_replace);
        f->addRow(QString(), how);
        f->setRowVisible(m_wrong, false);
    }
    {   // Insert
        QFormLayout* f = page();
        m_insert = new QLineEdit;
        m_insertWhere = new QComboBox;
        m_insertWhere->addItem(QStringLiteral("At the End"), int(Where::End));
        m_insertWhere->addItem(QStringLiteral("At the Start"), int(Where::Start));
        f->addRow(QStringLiteral("Text"), m_insert);
        f->addRow(QStringLiteral("Where"), m_insertWhere);
    }
    {   // Number
        QFormLayout* f = page();
        m_numberText = new QLineEdit;
        m_numberText->setPlaceholderText(QStringLiteral("Empty: the old name and a number"));
        m_numberText->setToolTip(QStringLiteral("The new names: this text and a number (\"Episode 01\", \"Episode 02\"...). Left empty, the number is added to the old name."));
        m_numberWhere = new QComboBox;
        m_numberWhere->addItem(QStringLiteral("Number at the End"), int(Where::End));
        m_numberWhere->addItem(QStringLiteral("Number at the Start"), int(Where::Start));
        m_start = new QLineEdit(QStringLiteral("1"));
        m_start->setValidator(new QIntValidator(0, 999999, m_start));
        m_step = numbers({1, 2, 3, 4, 5, 10, 20, 50, 100});
        m_step->setToolTip(QStringLiteral("How far apart the numbers are: 10 gives 10, 20, 30."));
        m_digits = new QComboBox;
        for (int d = 1; d <= 6; ++d) m_digits->addItem(QStringLiteral("%1, %2, %3").arg(1, d, 10, QLatin1Char('0')).arg(2, d, 10, QLatin1Char('0')).arg(3, d, 10, QLatin1Char('0')), d);
        m_digits->setCurrentIndex(1);
        f->addRow(QStringLiteral("Text"), m_numberText);
        f->addRow(QStringLiteral("Where"), m_numberWhere);
        f->addRow(QStringLiteral("Start At"), m_start);
        f->addRow(QStringLiteral("Step"), m_step);
        f->addRow(QStringLiteral("Written As"), m_digits);
    }
    {   // Case
        QFormLayout* f = page();
        m_case = new QComboBox;
        m_case->addItem(QStringLiteral("Title Case"), int(CaseKind::Title));
        m_case->addItem(QStringLiteral("Sentence case"), int(CaseKind::Sentence));
        m_case->addItem(QStringLiteral("lower case"), int(CaseKind::Lower));
        m_case->addItem(QStringLiteral("UPPER CASE"), int(CaseKind::Upper));
        f->addRow(QStringLiteral("Change To"), m_case);
    }
    {   // Remove characters
        QFormLayout* f = page();
        m_from = upTo(60);
        m_from->setToolTip(QStringLiteral("The first character that goes: 1 is the name's first."));
        m_count = upTo(60);
        f->addRow(QStringLiteral("From Character"), m_from);
        f->addRow(QStringLiteral("How Many"), m_count);
    }
    v->addWidget(m_pages);
    QFormLayout* all = form();
    m_includeExt = new QCheckBox(QStringLiteral("Include the Extension"));
    m_includeExt->setToolTip(QStringLiteral("Off: \".mkv\" and the like stay as they are."));
    all->addRow(QString(), m_includeExt);
    v->addLayout(all);

    int widest = 0;
    for (QFormLayout* f : std::as_const(m_forms))
        for (int r = 0; r < f->rowCount(); ++r) {
            if (!f->itemAt(r, QFormLayout::LabelRole)) f->setWidget(r, QFormLayout::LabelRole, new QLabel);
            if (auto* l = qobject_cast<QLabel*>(f->itemAt(r, QFormLayout::LabelRole)->widget())) widest = qMax(widest, l->sizeHint().width());
        }
    for (QFormLayout* f : std::as_const(m_forms))
        for (int r = 0; r < f->rowCount(); ++r)
            if (auto* l = qobject_cast<QLabel*>(f->itemAt(r, QFormLayout::LabelRole)->widget())) l->setFixedWidth(widest);

    m_table = new QTableWidget(0, 2);
    m_table->setHorizontalHeaderLabels({QStringLiteral("Name Now"), QStringLiteral("New Name")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->setShowGrid(false);
    m_table->setTextElideMode(Qt::ElideMiddle);        // names of releases differ at their ends
    m_table->setWordWrap(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setFocusPolicy(Qt::NoFocus);
    v->addWidget(m_table, 1);
    m_summary = new QLabel;
    m_summary->setObjectName(QStringLiteral("muted"));
    m_summary->setWordWrap(true);
    v->addWidget(m_summary);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    connect(m_mode, &QComboBox::currentIndexChanged, this, [this](int i) {
        showPage(i);
        updatePreview();
    });
    for (QLineEdit* e : {m_find, m_replace, m_insert, m_numberText, m_start}) connect(e, &QLineEdit::textChanged, this, &BulkRenameDialog::updatePreview);
    for (QCheckBox* c : {m_regex, m_matchCase, m_includeExt}) connect(c, &QCheckBox::toggled, this, &BulkRenameDialog::updatePreview);
    for (QComboBox* c : {m_insertWhere, m_numberWhere, m_case, m_step, m_digits, m_from, m_count}) connect(c, &QComboBox::currentIndexChanged, this, &BulkRenameDialog::updatePreview);
    showPage(0);
    resize(660, 540);
    updatePreview();
}

void BulkRenameDialog::showEvent(QShowEvent* e)
{
    QDialog::showEvent(e);
    m_find->setFocus();
}

// Only the page shown asks for room: the others are larger, and left a hole under it.
void BulkRenameDialog::showPage(int i)
{
    for (int k = 0; k < m_pages->count(); ++k) m_pages->widget(k)->setSizePolicy(QSizePolicy::Preferred, k == i ? QSizePolicy::Maximum : QSizePolicy::Ignored);
    m_pages->setCurrentIndex(i);
    m_pages->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    m_pages->updateGeometry();
}

Rule BulkRenameDialog::rule() const
{
    Rule r;
    r.mode = Mode(m_mode->currentData().toInt());
    r.find = m_find->text();
    r.replaceWith = m_replace->text();
    r.regex = m_regex->isChecked();
    r.matchCase = m_matchCase->isChecked();
    if (r.mode == Mode::Number) {
        r.text = m_numberText->text();
        r.where = Where(m_numberWhere->currentData().toInt());
    } else {
        r.text = m_insert->text();
        r.where = Where(m_insertWhere->currentData().toInt());
    }
    r.start = m_start->text().toInt();
    r.step = m_step->currentData().toInt();
    r.digits = m_digits->currentData().toInt();
    r.caseKind = CaseKind(m_case->currentData().toInt());
    r.from = m_from->currentData().toInt() - 1;
    r.count = m_count->currentData().toInt();
    r.includeExtension = m_includeExt->isChecked();
    return r;
}

void BulkRenameDialog::setRule(const Rule& r)
{
    m_mode->setCurrentIndex(m_mode->findData(int(r.mode)));
    m_find->setText(r.find);
    m_replace->setText(r.replaceWith);
    m_regex->setChecked(r.regex);
    m_matchCase->setChecked(r.matchCase);
    if (r.mode == Mode::Number) {
        m_numberText->setText(r.text);
        m_numberWhere->setCurrentIndex(m_numberWhere->findData(int(r.where)));
    } else {
        m_insert->setText(r.text);
        m_insertWhere->setCurrentIndex(m_insertWhere->findData(int(r.where)));
    }
    m_start->setText(QString::number(r.start));
    choose(m_step, r.step);
    m_digits->setCurrentIndex(qBound(0, r.digits - 1, m_digits->count() - 1));
    m_case->setCurrentIndex(m_case->findData(int(r.caseKind)));
    choose(m_from, r.from + 1);
    choose(m_count, r.count);
    m_includeExt->setChecked(r.includeExtension);
    updatePreview();
}

void BulkRenameDialog::updatePreview()
{
    const Rule now = rule();
    const QString wrong = now.mode == Mode::Replace && now.regex ? patternProblem(now.find) : QString();
    m_wrong->setText(wrong);
    m_forms.at(1)->setRowVisible(m_wrong, !wrong.isEmpty());
    m_results = preview(m_names, now, m_others);
    m_table->setRowCount(int(m_results.size()));
    const themes::Theme* t = themes::now();
    const QColor bad = t ? QColor(t->c(QStringLiteral("err"))) : QColor(0xe0, 0x6c, 0x75);
    const QColor same = palette().color(QPalette::PlaceholderText);
    int changing = 0, problems = 0;
    for (int i = 0; i < m_results.size(); ++i) {
        const Result& r = m_results.at(i);
        auto* a = new QTableWidgetItem(r.oldName);
        a->setToolTip(r.oldName);
        auto* b = new QTableWidgetItem(r.problem.isEmpty() ? r.newName : r.problem);
        b->setToolTip(r.problem.isEmpty() ? r.newName : QStringLiteral("%1\n%2").arg(r.newName, r.problem));
        if (!r.problem.isEmpty()) {
            b->setForeground(bad);
            ++problems;
        } else if (r.changes()) {
            ++changing;
        } else {
            b->setForeground(same);
        }
        m_table->setItem(i, 0, a);
        m_table->setItem(i, 1, b);
    }
    const int all = int(m_results.size());
    QString s = changing == 0 ? QStringLiteral("No name changes yet.") : changing == all ? QStringLiteral("All %1 names change.").arg(all)
                                                                                        : QStringLiteral("%1 of %2 names %3.").arg(changing).arg(all).arg(changing == 1 ? QStringLiteral("changes") : QStringLiteral("change"));
    if (problems > 0) s += problems == 1 ? QStringLiteral(" The one in red stays as it is.") : QStringLiteral(" The %1 in red stay as they are.").arg(problems);
    m_summary->setText(s);
    m_ok->setText(changing == 0 ? QStringLiteral("Rename") : changing == 1 ? QStringLiteral("Rename 1 Item") : QStringLiteral("Rename %1 Items").arg(changing));
    m_ok->setEnabled(changing > 0);
}

QList<QPair<QString, QString>> BulkRenameDialog::renames() const
{
    QList<QPair<QString, QString>> out;
    for (const Result& r : m_results)
        if (r.changes()) out << qMakePair(r.oldName, r.newName);
    return out;
}
