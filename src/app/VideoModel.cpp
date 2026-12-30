#include "VideoModel.h"

#include "ProgressCell.h"
#include "core/Format.h"

#include <QFont>
#include <QLocale>

using core::Status;

void VideoModel::setChannel(core::Channel* c)
{
    beginResetModel();
    m_ch = c;
    m_ids = currentIds();
    endResetModel();
}

QStringList VideoModel::currentIds() const
{
    QStringList ids;
    if (!m_ch) return ids;
    ids.reserve(m_ch->videos.size());
    for (const core::Video& v : m_ch->videos) ids << v.id;
    return ids;
}

// The same videos in the same places (only their states, sizes or choices changed): the rows stay, and so do the
// selection and the scroll position. Videos added or removed: the list is read again.
void VideoModel::refresh()
{
    const QStringList ids = currentIds();
    if (ids == m_ids) {
        if (!ids.isEmpty()) emit dataChanged(index(0, 0), index(int(ids.size()) - 1, ColumnCount - 1));
        return;
    }
    beginResetModel();
    m_ids = ids;
    endResetModel();
}

void VideoModel::refreshVideo(const QString& videoId)
{
    const int r = rowOf(videoId);
    if (r >= 0) emit dataChanged(index(r, 0), index(r, ColumnCount - 1));
}

void VideoModel::setProgress(const QString& videoId, int percent)
{
    if (percent < 0) m_progress.remove(videoId);
    else m_progress.insert(videoId, percent);
    const int r = rowOf(videoId);
    if (r >= 0) emit dataChanged(index(r, State), index(r, State));
}

void VideoModel::clearProgress()
{
    m_progress.clear();
    m_paused = false;
    if (rowCount() > 0) emit dataChanged(index(0, State), index(rowCount() - 1, State));
}

void VideoModel::setPaused(bool paused)
{
    if (m_paused == paused) return;
    m_paused = paused;
    if (rowCount() > 0) emit dataChanged(index(0, State), index(rowCount() - 1, State));
}

void VideoModel::setDataUnit(const QString& unit)
{
    m_unit = unit;
    if (rowCount() > 0) emit dataChanged(index(0, Size), index(rowCount() - 1, Size));
}

void VideoModel::setColors(const QColor& ok, const QColor& err, const QColor& muted)
{
    m_ok = ok;
    m_err = err;
    m_muted = muted;
    if (rowCount() > 0) emit dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
}

const core::Video* VideoModel::videoAt(int row) const
{
    if (!m_ch || row < 0 || row >= m_ch->videos.size()) return nullptr;
    return &m_ch->videos.at(row);
}

int VideoModel::rowOf(const QString& videoId) const
{
    if (!m_ch) return -1;
    for (int i = 0; i < m_ch->videos.size(); ++i)
        if (m_ch->videos.at(i).id == videoId) return i;
    return -1;
}

int VideoModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() || !m_ch ? 0 : int(m_ch->videos.size());
}

int VideoModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

QString VideoModel::typeText(core::Kind k)
{
    switch (k) {
    case core::Kind::Short: return QStringLiteral("Short");
    case core::Kind::Stream: return QStringLiteral("Live");
    default: return QStringLiteral("Video");
    }
}

QString VideoModel::statusText(const core::Video& v) const
{
    switch (v.status) {
    case Status::Done: return QStringLiteral("✓ Downloaded");
    case Status::Failed: return QStringLiteral("✕ Failed");
    case Status::Unavailable: return QStringLiteral("– Unavailable");
    case Status::Deleted: return QStringLiteral("Deleted");
    case Status::Waiting: {
        const int pct = m_progress.value(v.id, -1);
        if (pct < 0) return QStringLiteral("Waiting");
        return (m_paused ? QStringLiteral("Paused, %1") : QStringLiteral("Waiting, %1")).arg(core::fmt::percent(pct));
    }
    case Status::Downloading: return QStringLiteral("Downloading, %1").arg(core::fmt::percent(m_progress.value(v.id, 0)));
    default: return v.chosen ? QStringLiteral("To Download") : QString();
    }
}

QVariant VideoModel::data(const QModelIndex& index, int role) const
{
    const core::Video* v = videoAt(index.row());
    if (!v) return {};
    const int col = index.column();
    // Under way, or paused half-done: a bar instead of the words (ProgressCell.h).
    const bool bar = col == State && (v->status == Status::Downloading || (v->status == Status::Waiting && m_progress.contains(v->id)));
    switch (role) {
    case progresscell::kShareRole: return bar ? QVariant(m_progress.value(v->id, 0) / 100.0) : QVariant();
    case progresscell::kNumberRole: return bar ? QVariant(core::fmt::percent(m_progress.value(v->id, 0))) : QVariant();
    case progresscell::kToneRole: return v->status == Status::Downloading ? QStringLiteral("accent") : QStringLiteral("muted");
    case Qt::DisplayRole:
        switch (col) {
        case Title: return v->title;
        case Type: return typeText(v->kind);
        case Uploaded: return v->uploaded.isValid() ? QLocale::system().toString(v->uploaded, QLocale::ShortFormat) : QString();
        case Length: return v->seconds > 0 ? core::fmt::length(v->seconds) : QString();   // not known yet: blank, not 0:00
        case Size: return v->bytes > 0 ? core::fmt::size(v->bytes, m_unit) : QString();
        case State: return statusText(*v);
        }
        break;
    case Qt::CheckStateRole:
        if (col == Title) return v->chosen ? Qt::Checked : Qt::Unchecked;
        break;
    case Qt::TextAlignmentRole:
        if (col == Length || col == Size) return int(Qt::AlignRight | Qt::AlignVCenter);
        return int(Qt::AlignLeft | Qt::AlignVCenter);
    case Qt::ForegroundRole:
        if (col == State) {
            if (v->status == Status::Done && m_ok.isValid()) return m_ok;
            if (v->status == Status::Failed && m_err.isValid()) return m_err;
            if (v->status != Status::Done && v->status != Status::Failed && m_muted.isValid()) return m_muted;
        }
        if (!v->chosen && m_muted.isValid() && col != State) return m_muted;
        break;
    case Qt::FontRole:
        if (v->isNew && col == Title) {
            QFont f;
            f.setBold(true);
            return f;
        }
        break;
    case Qt::ToolTipRole:
        if (bar) {
            const QString pct = core::fmt::percent(m_progress.value(v->id, 0));
            if (v->status == Status::Downloading) return QStringLiteral("Downloading: %1 so far.").arg(pct);
            return m_paused ? QStringLiteral("Paused at %1. Resume Download goes on from there.").arg(pct)
                            : QStringLiteral("Waiting. It has %1 already and goes on from there.").arg(pct);
        }
        if (col == State && !v->note.isEmpty()) return v->note;
        if (col == State && v->status == Status::None && v->chosen) return QStringLiteral("Start Download gets it.");
        if (col == State && v->status == Status::Waiting) return QStringLiteral("Its turn comes after the ones before it.");
        if (col == Title) {
            QString t = v->title;
            if (v->kind == core::Kind::Short) t += QStringLiteral("\nA Short.");
            else if (v->kind == core::Kind::Stream) t += QStringLiteral("\nA live stream.");
            if (v->isNew) t += QStringLiteral("\nNew: found by the last check.");
            if (!v->chosen) t += QStringLiteral("\nLeft out: choose it to add it to the library.");
            return t;
        }
        if (col == Type) {
            if (v->kind == core::Kind::Short) return QStringLiteral("A Short: a vertical video of up to three minutes.");
            if (v->kind == core::Kind::Stream) return QStringLiteral("A live stream, or the recording of one.");
            return QStringLiteral("A video from the channel's Videos tab.");
        }
        if (col == Size && v->bytes > 0) return QStringLiteral("An estimate at the channel's quality.");
        if ((col == Length || col == Uploaded) && (v->seconds <= 0 || !v->uploaded.isValid()))
            return QStringLiteral("Not known yet: YouTube lists Shorts without their length and date, so they're looked up one by one after the listing.");
        break;
    case SortRole:
        switch (col) {
        case Title: return v->title.toLower();
        case Type: return int(v->kind);
        case Uploaded: return v->uploaded;
        case Length: return v->seconds;
        case Size: return v->bytes;
        case State: return int(v->status) * 2 + (v->chosen ? 1 : 0);
        }
        break;
    case KindRole: return core::kindKey(v->kind);
    case DateRole: return v->uploaded;
    case IdRole: return v->id;
    }
    return {};
}

bool VideoModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    if (!m_ch || role != Qt::CheckStateRole || index.column() != Title) return false;
    const bool on = value.toInt() == Qt::Checked;
    if (m_ch->videos.at(index.row()).chosen == on) return false;
    choose({index.row()}, on);
    return true;
}

void VideoModel::choose(const QList<int>& rows, bool on)
{
    if (!m_ch) return;
    int first = -1, last = -1;
    for (const int r : rows) {
        if (r < 0 || r >= m_ch->videos.size()) continue;
        core::Video& v = m_ch->videos[r];
        if (on && rows.size() > 1 && v.status == Status::Unavailable) continue;
        if (v.chosen != on) {
            first = first < 0 ? r : qMin(first, r);
            last = qMax(last, r);
            core::choose(v, on);
        } else {
            v.byHand = on ? 1 : -1;   // it was so already, and now it's meant so
        }
    }
    if (first < 0) return;
    emit dataChanged(index(first, 0), index(last, ColumnCount - 1));
    emit chosenChanged();
}

QVariant VideoModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal) return {};
    if (role == Qt::DisplayRole) {
        switch (section) {
        case Title: return QStringLiteral("Title");
        case Type: return QStringLiteral("Type");
        case Uploaded: return QStringLiteral("Uploaded");
        case Length: return QStringLiteral("Length");
        case Size: return QStringLiteral("Size");
        case State: return QStringLiteral("Status");
        }
    }
    if (role == Qt::TextAlignmentRole)
        return int((section == Length || section == Size ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    // The first click on a heading: newest, longest and largest first; titles and states A to Z.
    if (role == Qt::InitialSortOrderRole)
        return int(section == Uploaded || section == Length || section == Size ? Qt::DescendingOrder : Qt::AscendingOrder);
    if (role == Qt::ToolTipRole && section == Title)
        return QStringLiteral("The chosen videos, with a tick, are part of the library: Start Download gets them.");
    if (role == Qt::ToolTipRole && section == Type)
        return QStringLiteral("Video, Short or Live. Include, above the list, chooses which kinds the channel downloads.");
    return {};
}

Qt::ItemFlags VideoModel::flags(const QModelIndex& index) const
{
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == Title) f |= Qt::ItemIsUserCheckable;
    return f;
}

// Qt 6.10 replaced invalidateFilter() with a begin/end pair around the change.
void VideoFilter::startChange()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
#endif
}

void VideoFilter::finishChange()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateFilter();
#endif
}

void VideoFilter::setKinds(const QStringList& kinds)
{
    startChange();
    m_kinds = QSet<QString>(kinds.begin(), kinds.end());
    finishChange();
}

void VideoFilter::setRange(const QString& range)
{
    startChange();
    const QDate today = QDate::currentDate();
    if (range == QLatin1String("week")) m_since = today.addDays(-7);
    else if (range == QLatin1String("month")) m_since = today.addMonths(-1);
    else if (range == QLatin1String("year")) m_since = today.addYears(-1);
    else m_since = QDate();
    finishChange();
}

void VideoFilter::setText(const QString& text)
{
    startChange();
    m_text = text.trimmed();
    finishChange();
}

bool VideoFilter::filterAcceptsRow(int row, const QModelIndex& parent) const
{
    const QModelIndex i = sourceModel()->index(row, 0, parent);
    if (!m_kinds.contains(i.data(VideoModel::KindRole).toString())) return false;
    if (m_since.isValid() && i.data(VideoModel::DateRole).toDate() < m_since) return false;
    if (!m_text.isEmpty() && !i.data(Qt::DisplayRole).toString().contains(m_text, Qt::CaseInsensitive)) return false;
    return true;
}
