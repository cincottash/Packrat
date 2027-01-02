// One picture of the server on the whole screen (PicturePage): the picture itself, not the small copy of the Files screen, with
// the one before and the one after it in the folder. It comes over the pictures' own line (Thumbs), and nothing of it is kept.
#pragma once

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QSize>
#include <QString>

class PhoneFiles;

class PhonePicture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString info READ info NOTIFY changed)             // "2 of 14  ·  4032 × 3024  ·  3.1 MB"
    Q_PROPERTY(QString error READ error NOTIFY changed)           // why it can't be seen
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString source READ source NOTIFY changed)         // for an Image; empty: not here yet
    Q_PROPERTY(QSize size READ size NOTIFY changed)               // as it is shown, in pixels
    Q_PROPERTY(bool hasNext READ hasNext NOTIFY changed)
    Q_PROPERTY(bool hasPrevious READ hasPrevious NOTIFY changed)
public:
    explicit PhonePicture(PhoneFiles& files, QObject* parent = nullptr);

    QString path() const { return m_path; }
    QString name() const { return m_path.section(QLatin1Char('/'), -1); }
    QString info() const;
    QString error() const { return m_error; }
    bool loading() const { return m_loading; }
    QString source() const { return m_image.isNull() ? QString() : QStringLiteral("image://picture/%1").arg(m_round); }
    QSize size() const { return m_image.size(); }
    bool hasNext() const;
    bool hasPrevious() const;
    QImage image() const { return m_image; }

    Q_INVOKABLE void open(const QString& path);
    Q_INVOKABLE void step(int by);                                // 1: the next picture of the folder, -1: the one before
    Q_INVOKABLE void close();

    static constexpr qint64 kLargestFile = 80 * 1024 * 1024;
    static constexpr int kLongestSide = 4096;                     // what every phone's graphics can hold in one piece

signals:
    void changed();
    void gone();                                                  // it isn't in the folder any more: renamed, in the Trash

private:
    int place(QStringList* all = nullptr) const;
    void load();
    PhoneFiles& m_files;
    QString m_path, m_error;
    QImage m_image;
    QSize m_whole;                                                // the picture's own
    bool m_loading = false;
    int m_round = 0;
};

// "image://picture/<round>"
class PictureImages : public QQuickImageProvider {
public:
    explicit PictureImages(PhonePicture* from) : QQuickImageProvider(QQuickImageProvider::Pixmap), m_from(from) {}
    QPixmap requestPixmap(const QString&, QSize* size, const QSize&) override;

private:
    QPointer<PhonePicture> m_from;
};
