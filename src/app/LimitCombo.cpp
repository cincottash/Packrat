#include "LimitCombo.h"

#include "core/Format.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>

namespace {

constexpr int kOther = -1;
constexpr int kMost = 10 * 1024 * 1024;                    // 10 GB a second

int fromBits(double mbit) { return qRound(mbit * 1e6 / 8 / 1024); }
double toBits(int kib) { return kib * 1024.0 * 8 / 1e6; }

}  // namespace

LimitCombo::LimitCombo(const QString& title, int kib, bool wholeMBs, QWidget* parent)
    : QComboBox(parent), m_title(title), m_kib(qBound(0, kib, kMost)), m_wholeMBs(wholeMBs)
{
    askOther = [this](int now) { return ask(now); };
    setMaxVisibleItems(20);
    fill();
    connect(this, &QComboBox::activated, this, [this](int row) {
        int chosen = itemData(row).toInt();
        if (chosen == kOther) {
            chosen = askOther(m_kib);
            if (chosen <= 0) chosen = m_kib;               // nothing given: as it was
        }
        const bool other = chosen != m_kib;
        setValue(chosen);
        if (other) emit picked(m_kib);
    });
}

bool LimitCombo::inBits() const { return !m_wholeMBs && core::fmt::speedUnit() == QLatin1String("Mbit/s"); }

QString LimitCombo::text(int kib, bool bits)
{
    if (kib <= 0) return QStringLiteral("No Limit");
    const auto number = [](double v) {
        const double tenth = qRound(v * 10) / 10.0;
        return QLocale::system().toString(tenth, 'f', tenth == qRound(tenth) ? 0 : 1);
    };
    if (bits) return number(toBits(kib)) + QStringLiteral(" Mbit/s");
    // (what isn't a round number of MB/s is said in KB/s: it is what was typed)
    if (kib >= 1024 && kib * 10 % 1024 == 0) return number(kib / 1024.0) + QStringLiteral(" MB/s");
    return number(kib) + QStringLiteral(" KB/s");
}

void LimitCombo::fill()
{
    QList<int> l;
    if (inBits()) {
        for (const int mbit : {1, 2, 5, 10, 25, 50, 100, 250, 500}) l << fromBits(mbit);
    } else {
        if (!m_wholeMBs) l << 100 << 250 << 500;
        for (const int mb : {1, 2, 5, 10, 25, 50, 100}) l << mb * 1024;
    }
    if (m_kib > 0 && !l.contains(m_kib)) l << m_kib;
    std::sort(l.begin(), l.end());
    l.prepend(0);
    const QSignalBlocker quiet(this);
    clear();
    for (const int kib : std::as_const(l)) addItem(text(kib, inBits()), kib);
    insertSeparator(count());
    addItem(QStringLiteral("Other…"), kOther);
    setCurrentIndex(findData(m_kib));
}

void LimitCombo::setValue(int kib)
{
    m_kib = qBound(0, kib, kMost);
    fill();
}

void LimitCombo::unitsChanged() { fill(); }

// The page scrolls, and the limit stays as it is, when the wheel is turned over it.
void LimitCombo::wheelEvent(QWheelEvent* e) { e->ignore(); }

int LimitCombo::ask(int now)
{
    QDialog d(window());
    d.setWindowTitle(m_title);
    auto* v = new QVBoxLayout(&d);
    v->setSpacing(12);
    auto* h = new QHBoxLayout;
    h->addWidget(new QLabel(QStringLiteral("No more than")));
    auto* number = new QSpinBox;
    auto* unit = new QComboBox;
    if (m_wholeMBs) {
        unit->addItem(QStringLiteral("MB/s"), 1024.0);
    } else {
        unit->addItem(QStringLiteral("KB/s"), 1.0);
        unit->addItem(QStringLiteral("MB/s"), 1024.0);
        unit->addItem(QStringLiteral("Mbit/s"), 1e6 / 8 / 1024);
    }
    number->setRange(1, m_wholeMBs ? 1000 : 1000000);
    number->setMinimumWidth(110);
    // It starts with the limit there is now, in the unit it's said in.
    const int which = m_wholeMBs ? 0 : inBits() ? 2 : now > 0 && now % 1024 != 0 ? 0 : 1;
    unit->setCurrentIndex(which);
    if (now > 0) number->setValue(qMax(1, qRound(now / unit->currentData().toDouble())));
    h->addWidget(number, 1);
    h->addWidget(unit);
    v->addLayout(h);
    auto* buttons = new QDialogButtonBox;
    QPushButton* set = buttons->addButton(QStringLiteral("Set Limit"), QDialogButtonBox::AcceptRole);
    set->setObjectName(QStringLiteral("primary"));
    set->setDefault(true);
    buttons->addButton(QDialogButtonBox::Cancel);
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    number->setFocus();
    number->selectAll();
    if (d.exec() != QDialog::Accepted) return 0;
    return qBound(1, qRound(number->value() * unit->currentData().toDouble()), kMost);
}
