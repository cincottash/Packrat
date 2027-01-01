#include "RemotePreview.h"

#include "Cards.h"
#include "DashParts.h"
#include "FileIcons.h"
#include "FileViews.h"
#include "FilesChrome.h"
#include "ScrollArea.h"
#include "Themes.h"
#include "WrapRow.h"
#include "core/FileKinds.h"
#include "core/Format.h"
#include "core/Jellyfin.h"
#include "core/LibraryCheck.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

namespace files = core::files;
namespace media = core::media;
namespace check = core::check;

// A folder's first items: icon, name, size.
class InsideList : public QWidget {
public:
    explicit InsideList(QWidget* parent = nullptr) : QWidget(parent) { setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); }
    std::function<void(const QString&)> onOpen;
    QList<core::RemoteEntry> items;
    int more = 0;
    int row() const { return fontMetrics().height() + 10; }
    QSize sizeHint() const override { return QSize(150, row() * (int(items.size()) + (more > 0 ? 1 : 0))); }
    QSize minimumSizeHint() const override { return QSize(100, sizeHint().height()); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QPalette pal = window()->palette();
        int y = 0;
        for (const core::RemoteEntry& e : items) {
            const files::Kind k = files::kindOf(e);
            icons::paint(&p, icons::nameOf(k), QRectF(1, y + (row() - 16) / 2.0, 16, 16), icons::colorOf(k, pal), k == files::Kind::Folder);
            const QString size = e.isDir ? QString() : core::fmt::size(e.size);
            const int sw = size.isEmpty() ? 0 : fontMetrics().horizontalAdvance(size) + 10;
            p.setPen(pal.color(QPalette::PlaceholderText));
            p.drawText(QRect(0, y, width(), row()), Qt::AlignVCenter | Qt::AlignRight, size);
            p.setPen(pal.color(QPalette::Text));
            p.drawText(QRect(26, y, width() - 26 - sw, row()), Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(e.name, Qt::ElideMiddle, width() - 26 - sw));
            y += row();
        }
        if (more > 0) {
            p.setPen(pal.color(QPalette::PlaceholderText));
            p.drawText(QRect(26, y, width() - 26, row()), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("and %1 more").arg(core::fmt::count(more)));
        }
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        const int i = int(e->position().y()) / qMax(1, row());
        if (i >= 0 && i < items.size() && onOpen) onOpen(items.at(i).name);
    }
};

// What is inside a film: the picture, the sounds, the subtitles, and which devices play it as it is. Painted, so that it
// follows the theme and the pane's width by itself.
class MediaSections : public QWidget {
public:
    explicit MediaSections(QWidget* parent = nullptr) : QWidget(parent)
    {
        QSizePolicy p(QSizePolicy::Expanding, QSizePolicy::Preferred);
        p.setHeightForWidth(true);
        setSizePolicy(p);
    }
    struct Line {
        QString label, value;   // a sign and a sentence instead: sign, value
        QString sign, tip;
    };
    struct Section {
        QString title;
        QList<Line> lines;
    };
    QList<Section> sections;
    QString note;               // in place of them

    void set(const media::Info& i)
    {
        sections.clear();
        note = i.why;
        if (i.ok()) fill(i);
        QStringList l;
        for (const Section& s : std::as_const(sections)) {
            l << s.title;
            for (const Line& x : s.lines) l << (x.label.isEmpty() ? x.value : QStringLiteral("%1: %2").arg(x.label, x.value));
        }
        setAccessibleName(note.isEmpty() ? l.join(QStringLiteral(". ")) : note);
        updateGeometry();
        update();
    }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override { return lay(nullptr, w); }
    // Where the values begin, in every section and in the facts below them.
    int column(int w) const
    {
        const QFontMetrics fm(font());
        int c = 82;
        for (const Section& s : sections)
            for (const Line& l : s.lines)
                if (l.sign.isEmpty()) c = qMax(c, fm.horizontalAdvance(l.label) + 14);
        return qMin(c, w * 45 / 100);
    }
    QSize sizeHint() const override { return QSize(200, lay(nullptr, qMax(150, width()))); }
    QSize minimumSizeHint() const override { return QSize(150, 10); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        lay(&p, width());
    }

private:
    void fill(const media::Info& i)
    {
        using media::Track;
        if (const Track* t = i.picture()) {
            Section s{QStringLiteral("PICTURE"), {}};
            QStringList size{media::dimensions(*t), media::framesText(t->fps)};
            size.removeAll(QString());
            if (!size.isEmpty()) s.lines << Line{QStringLiteral("Size"), size.join(QStringLiteral(", ")), {}, {}};
            s.lines << Line{QStringLiteral("Kind"), t->s.bits > 0 ? QStringLiteral("%1, %2-bit").arg(check::pictureCodec(t->s, i.container)).arg(t->s.bits) : check::pictureCodec(t->s, i.container), {}, {}};
            if (const QString h = media::hdr(*t); !h.isEmpty()) s.lines << Line{QStringLiteral("Colors"), h, {}, {}};
            if (const qint64 r = media::pictureRate(i); r > 0) s.lines << Line{QStringLiteral("Bit Rate"), core::jelly::rate(r), {}, {}};
            sections << s;
        }
        constexpr int kMost = 6;   // all of them are in the window
        const QList<Track> sounds = i.of(Track::Sound);
        if (!sounds.isEmpty()) {
            Section s{QStringLiteral("SOUND"), {}};
            for (const Track& t : sounds) {
                if (s.lines.size() == kMost) {
                    s.lines << Line{{}, QStringLiteral("and %1 more").arg(sounds.size() - kMost), {}, {}};
                    break;
                }
                s.lines << Line{media::languageOf(t), QStringLiteral("%1 %2").arg(media::codec(t), media::channels(t, true)).trimmed(), {}, t.s.title};
            }
            sections << s;
        }
        QStringList text, pictures;
        for (const Track& t : i.of(Track::Subtitles)) {
            QStringList& l = t.s.text ? text : pictures;
            if (const QString n = media::languageOf(t); !l.contains(n)) l << n;
        }
        if (!text.isEmpty() || !pictures.isEmpty()) {
            Section s{QStringLiteral("SUBTITLES"), {}};
            const auto said = [](const QStringList& l) { return l.size() > 8 ? QStringLiteral("%1 and %2 more").arg(l.mid(0, 7).join(QStringLiteral(", "))).arg(l.size() - 7) : l.join(QStringLiteral(", ")); };
            if (!text.isEmpty()) s.lines << Line{QStringLiteral("Text"), said(text), {}, {}};
            if (!pictures.isEmpty()) s.lines << Line{QStringLiteral("Pictures"), said(pictures), {}, {}};
            sections << s;
        }
        if (const QList<check::Plays> all = i.plays(); !all.isEmpty()) {
            Section s{QStringLiteral("PLAYS DIRECTLY ON"), {}};
            for (const check::Plays& p : all)
                s.lines << Line{{}, p.whole() ? check::deviceName(p.device) : QStringLiteral("%1: %2").arg(check::deviceName(p.device), p.why()), p.whole() ? QStringLiteral("check") : QStringLiteral("alert"), {}};
            sections << s;
        }
    }
    // Paints it, or only says how high it is.
    int lay(QPainter* p, int w) const
    {
        const QPalette pal = window()->palette();
        const QColor muted = dash::tone(pal, QStringLiteral("muted")), ink = pal.color(QPalette::Text), good = dash::tone(pal, QStringLiteral("ok")), warn = dash::tone(pal, QStringLiteral("warn"));
        const QFontMetrics fm(font());
        QFont small = font();                          // (as QLabel#cardTitle, Themes.cpp)
        small.setPointSizeF(font().pointSizeF() * 0.86);
        small.setWeight(QFont::Bold);
        small.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        const QFontMetrics sm(small);
        const auto words = [&](const QRect& r, const QString& t, const QColor& c) {
            const int h = fm.boundingRect(QRect(0, 0, r.width(), 10000), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, t).height();
            if (p) {
                p->setFont(font());
                p->setPen(c);
                p->drawText(QRect(r.left(), r.top(), r.width(), h + 2), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, t);
            }
            return h;
        };
        int y = 0;
        if (!note.isEmpty()) return words(QRect(0, 0, w, 0), note, muted) + 4;
        const int column = this->column(w);
        for (const Section& s : sections) {
            y += y > 0 ? 11 : 4;
            if (p) {
                p->setFont(small);
                p->setPen(muted);
                p->drawText(QRect(0, y, w, sm.height()), Qt::AlignLeft | Qt::AlignVCenter, s.title);
            }
            y += sm.height() + 7;
            for (const Line& l : s.lines) {
                int h = fm.height();
                if (!l.sign.isEmpty()) {
                    const bool yes = l.sign == QLatin1String("check");
                    if (p) icons::paint(p, l.sign, QRectF(0, y + (fm.height() - 16) / 2.0, 16, 16), yes ? good : warn);
                    h = words(QRect(25, y, w - 25, 0), l.value, yes ? good : muted);
                } else if (l.label.isEmpty()) {
                    h = words(QRect(0, y, w, 0), l.value, muted);
                } else {
                    if (p) {
                        p->setFont(font());
                        p->setPen(muted);
                        p->drawText(QRect(0, y, column - 8, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(l.label, Qt::ElideRight, column - 8));
                    }
                    h = words(QRect(column, y, w - column, 0), l.value, ink);
                }
                y += qMax(h, fm.height()) + 7;
            }
        }
        return y;
    }
};

void RemotePreview::setStrip(QWidget* strip)
{
    auto* top = new QHBoxLayout;
    top->setContentsMargins(10, 3, 10, 0);
    top->addWidget(strip);
    static_cast<QVBoxLayout*>(layout())->insertLayout(0, top);
}

RemotePreview::RemotePreview(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("detailsPane"));
    setAttribute(Qt::WA_StyledBackground);
    auto* whole = new QVBoxLayout(this);
    whole->setContentsMargins(0, 0, 0, 0);
    m_area = new ScrollArea;
    m_area->setWidgetResizable(true);
    m_area->setFrameShape(QFrame::NoFrame);
    m_area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_area->setFocusPolicy(Qt::NoFocus);
    whole->addWidget(m_area);
    auto* all = new CardColumn;   // (scrolls only below the least height)
    auto* v = new QVBoxLayout(all);
    v->setContentsMargins(18, 5, 18, 14);
    v->setSpacing(10);
    m_picture = new QLabel;
    m_picture->setAlignment(Qt::AlignCenter);
    m_picture->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);   // it follows the pane's width
    m_name = new QLabel;
    m_name->setObjectName(QStringLiteral("detailsName"));
    m_name->setWordWrap(true);
    m_name->setTextFormat(Qt::PlainText);
    m_name->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_line = new QLabel;
    m_line->setObjectName(QStringLiteral("muted"));
    m_line->setTextFormat(Qt::PlainText);
    m_line->setWordWrap(true);
    m_line->hide();
    m_commands = new QWidget;
    auto* cmd = new WrapRow(8);
    cmd->setContentsMargins(0, 2, 0, 4);
    m_commands->setLayout(cmd);
    m_open = new QPushButton(QStringLiteral("Open"));
    m_open->setObjectName(QStringLiteral("primary"));
    m_download = new QPushButton(QStringLiteral("Download"));
    m_mediaInfo = new QPushButton(QStringLiteral("Media Info…"));
    m_mediaInfo->hide();
    m_more = new ToolIcon(QStringLiteral("more"), QStringLiteral("More Commands"));
    cmd->addWidget(m_open);
    cmd->addWidget(m_download);
    cmd->addWidget(m_mediaInfo);
    cmd->addWidget(m_more);
    connect(m_mediaInfo, &QPushButton::clicked, this, &RemotePreview::mediaInfoWanted);
    connect(m_open, &QPushButton::clicked, this, &RemotePreview::openWanted);
    connect(m_download, &QPushButton::clicked, this, &RemotePreview::downloadWanted);
    connect(m_more, &QToolButton::clicked, this, [this] { emit moreWanted(m_more->mapToGlobal(QPoint(0, m_more->height()))); });
    m_media = new MediaSections;
    m_media->hide();
    m_factsTitle = new QLabel(QStringLiteral("FILE"));
    m_factsTitle->setObjectName(QStringLiteral("cardTitle"));
    m_factsTitle->hide();
    m_facts = new QLabel;
    m_facts->setWordWrap(true);
    m_facts->setTextFormat(Qt::RichText);
    m_facts->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_facts->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_message = new QLabel;
    m_message->setObjectName(QStringLiteral("muted"));
    m_message->setWordWrap(true);
    m_message->setTextFormat(Qt::PlainText);
    m_message->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_insideTitle = new QLabel(QStringLiteral("INSIDE"));
    m_insideTitle->setObjectName(QStringLiteral("cardTitle"));
    m_inside = new InsideList;
    m_inside->onOpen = [this](const QString& n) { emit insideOpened(n); };
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_text->setMinimumHeight(120);
    v->addWidget(m_picture);
    v->addWidget(m_name);
    v->addWidget(m_line);
    v->addWidget(m_message);
    v->addWidget(m_commands);
    v->addWidget(m_media);
    v->addWidget(m_factsTitle);
    v->addWidget(m_facts);
    v->addWidget(m_insideTitle);
    v->addWidget(m_inside);
    v->addWidget(m_text, 1);
    v->addStretch(0);
    m_area->setWidget(all);
    m_area->viewport()->installEventFilter(this);   // its size, also when the scroll bar comes and goes
    setMinimumWidth(230);
    showMessage(QStringLiteral("Choose a file to see it here."));
}

void RemotePreview::showMessage(const QString& text, const QString& title, const QString& line)
{
    m_image = QPixmap();
    m_nameText.clear();
    m_factList.clear();
    m_message->setText(text);
    m_message->show();
    m_played = false;
    for (QWidget* w : QList<QWidget*>{m_picture, m_name, m_line, m_commands, m_media, m_factsTitle, m_facts, m_insideTitle, m_inside, m_text}) w->hide();
    m_message->setVisible(!text.isEmpty());
    if (!title.isEmpty()) {                          // several: a head as one alone has it
        m_name->setText(title);
        m_name->setToolTip(QString());
        m_name->show();
        m_line->setText(line);
        m_line->setVisible(!line.isEmpty());
    }
    m_text->clear();
    m_inside->items.clear();
}

void RemotePreview::showItem(const core::RemoteEntry& e, const QString& name, const QStringList& chips, const Facts& facts)
{
    const bool other = name != m_nameText;
    m_image = QPixmap();
    m_entry = e;
    m_nameText = name;
    m_name->setText(core::fmt::breakable(name));
    m_message->hide();
    m_line->setText(chips.join(QStringLiteral(", ")));
    m_factsTitle->setText(e.isDir ? QStringLiteral("FOLDER") : QStringLiteral("FILE"));
    m_factList = facts;
    m_played = false;
    m_hasPicture = true;
    m_name->setToolTip(QString());
    m_mediaInfo->hide();
    m_download->show();
    const core::files::Kind kind = core::files::kindOf(e);
    const bool plays = !e.isDir && (kind == core::files::Kind::Video || kind == core::files::Kind::Music);
    m_open->setText(plays ? QStringLiteral("Play") : QStringLiteral("Open"));
    signPlay();
    m_open->setVisible(e.isDir || plays);
    m_download->setObjectName(e.isDir || plays ? QString() : QStringLiteral("primary"));   // a file's first command
    m_download->style()->unpolish(m_download);
    m_download->style()->polish(m_download);
    writeFacts();
    for (QWidget* w : QList<QWidget*>{m_picture, m_name, m_line, m_factsTitle, m_facts}) w->show();
    for (QWidget* w : QList<QWidget*>{m_media, m_insideTitle, m_inside, m_text}) w->hide();
    m_inside->items.clear();
    m_text->clear();
    if (other) m_area->verticalScrollBar()->setValue(0);
    placePicture();
}

void RemotePreview::showPlayed(const QString& title, const QString& line, bool picture)
{
    m_played = true;
    m_hasPicture = picture;
    m_name->setText(core::fmt::breakable(title));
    m_name->setToolTip(title == m_nameText ? QString() : m_nameText);
    m_line->setText(line);
    m_line->show();
    m_factsTitle->hide();
    m_download->hide();                                            // (it is behind the "…")
    m_mediaInfo->show();
    // Until it is known what is in it, nothing is written that would move down then.
    m_facts->hide();
    m_picture->setVisible(picture);
    placePicture();
}

void RemotePreview::setMedia(const media::Info& i, const QString& line)
{
    if (!m_played) return;
    m_line->setText(line);
    m_media->set(i);
    m_media->show();
    writeFacts();
    m_factsTitle->show();
    m_facts->show();
}

bool RemotePreview::showsMedia() const { return m_played && !m_media->isHidden() && !m_media->sections.isEmpty(); }

void RemotePreview::setCommands(bool on)
{
    m_commands->setVisible(on && !m_nameText.isEmpty());
    for (QWidget* w : QList<QWidget*>{m_open, m_download, m_mediaInfo, m_more}) w->setEnabled(on);
}

void RemotePreview::offerDownload()
{
    m_open->hide();
    m_mediaInfo->hide();
    m_download->show();
    m_download->setObjectName(QStringLiteral("primary"));
    m_download->style()->unpolish(m_download);
    m_download->style()->polish(m_download);
    for (QWidget* w : QList<QWidget*>{m_download, m_more}) w->setEnabled(true);
    m_commands->show();
}

void RemotePreview::setImage(const QPixmap& img)
{
    if (img.isNull() && m_image.isNull()) return;
    m_image = img;
    if (m_played && !m_hasPicture && !img.isNull()) {
        m_hasPicture = true;
        m_picture->show();
    }
    placePicture();
}

// The picture as wide as the pane allows and at most a third higher than wide; an icon on a card while there is none.
void RemotePreview::placePicture()
{
    if (m_nameText.isEmpty()) return;
    const int w = qMax(80, m_area->viewport()->width() - 36);
    const qreal dpr = devicePixelRatioF();
    // A low window: the facts stay in sight.
    const int most = qBound(90, qMin(w * 4 / 3, m_area->viewport()->height() * 7 / 20), 420);
    QSizeF s(w, 0);
    if (m_image.isNull()) {
        s = QSizeF(w, qMin(most, 130));
    } else {
        s = QSizeF(m_image.size()).scaled(QSizeF(w, most), Qt::KeepAspectRatio);
        // A small picture isn't blown up; the copy of a list's row (96 high) stands in for the large one until that is here,
        // in its size, so nothing below it moves then.
        if (s.height() > m_image.height() * 1.5 && m_image.height() != 96) s = QSizeF(m_image.size()) * 1.5;
    }
    QPixmap pm((s * dpr).toSize().expandedTo(QSize(1, 1)));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        p.setPen(Qt::NoPen);
        const QRectF r(QPointF(0, 0), s);
        if (m_image.isNull()) {
            p.setBrush(fileviews::hoverColor(window()->palette()));
            p.drawRoundedRect(r, 10, 10);
            const files::Kind k = files::kindOf(m_entry);
            icons::paint(&p, icons::nameOf(k), QRectF(r.center().x() - 26, r.center().y() - 26, 52, 52), icons::colorOf(k, window()->palette()), k == files::Kind::Folder);
        } else {
            QBrush b(m_image);
            QTransform t;
            t.scale(s.width() / m_image.width(), s.height() / m_image.height());
            b.setTransform(t);
            p.setBrush(b);
            p.drawRoundedRect(r, 10, 10);
        }
    }
    m_picture->setPixmap(pm);
    m_picture->setFixedHeight(int(s.height()) + 1);
}

void RemotePreview::signPlay()
{
    const themes::Theme* t = themes::now();
    QIcon sign;
    if (t && m_open->text() == QLatin1String("Play")) {
        constexpr int kWide = 21, kSign = 15;                  // (a button keeps only 4 px between a sign and its word)
        QPixmap pm(QSize(kWide, kSign) * devicePixelRatioF());
        pm.setDevicePixelRatio(devicePixelRatioF());
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        icons::paint(&p, QStringLiteral("play"), QRectF(0, 0, kSign, kSign), QColor(t->c(QStringLiteral("accent_text"))));
        p.end();
        m_open->setIconSize(QSize(kWide, kSign));
        sign.addPixmap(pm);
    }
    m_open->setIcon(sign);
}

void RemotePreview::writeFacts()
{
    const QString muted = window()->palette().color(QPalette::PlaceholderText).name();
    // Under a film's sections the values begin where theirs do.
    const QString wide = m_played && !m_media->sections.isEmpty() ? QStringLiteral(" width='%1'").arg(m_media->column(qMax(80, m_area->viewport()->width() - 36))) : QString();
    QString html = QStringLiteral("<table cellspacing='0' cellpadding='0'>");
    for (const auto& [label, value] : std::as_const(m_factList)) {
        if (label == QLatin1String("Size") && (m_played || m_line->text().contains(value))) continue;      // the line under the name has it
        const QString shown = value.contains(QLatin1Char('/')) ? core::fmt::breakable(value) : value;   // a path goes on in the next line
        html += QStringLiteral("<tr><td%4 style='color:%1; padding-right:%5px; padding-bottom:7px; white-space:nowrap'>%2</td><td style='padding-bottom:7px'>%3</td></tr>")
                    .arg(muted, label.toHtmlEscaped(), shown.toHtmlEscaped(), wide, wide.isEmpty() ? QStringLiteral("14") : QStringLiteral("0"));
    }
    m_facts->setText(html + QStringLiteral("</table>"));
}

void RemotePreview::addChip(const QString& text)
{
    if (!m_line->text().contains(text)) m_line->setText(m_line->text().isEmpty() ? text : m_line->text() + QStringLiteral(", ") + text);
    writeFacts();                                                  // (its size isn't said twice)
}

void RemotePreview::addFacts(const Facts& facts, int at)
{
    for (const auto& f : facts) {
        bool had = false;
        for (auto& x : m_factList)
            if (x.first == f.first) {
                x.second = f.second;
                had = true;
            }
        if (had) continue;
        if (at >= 0 && at <= m_factList.size()) m_factList.insert(at++, f);
        else m_factList << f;
    }
    writeFacts();
}

void RemotePreview::setInside(const QList<core::RemoteEntry>& first, int more)
{
    if (m_nameText.isEmpty()) return;                          // (an answer about what isn't shown any more)
    m_inside->items = first;
    m_inside->more = more;
    m_inside->updateGeometry();
    m_insideTitle->setVisible(!first.isEmpty());
    m_inside->setVisible(!first.isEmpty());
    m_inside->update();
}

void RemotePreview::setText(const QString& text)
{
    if (m_nameText.isEmpty()) return;
    m_text->setPlainText(text);
    m_text->show();
}

QString RemotePreview::fact(const QString& label) const
{
    for (const auto& f : m_factList)
        if (f.first == label) return f.second;
    return {};
}

QStringList RemotePreview::insideNames() const
{
    QStringList l;
    for (const core::RemoteEntry& e : std::as_const(m_inside->items)) l << e.name;
    return l;
}

bool RemotePreview::showsText() const { return !m_text->isHidden() && !m_text->toPlainText().isEmpty(); }

bool RemotePreview::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() == QEvent::Resize) placePicture();
    return QWidget::eventFilter(o, e);
}

void RemotePreview::changeEvent(QEvent* e)
{
    QWidget::changeEvent(e);
    if ((e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) && !m_nameText.isEmpty()) {
        QTimer::singleShot(0, this, [this] {   // the window's own colors can be the last to change
            writeFacts();
            placePicture();
            signPlay();
        });
    }
}
