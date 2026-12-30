#include "RemotePreview.h"

#include "Cards.h"
#include "FileIcons.h"
#include "FileViews.h"
#include "FilesChrome.h"
#include "core/FileKinds.h"
#include "core/Format.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

namespace files = core::files;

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
    m_area = new QScrollArea;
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
    m_chipRow = new QWidget;
    auto* chips = new QHBoxLayout(m_chipRow);
    chips->setContentsMargins(0, 0, 0, 0);
    chips->setSpacing(7);
    for (int i = 0; i < 3; ++i) {
        auto* c = new QLabel;
        c->setObjectName(QStringLiteral("chip"));
        c->setTextFormat(Qt::PlainText);
        c->hide();
        chips->addWidget(c);
        m_chips << c;
    }
    chips->addStretch(1);
    m_commands = new QWidget;
    auto* cmd = new QHBoxLayout(m_commands);
    cmd->setContentsMargins(0, 2, 0, 4);
    cmd->setSpacing(8);
    m_open = new QPushButton(QStringLiteral("Open"));
    m_open->setObjectName(QStringLiteral("primary"));
    m_download = new QPushButton(QStringLiteral("Download"));
    m_more = new ToolIcon(QStringLiteral("more"), QStringLiteral("More Commands"));
    cmd->addWidget(m_open);
    cmd->addWidget(m_download);
    cmd->addWidget(m_more);
    cmd->addStretch(1);
    connect(m_open, &QPushButton::clicked, this, &RemotePreview::openWanted);
    connect(m_download, &QPushButton::clicked, this, &RemotePreview::downloadWanted);
    connect(m_more, &QToolButton::clicked, this, [this] { emit moreWanted(m_more->mapToGlobal(QPoint(0, m_more->height()))); });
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
    m_insideTitle = new QLabel(QStringLiteral("Inside"));
    m_insideTitle->setObjectName(QStringLiteral("muted"));
    m_inside = new InsideList;
    m_inside->onOpen = [this](const QString& n) { emit insideOpened(n); };
    m_text = new QPlainTextEdit;
    m_text->setReadOnly(true);
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_text->setMinimumHeight(120);
    v->addWidget(m_picture);
    v->addWidget(m_name);
    v->addWidget(m_chipRow);
    v->addWidget(m_message);
    v->addWidget(m_commands);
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

void RemotePreview::showMessage(const QString& text)
{
    m_image = QPixmap();
    m_nameText.clear();
    m_factList.clear();
    m_message->setText(text);
    m_message->show();
    for (QWidget* w : QList<QWidget*>{m_picture, m_name, m_chipRow, m_commands, m_facts, m_insideTitle, m_inside, m_text}) w->hide();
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
    for (int i = 0; i < m_chips.size(); ++i) {
        m_chips.at(i)->setText(chips.value(i));
        m_chips.at(i)->setVisible(i < chips.size());
    }
    m_factList = facts;
    const core::files::Kind kind = core::files::kindOf(e);
    const bool plays = !e.isDir && (kind == core::files::Kind::Video || kind == core::files::Kind::Music);
    m_open->setText(plays ? QStringLiteral("Play") : QStringLiteral("Open"));
    m_open->setVisible(e.isDir || plays);
    m_download->setObjectName(e.isDir || plays ? QString() : QStringLiteral("primary"));   // a file's first command
    m_download->style()->unpolish(m_download);
    m_download->style()->polish(m_download);
    writeFacts();
    for (QWidget* w : QList<QWidget*>{m_picture, m_name, m_chipRow, m_facts}) w->show();
    for (QWidget* w : QList<QWidget*>{m_insideTitle, m_inside, m_text}) w->hide();
    m_inside->items.clear();
    m_text->clear();
    if (other) m_area->verticalScrollBar()->setValue(0);
    placePicture();
}

void RemotePreview::setCommands(bool on)
{
    m_commands->setVisible(on && !m_nameText.isEmpty());
    for (QWidget* w : QList<QWidget*>{m_open, m_download, m_more}) w->setEnabled(on);
}

void RemotePreview::offerDownload()
{
    m_open->hide();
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

void RemotePreview::writeFacts()
{
    const QString muted = window()->palette().color(QPalette::PlaceholderText).name();
    QString html = QStringLiteral("<table cellspacing='0' cellpadding='0'>");
    for (const auto& [label, value] : std::as_const(m_factList)) {
        const QString shown = value.contains(QLatin1Char('/')) ? core::fmt::breakable(value) : value;   // a path goes on in the next line
        html += QStringLiteral("<tr><td style='color:%1; padding-right:14px; padding-bottom:7px; white-space:nowrap'>%2</td><td style='padding-bottom:7px'>%3</td></tr>")
                    .arg(muted, label.toHtmlEscaped(), shown.toHtmlEscaped());
    }
    m_facts->setText(html + QStringLiteral("</table>"));
}

void RemotePreview::addChip(const QString& text)
{
    for (QLabel* c : std::as_const(m_chips))
        if (c->isHidden()) {
            c->setText(text);
            c->show();
            return;
        }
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
    m_inside->items = first;
    m_inside->more = more;
    m_inside->updateGeometry();
    m_insideTitle->setVisible(!first.isEmpty());
    m_inside->setVisible(!first.isEmpty());
    m_inside->update();
}

void RemotePreview::setText(const QString& text)
{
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
        });
    }
}
