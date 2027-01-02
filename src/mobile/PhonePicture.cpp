#include "PhonePicture.h"

#include "PhoneFiles.h"
#include "core/Format.h"

#include <QBuffer>
#include <QImageReader>

PhonePicture::PhonePicture(PhoneFiles& files, QObject* parent) : QObject(parent), m_files(files)
{
    // The folder was read again: this one may have another name by now, or be in the Trash.
    connect(&files, &PhoneFiles::countChanged, this, [this] {
        if (m_path.isEmpty() || m_files.folder() != m_path.left(m_path.lastIndexOf(QLatin1Char('/')))) return;
        if (place() < 0) emit gone();
        else emit changed();
    });
}

int PhonePicture::place(QStringList* all) const
{
    const QStringList l = m_files.pictures();
    if (all) *all = l;
    return int(l.indexOf(m_path));
}

bool PhonePicture::hasNext() const
{
    QStringList all;
    const int at = place(&all);
    return at >= 0 && at + 1 < all.size();
}

bool PhonePicture::hasPrevious() const { return place() > 0; }

QString PhonePicture::info() const
{
    QStringList all, l;
    if (const int at = place(&all); at >= 0 && all.size() > 1) l << QStringLiteral("%1 of %2").arg(at + 1).arg(all.size());
    if (!m_whole.isEmpty()) l << QStringLiteral("%1 × %2").arg(m_whole.width()).arg(m_whole.height());
    if (const qint64 size = m_files.sizeOf(m_path); size >= 0) l << core::fmt::size(size);
    return l.join(QStringLiteral("  ·  "));
}

void PhonePicture::open(const QString& path)
{
    m_path = path;
    load();
}

void PhonePicture::step(int by)
{
    QStringList all;
    const int to = place(&all) + by;
    if (all.contains(m_path) && to >= 0 && to < all.size()) open(all.at(to));
}

void PhonePicture::close()
{
    ++m_round;
    m_path.clear();
    m_error.clear();
    m_image = {};
    m_whole = {};
    m_loading = false;
    emit changed();
}

void PhonePicture::load()
{
    const int round = ++m_round;
    m_error.clear();
    m_image = {};
    m_whole = {};
    m_loading = false;
    SshConnection* line = m_files.thumbs().line();
    if (!line) {
        m_error = QStringLiteral("Not connected to the server.");
    } else if (m_files.sizeOf(m_path) > kLargestFile) {
        m_error = QStringLiteral("This picture is larger than 80 MB. Download it to open it in another app.");
    } else {
        m_loading = true;
        struct Seen {
            QImage image;
            QSize whole;
            QString error;
        };
        line->run<Seen>([path = m_path](core::SshSession& s) {
            Seen x;
            QByteArray bytes;
            if (!s.readStart(path, kLargestFile, &bytes, &x.error)) {
                if (x.error.isEmpty()) x.error = QStringLiteral("The picture couldn't be read.");
                return x;
            }
            QBuffer b(&bytes);
            b.open(QIODevice::ReadOnly);
            QImageReader r(&b);
            r.setAutoTransform(true);
            r.setDecideFormatFromContent(true);
            x.whole = r.size();
            if (x.whole.isValid() && qint64(x.whole.width()) * x.whole.height() <= 200LL * 1000 * 1000) {
                if (qMax(x.whole.width(), x.whole.height()) > kLongestSide) r.setScaledSize(x.whole.scaled(kLongestSide, kLongestSide, Qt::KeepAspectRatio));
                x.image = r.read();
                if (r.transformation() & QImageIOHandler::TransformationRotate90) x.whole.transpose();
            }
            if (x.image.isNull()) x.error = QStringLiteral("This picture can't be shown here. Download it to open it in another app.");
            return x;
        }, [self = QPointer<PhonePicture>(this), round](const Seen& x) {
            if (!self || self->m_round != round) return;          // another one is wanted by now
            self->m_loading = false;
            self->m_image = x.image;
            self->m_whole = x.image.isNull() ? QSize() : x.whole;
            self->m_error = x.image.isNull() ? x.error.isEmpty() ? QStringLiteral("The picture couldn't be read.") : x.error : QString();
            emit self->changed();
        });
    }
    emit changed();
}

QPixmap PictureImages::requestPixmap(const QString&, QSize* size, const QSize&)
{
    const QPixmap p = m_from ? QPixmap::fromImage(m_from->image()) : QPixmap();
    if (size) *size = p.size();
    return p;
}
