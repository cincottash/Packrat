#include "TargetDialog.h"

#include "SentFiles.h"
#include "ServerDialog.h"
#include "SshConnection.h"
#include "core/Duplicates.h"
#include "core/Folders.h"
#include "core/Format.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QStandardItemModel>
#include <QStorageInfo>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>

using core::links::Target;

QString seasonsText(const QStringList& names)
{
    static const QRegularExpression re(QStringLiteral("(?:^|/)Season (\\d+)(?:/|$)"), QRegularExpression::CaseInsensitiveOption);
    QList<int> n;
    for (const QString& s : names)
        if (const auto m = re.match(s); m.hasMatch() && !n.contains(m.captured(1).toInt())) n << m.captured(1).toInt();
    return core::check::seasonsText(n);
}

bool sameTitle(const QString& a, const QString& b)
{
    static const QRegularExpression ids(QStringLiteral("\\s*[\\[{][^\\]}]*[\\]}]")), year(QStringLiteral("\\s*\\((\\d{4})\\)\\s*$"));
    const auto split = [](QString s) {
        s.remove(ids);
        const auto m = year.match(s);
        return std::pair(s.left(m.hasMatch() ? m.capturedStart() : s.size()).trimmed(), m.captured(1));
    };
    const auto [x, xy] = split(a);
    const auto [y, yy] = split(b);
    return x.compare(y, Qt::CaseInsensitive) == 0 && (xy == yy || xy.isEmpty() || yy.isEmpty());
}

namespace {
// "Bonanza (1959)"; where two of them would be called the same, the whole name of the folder.
QString titleOf(const TargetDialog::Item& it, const QList<TargetDialog::Item>& all)
{
    static const QRegularExpression ids(QStringLiteral("\\s*[\\[{][^\\]}]*[\\]}]"));
    const auto bare = [](const TargetDialog::Item& x) { return x.item.section(QLatin1Char('/'), -1).remove(ids); };
    const QString t = bare(it);
    const auto alike = std::count_if(all.cbegin(), all.cend(), [&](const TargetDialog::Item& x) { return bare(x).compare(t, Qt::CaseInsensitive) == 0; });
    return alike > 1 ? it.item.section(QLatin1Char('/'), -1) : t;
}
// Where its folder is at that target: "/drive1/TV/Bonanza (1959)", without the server.
QString folderAt(const Settings& s, const TargetDialog::Item& it, const Target& t)
{
    const QString inside = core::links::nameIn(it.source, it.item);
    return QDir::cleanPath(t.path + QLatin1Char('/') + core::links::nameAt(it.source, inside, FolderFlow::holds(s, t)));
}
QString seenKey(const Target& t, const QString& folder) { return t.server + QLatin1Char(':') + folder; }
constexpr int kBox = 480, kRight = 10;                          // the drop-downs under each other, and room for the scroll bar
struct Looked {
    QHash<QString, QStringList> seen;
    QList<std::pair<Target, FolderFlow::Room>> rooms;
};
}  // namespace

TargetDialog::TargetDialog(Settings& s, const QList<Item>& items, const QList<std::pair<Target, qint64>>& also, const QString& note, const QString& button, QWidget* parent)
    : QDialog(parent), m_s(s), m_items(items), m_also(also)
{
    setWindowTitle(QStringLiteral("Where Should These Go?"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 16);
    v->setSpacing(12);
    auto* head = new QLabel(items.size() == 1 ? QStringLiteral("%1 can go to more than one folder.").arg(core::fmt::breakable(titleOf(items.first(), items))) : QStringLiteral("These can go to more than one folder."));
    head->setWordWrap(true);
    v->addWidget(head);
    QList<Target> every;
    for (const Item& it : items)
        for (const Target& t : it.targets)
            if (!every.contains(t)) every << t;
    m_oneServer = std::all_of(every.cbegin(), every.cend(), [&every](const Target& t) { return t.server == every.first().server; });
    auto* table = new QWidget;
    auto* g = new QGridLayout(table);
    g->setContentsMargins(0, 0, kRight, 0);
    g->setHorizontalSpacing(18);
    g->setVerticalSpacing(8);
    g->setColumnStretch(0, 1);
    if (items.size() > 1) {
        auto* all = new QHBoxLayout;
        all->setContentsMargins(0, 0, kRight, 6);
        all->setSpacing(18);
        auto* l = new QLabel(QStringLiteral("All of Them"));
        m_all = new QComboBox;
        m_all->setFixedWidth(kBox);
        m_all->addItem(QStringLiteral("Choose…"));
        for (const Target& t : std::as_const(every)) m_all->addItem(nameOf(t), QVariant::fromValue(core::links::toJson(t)));
        l->setBuddy(m_all);
        all->addWidget(l, 1);
        all->addWidget(m_all);
        v->addLayout(all);
        connect(m_all, &QComboBox::activated, this, [this](int i) {
            const Target t = core::links::targetFrom(m_all->itemData(i).toJsonObject());
            if (!t.isValid()) return;
            for (int k = 0; k < m_items.size(); ++k)
                if (m_items.at(k).targets.contains(t)) m_items[k].chosen = t;
            fill();
        });
    }
    for (int i = 0; i < m_items.size(); ++i) {
        const Item& it = m_items.at(i);
        auto* words = new QLabel(QStringLiteral("<b>%1</b><br><span>%2, %3</span>").arg(titleOf(it, m_items).toHtmlEscaped(),
            core::fmt::countOf(it.names.size(), QStringLiteral("file"), QStringLiteral("files")), core::fmt::size(it.bytes)));
        words->setWordWrap(true);
        words->setMinimumWidth(170);
        g->addWidget(words, i, 0);
        auto* box = new QComboBox;
        box->setFixedWidth(kBox);
        box->setAccessibleName(QStringLiteral("Target folder of %1").arg(titleOf(it, m_items)));
        box->addItem(QStringLiteral("Choose…"));
        for (const Target& t : it.targets) box->addItem(nameOf(t));
        g->addWidget(box, i, 1);
        m_boxes << box;
        connect(box, &QComboBox::activated, this, [this, i](int at) { choose(i, at > 0 ? std::optional(m_items.at(i).targets.value(at - 1)) : std::nullopt); });
    }
    g->setRowStretch(int(m_items.size()), 1);
    auto* area = new QScrollArea;
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidget(table);
    area->setMinimumWidth(table->minimumSizeHint().width() + 20);
    area->setMinimumHeight(qMin(table->sizeHint().height() + 4, 320));
    v->addWidget(area, 1);
    m_line = new QLabel;
    m_line->setWordWrap(true);
    m_line->setProperty("tone", QStringLiteral("err"));
    v->addWidget(m_line);
    if (!note.isEmpty()) {
        auto* more = new QLabel(note);
        more->setObjectName(QStringLiteral("muted"));
        more->setWordWrap(true);
        v->addWidget(more);
    }
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    m_start = new QPushButton(button);
    m_start->setObjectName(QStringLiteral("primary"));
    m_start->setDefault(true);
    row->addWidget(cancel);
    row->addWidget(m_start);
    v->addLayout(row);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_start, &QPushButton::clicked, this, &QDialog::accept);
    connect(&FolderFlow::it(), &FolderFlow::roomsChanged, this, &TargetDialog::fill);
    resize(760, sizeHint().height());
    fill();
    look();
}

TargetDialog::~TargetDialog() = default;

void TargetDialog::choose(int item, const std::optional<Target>& t)
{
    m_items[item].chosen = t;
    fill();
}

QString TargetDialog::driveOf(const Target& t) const
{
    const FolderFlow::Room r = FolderFlow::it().room(m_s, t);
    return r.drive.isEmpty() ? t.placeOf({}) : t.server + QLatin1Char(':') + r.drive;
}

QString TargetDialog::nameOf(const Target& t) const { return m_oneServer && !t.server.isEmpty() ? t.path : FolderFlow::longName(t); }

QString TargetDialog::hasText(const Item& it, const Target& t) const
{
    const QString folder = folderAt(m_s, it, t);
    QStringList names = m_seen.value(seenKey(t, folder));
    const QString place = Target{t.server, folder}.placeOf({}) + QLatin1Char('/');
    names += SentFiles::all().under(place);                    // what was sent there from here
    if (names.isEmpty()) return {};
    const QString seasons = seasonsText(names);
    return seasons.isEmpty() ? QStringLiteral("has it already") : QStringLiteral("has %1").arg(seasons);
}

void TargetDialog::fill()
{
    if (m_filling) return;
    m_filling = true;
    QHash<QString, qint64> goes;                               // drive -> what goes there
    for (const auto& [t, bytes] : std::as_const(m_also)) goes[driveOf(t)] += bytes;
    for (const Item& it : std::as_const(m_items))
        if (it.chosen) goes[driveOf(*it.chosen)] += it.bytes;
    bool all = true;
    QString full;
    for (int i = 0; i < m_items.size(); ++i) {
        const Item& it = m_items.at(i);
        QComboBox* box = m_boxes.at(i);
        auto* model = qobject_cast<QStandardItemModel*>(box->model());
        for (int k = 0; k < it.targets.size(); ++k) {
            const Target& t = it.targets.at(k);
            const bool its = it.chosen == t;
            const qint64 free = FolderFlow::it().room(m_s, t).free;
            const qint64 needs = goes.value(driveOf(t)) + (its || (it.chosen && driveOf(*it.chosen) == driveOf(t)) ? 0 : it.bytes);
            const QString bad = FolderFlow::problem(m_s, t);
            const bool room = free < 0 || needs <= free;
            QStringList l{nameOf(t)};
            if (free >= 0) l << QStringLiteral("%1 free").arg(core::fmt::size(free));
            if (!room) l << QStringLiteral("not enough room");
            else if (const QString has = hasText(it, t); !has.isEmpty()) l << has;
            box->setItemText(k + 1, l.join(QStringLiteral(" · ")));
            QStandardItem* row = model ? model->item(k + 1) : nullptr;
            const QString why = !bad.isEmpty() ? bad : room ? QString() : QStringLiteral("%1 would go to this drive, and only %2 are free there.").arg(core::fmt::size(needs), core::fmt::size(free));
            if (row) {
                row->setEnabled(why.isEmpty());
                row->setToolTip(why);
            }
            if (its && !why.isEmpty()) full = QStringLiteral("%1: %2").arg(nameOf(t), why);
        }
        box->setCurrentIndex(it.chosen ? int(it.targets.indexOf(*it.chosen)) + 1 : 0);
        box->setToolTip(box->currentIndex() > 0 ? box->currentText() : QString());
        all &= it.chosen.has_value();
    }
    if (m_all) {
        int same = 0;
        for (int k = 1; k < m_all->count(); ++k) {
            const Target t = core::links::targetFrom(m_all->itemData(k).toJsonObject());
            if (std::all_of(m_items.cbegin(), m_items.cend(), [&t](const Item& it) { return it.chosen == t; })) same = k;
        }
        m_all->setCurrentIndex(same);
    }
    m_line->setText(core::fmt::breakable(full));
    m_line->setVisible(!full.isEmpty());
    m_start->setEnabled(all && full.isEmpty());
    m_start->setToolTip(!full.isEmpty() ? full : all ? QString() : m_items.size() == 1 ? QStringLiteral("Choose a folder first.") : QStringLiteral("Choose a folder for each of them first."));
    m_filling = false;
}

void TargetDialog::look()
{
    struct Ask { Target to; QString folder; };
    QHash<QString, QList<Ask>> byServer;
    QHash<QString, QList<Target>> rooms;
    for (const auto& [t, bytes] : std::as_const(m_also))
        if (!rooms[t.server].contains(t)) rooms[t.server] << t;
    for (const Item& it : std::as_const(m_items))
        for (const Target& t : it.targets) {
            byServer[t.server] << Ask{t, folderAt(m_s, it, t)};
            if (!rooms[t.server].contains(t)) rooms[t.server] << t;
        }
    QPointer<TargetDialog> self(this);
    const auto show = [self](const Looked& l) {
        if (!self) return;
        self->m_seen.insert(l.seen);
        for (const auto& [t, r] : l.rooms) FolderFlow::it().setRoom(self->m_s, t, r);
        self->fill();
    };
    for (auto it = byServer.cbegin(); it != byServer.cend(); ++it) {
        const QList<Ask> asks = it.value();
        const QList<Target> which = rooms.value(it.key());
        if (it.key().isEmpty()) {                              // (a mounted share can take seconds)
            QThread* t = QThread::create([asks, which, show] {
                Looked l;
                for (const Target& w : which) l.rooms << std::pair(w, FolderFlow::Room{core::freeSpace(w.path), QStorageInfo(w.path).rootPath(), {}});
                for (const Ask& a : asks) {
                    const QDir above(a.folder.section(QLatin1Char('/'), 0, -2));
                    for (const QString& name : above.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                        if (sameTitle(name, a.folder.section(QLatin1Char('/'), -1))) l.seen[seenKey(a.to, a.folder)] << name << QDir(above.filePath(name)).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
                }
                QMetaObject::invokeMethod(qApp, [show, l] { show(l); }, Qt::QueuedConnection);
            });
            connect(t, &QThread::finished, t, &QObject::deleteLater);
            t->start();
            continue;
        }
        const core::SshProfile* p = FolderFlow::server(m_s, it.key());
        if (!p) continue;
        auto* conn = new SshConnection(this);
        connectQuietly(conn, *p, [self, conn, asks, which, show](bool ok, const QString&) {
            if (!self || !ok) return;                          // what was seen last is shown
            conn->run<Looked>([asks, which](core::SshSession& s) {
                Looked l;
                for (const Target& w : which) l.rooms << std::pair(w, FolderFlow::askRoom(s, w.path));
                QHash<QString, QList<core::RemoteEntry>> lists;
                for (const Ask& a : asks) {
                    const QString above = core::parentRemote(a.folder);
                    if (!lists.contains(above)) {
                        QList<core::RemoteEntry> e;
                        s.list(above, &e, nullptr);
                        lists.insert(above, e);
                    }
                    for (const core::RemoteEntry& e : lists.value(above)) {
                        if (!e.isDir || !sameTitle(e.name, a.folder.section(QLatin1Char('/'), -1))) continue;
                        QList<core::RemoteEntry> in;
                        s.list(core::joinRemote(above, e.name), &in, nullptr);
                        QStringList& names = l.seen[seenKey(a.to, a.folder)];
                        names << e.name;
                        for (const core::RemoteEntry& x : std::as_const(in))
                            if (x.isDir) names << x.name;
                    }
                }
                return l;
            }, [show, conn](const Looked& l) {
                conn->close();
                show(l);
            });
        });
    }
}
