#include "GuidePage.h"

#include "AppData.h"
#include "FileIcons.h"
#include "FilesChrome.h"
#include "GuideParts.h"
#include "MenuHelp.h"
#include "core/MakeRoom.h"
#include "SchedulerName.h"
#include "ScrollArea.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

using namespace core::guide;

namespace {

constexpr int kWide = 1120;          // the first view's width at most
constexpr int kText = 720;           // an article's
constexpr int kTocWidth = 200;
constexpr int kIdRole = Qt::UserRole + 1;

// Says when its size changed.
class Area : public QWidget {
public:
    std::function<void()> resized;

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QWidget::resizeEvent(e);
        if (resized) resized();
    }
};

// Out at once, not only with the next round of events: what's put in its place would be found beside it.
void clear(QLayout* l)
{
    while (QLayoutItem* i = l->takeAt(0)) {
        if (QWidget* w = i->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        if (QLayout* in = i->layout()) clear(in);
        delete i;
    }
}

QScrollArea* scrollArea(QWidget* in)
{
    auto* a = new ScrollArea;
    a->setObjectName(QStringLiteral("guideScroll"));
    a->setFrameShape(QFrame::NoFrame);
    a->setWidgetResizable(true);
    a->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // The scroll bar's room is there without the bar too, so the page doesn't move aside when it gets longer or shorter.
    // With nothing to scroll the bar is off, and then it can't be seen.
    a->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    QScrollBar* bar = a->verticalScrollBar();
    bar->setEnabled(false);
    QObject::connect(bar, &QScrollBar::rangeChanged, bar, [bar](int least, int most) { bar->setEnabled(most > least); });
    in->setObjectName(QStringLiteral("guideIn"));
    a->setWidget(in);
    return a;
}

QString openText(const QString& page)
{
    static const QHash<QString, QString> t{{QStringLiteral("youtube"), QStringLiteral("Open YouTube")},     {QStringLiteral("torrents"), QStringLiteral("Open Torrents")},
                                           {QStringLiteral("staging"), QStringLiteral("Open Staging")},     {QStringLiteral("transfer"), QStringLiteral("Open Transfer")},
                                           {QStringLiteral("server"), QStringLiteral("Open Files")},        {QStringLiteral("console"), QStringLiteral("Open the Console")},
                                           {QStringLiteral("network"), QStringLiteral("Open Network")},     {QStringLiteral("tailscale"), QStringLiteral("Open Tailscale")},
                                           {QStringLiteral("docker"), QStringLiteral("Open Docker")},       {QStringLiteral("overview"), QStringLiteral("Open the Overview")},
                                           {QStringLiteral("vpn"), QStringLiteral("Open VPN")},             {QStringLiteral("jellyfin"), QStringLiteral("Open Jellyfin")},
                                           {QStringLiteral("librarycheck"), QStringLiteral("Open Media Inspection")},
                                           {QStringLiteral("space"), QStringLiteral("Open Storage Analyzer")},
                                           {QStringLiteral("room"), QStringLiteral("Open %1").arg(QLatin1String(core::room::kPageTitle))},
                                           {QStringLiteral("scheduler"), QStringLiteral("Open %1").arg(QString::fromUtf8(kSchedulerTitle))},
                                           {QStringLiteral("backup"), QStringLiteral("Open Server Config Backup")}};
    return t.value(page);
}

QString minutes(const Article& a) { return a.minutes == 1 ? QStringLiteral("1 minute") : QStringLiteral("%1 minutes").arg(a.minutes); }

}  // namespace

GuidePage::GuidePage(Settings& s, QWidget* parent) : Page(parent), m_s(s), m_guide(guide(Device::Pc))
{
    setObjectName(QStringLiteral("guidePage"));
    setProperty("thin", true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_stack = new QStackedWidget;
    v->addWidget(m_stack);
    buildHome();
    buildReader();

    m_menu = new QMenu(QStringLiteral("&Guide"), this);
    QAction* back = m_menu->addAction(QStringLiteral("&Back"), this, &GuidePage::goBack);
    back->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    QAction* forward = m_menu->addAction(QStringLiteral("&Forward"), this, &GuidePage::goForward);
    forward->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    QAction* all = m_menu->addAction(QStringLiteral("&All Topics"), this, &GuidePage::showHome);
    all->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Home));
    connect(m_menu, &QMenu::aboutToShow, this, [this, back, forward, all] {
        menus::setAvailable(back, !m_before.isEmpty(), QStringLiteral("Nothing was open before this."));
        menus::setAvailable(forward, !m_after.isEmpty(), QStringLiteral("Nothing to go forward to: go Back first."));
        menus::setAvailable(all, !m_article.isEmpty(), QStringLiteral("They're shown already."));
    });

    // While the page is open: a step done elsewhere (signed in, connected) gets its tick.
    m_lookAgain.setInterval(2000);
    connect(&m_lookAgain, &QTimer::timeout, this, &GuidePage::look);
}

// ---- The first view ----------------------------------------------------------------------------------------------

void GuidePage::buildHome()
{
    auto* in = new Area;
    m_homeIn = in;
    in->resized = [this] { arrangeHome(); };
    const auto label = [in](const QString& text, const char* name) {
        auto* l = new QLabel(text, in);
        l->setObjectName(QLatin1String(name));
        return l;
    };
    m_question = label(QStringLiteral("What do you want to do?"), "guideTitle");
    m_question->setAlignment(Qt::AlignHCenter);
    m_question->setWordWrap(true);
    m_homeSearch = new SearchBox(in);
    m_homeSearch->setObjectName(QStringLiteral("guideSearch"));
    m_homeSearch->setPlaceholderText(QStringLiteral("Search the Guide"));
    m_startHead = label(m_guide.groups.isEmpty() ? QString() : m_guide.groups.first().name, "guideHeading");
    m_topicsHead = label(QStringLiteral("All Topics"), "guideHeading");
    m_problemsHead = label(QStringLiteral("Something's Not Working?"), "guideHeading");
    if (!m_guide.groups.isEmpty())
        for (const QString& id : m_guide.groups.first().articles) {
            auto* b = new GuideButton(GuideButton::Card, in);
            connect(b, &QAbstractButton::clicked, this, [this, id] { showArticle(id); });
            m_cards << b;
        }
    for (int i = 1; i + 1 < m_guide.groups.size(); ++i) {
        const Group& g = m_guide.groups.at(i);
        auto* b = new GuideButton(GuideButton::Topic, in);
        b->set(g.name, g.info, {}, g.icon);
        connect(b, &QAbstractButton::clicked, this, [this, id = g.articles.first()] { showArticle(id); });
        m_topics << b;
    }
    for (const Problem& p : m_guide.problems) {
        auto* b = new GuideButton(GuideButton::Row, in);
        b->set(p.text);
        connect(b, &QAbstractButton::clicked, this, [this, p] { showArticle(p.article, p.part); });
        m_problems << b;
    }
    m_homeResults = new QWidget(in);
    m_homeResults->hide();
    m_homeResultsIn = new QVBoxLayout(m_homeResults);
    m_homeResultsIn->setContentsMargins(0, 0, 0, 0);
    m_homeResultsIn->setSpacing(2);
    m_home = scrollArea(in);
    m_stack->addWidget(m_home);

    connect(m_homeSearch, &QLineEdit::textChanged, this, [this](const QString& t) {
        showResults(t, m_homeResultsIn, true);
        arrangeHome();
    });
    connect(m_homeSearch, &QLineEdit::returnPressed, this, [this] { openResult(m_homeResultsIn); });
    m_homeSearch->installEventFilter(this);
    fillHome();
}

void GuidePage::fillHome()
{
    if (m_guide.groups.isEmpty()) return;
    const QStringList& ids = m_guide.groups.first().articles;
    for (int i = 0; i < m_cards.size(); ++i) {
        const Article* a = m_guide.find(ids.at(i));
        const int all = a->stepCount(), done = stepsDone(*a);
        QString foot = minutes(*a) + QStringLiteral(", %1 steps").arg(all);
        if (done == all) foot = QStringLiteral("Done");
        else if (done > 0) foot += QStringLiteral(", %1 done").arg(done);
        m_cards.at(i)->set(a->name, a->info, foot, a->id);
    }
    arrangeHome();
}

void GuidePage::arrangeHome()
{
    const int full = m_homeIn->width();
    if (full < 50) return;
    const int w = qMin(kWide, full - 48), x = (full - w) / 2;
    int y = 30;
    m_question->setGeometry(x, y, w, m_question->heightForWidth(w));
    y += m_question->height() + 14;
    const int searchW = qMin(620, w);
    m_homeSearch->setGeometry((full - searchW) / 2, y, searchW, 46);
    y += 46 + 26;

    const bool searching = !m_homeSearch->text().trimmed().isEmpty();
    for (QWidget* b : std::initializer_list<QWidget*>{m_startHead, m_topicsHead, m_problemsHead}) b->setVisible(!searching);
    for (const auto& l : {m_cards, m_topics, m_problems})
        for (GuideButton* b : l) b->setVisible(!searching);
    m_homeResults->setVisible(searching);
    if (searching) {
        const int rw = qMin(kText, w);
        m_homeResultsIn->activate();
        const int h = m_homeResultsIn->hasHeightForWidth() ? m_homeResultsIn->heightForWidth(rw) : m_homeResultsIn->sizeHint().height();
        m_homeResults->setGeometry((full - rw) / 2, y - 8, rw, h);
        m_homeIn->setMinimumHeight(y + h + 24);
        return;
    }
    const auto head = [&](QLabel* l, int hx, int hy, int hw) {
        l->setGeometry(hx, hy, hw, l->sizeHint().height());
        return hy + l->height() + 11;
    };
    y = head(m_startHead, x, y, w);
    // Three cards beside each other, or one under the other
    const int n = int(m_cards.size()), columns = w >= 640 ? qMax(1, n) : 1, gap = 16, cw = (w - gap * (columns - 1)) / columns;
    int tall = 0;
    for (GuideButton* b : std::as_const(m_cards)) tall = qMax(tall, b->heightForWidth(cw));
    for (int i = 0; i < n; ++i) m_cards.at(i)->setGeometry(x + (i % columns) * (cw + gap), y + (i / columns) * (tall + gap), cw, tall);
    y += ((n + columns - 1) / columns) * (tall + gap) + 14;

    // The topics, and beside them (or under them) what isn't working
    const bool beside = w >= 860;
    const int pw = beside ? qMin(440, int(w * 0.4)) : w, tw = beside ? w - pw - 40 : w;
    int ty = head(m_topicsHead, x, y, tw);
    const int tc = tw >= 430 ? 2 : 1, bw = qMin(tw / tc, 300);
    for (int i = 0; i < m_topics.size(); i += tc) {
        int h = 0;
        for (int c = 0; c < tc && i + c < m_topics.size(); ++c) h = qMax(h, m_topics.at(i + c)->heightForWidth(bw - 8));
        for (int c = 0; c < tc && i + c < m_topics.size(); ++c) m_topics.at(i + c)->setGeometry(x - 10 + c * bw, ty, bw - 8, h);
        ty += h + 5;
    }
    const int px = beside ? x + w - pw : x;
    int py = head(m_problemsHead, px, beside ? y : ty + 18, pw);
    for (GuideButton* b : std::as_const(m_problems)) {
        const int h = b->heightForWidth(pw);
        b->setGeometry(px, py, pw, h);
        py += h;
    }
    m_homeIn->setMinimumHeight(qMax(ty, py) + 26);
}

// ---- An article --------------------------------------------------------------------------------------------------

void GuidePage::buildReader()
{
    m_reader = new QWidget;
    auto* h = new QHBoxLayout(m_reader);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);

    m_side = new QFrame;
    m_side->setObjectName(QStringLiteral("guideSide"));
    m_side->setFixedWidth(268);
    auto* sv = new QVBoxLayout(m_side);
    sv->setContentsMargins(14, 18, 14, 0);
    sv->setSpacing(10);
    m_sideSearch = new SearchBox;
    m_sideSearch->setObjectName(QStringLiteral("guideSearch"));
    m_sideSearch->setPlaceholderText(QStringLiteral("Search the Guide"));
    sv->addWidget(m_sideSearch);
    m_contents = new QListWidget;
    m_contents->setObjectName(QStringLiteral("guideContents"));
    m_contents->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_contents->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_contents->setTextElideMode(Qt::ElideRight);
    sv->addWidget(m_contents, 1);
    auto* results = new QWidget;
    m_sideResultsIn = new QVBoxLayout(results);
    m_sideResultsIn->setContentsMargins(0, 0, 0, 12);
    m_sideResultsIn->setSpacing(2);
    m_sideResults = scrollArea(results);
    m_sideResults->hide();
    sv->addWidget(m_sideResults, 1);
    h->addWidget(m_side);

    auto* page = new Area;
    page->resized = [this] { placeToc(); };
    m_scroll = scrollArea(page);
    m_page = page;
    auto* right = new QVBoxLayout;
    right->setSpacing(0);
    h->addLayout(right, 1);
    // The way back stays in view, however far the article was scrolled.
    m_bar = new QFrame;
    m_bar->setObjectName(QStringLiteral("guideBar"));
    auto* bar = new QHBoxLayout(m_bar);
    bar->setSpacing(2);
    m_backButton = new ToolIcon(QStringLiteral("back"), QStringLiteral("Back (Alt+Left)"));
    m_forwardButton = new ToolIcon(QStringLiteral("forward"), QStringLiteral("Forward (Alt+Right)"));
    connect(m_backButton, &QToolButton::clicked, this, &GuidePage::goBack);
    connect(m_forwardButton, &QToolButton::clicked, this, &GuidePage::goForward);
    m_crumb = new QLabel;
    m_crumb->setObjectName(QStringLiteral("muted"));
    m_crumb->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
    connect(m_crumb, &QLabel::linkActivated, this, &GuidePage::go);
    bar->addWidget(m_backButton);
    bar->addWidget(m_forwardButton);
    bar->addSpacing(8);
    bar->addWidget(m_crumb, 1);
    right->addWidget(m_bar);
    right->addWidget(m_scroll, 1);
    m_toc = new QWidget(m_scroll);
    m_toc->setObjectName(QStringLiteral("guideIn"));
    m_tocIn = new QVBoxLayout(m_toc);
    m_tocIn->setContentsMargins(0, 0, 0, 0);
    m_tocIn->setSpacing(0);
    m_stack->addWidget(m_reader);
    fillContents();

    connect(m_contents, &QListWidget::itemClicked, this, [this](QListWidgetItem* i) {
        if (!i->data(kIdRole).toString().isEmpty()) showArticle(i->data(kIdRole).toString());
    });
    connect(m_contents, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) {
        if (!i->data(kIdRole).toString().isEmpty()) showArticle(i->data(kIdRole).toString());
    });
    connect(m_sideSearch, &QLineEdit::textChanged, this, [this](const QString& t) {
        const bool on = !t.trimmed().isEmpty();
        showResults(t, m_sideResultsIn, false);
        m_contents->setVisible(!on);
        m_sideResults->setVisible(on);
    });
    connect(m_sideSearch, &QLineEdit::returnPressed, this, [this] { openResult(m_sideResultsIn); });
    m_sideSearch->installEventFilter(this);
    connect(m_scroll->verticalScrollBar(), &QScrollBar::valueChanged, this, &GuidePage::markHere);
}

void GuidePage::fillContents()
{
    for (const Group& g : m_guide.groups) {
        auto* head = new QListWidgetItem(g.name.toUpper(), m_contents);
        head->setFlags(Qt::NoItemFlags);
        QFont f = font();
        f.setPointSizeF(8.5);
        f.setWeight(QFont::Bold);
        head->setFont(f);
        head->setSizeHint(QSize(60, m_contents->count() == 1 ? 26 : 40));
        head->setTextAlignment(Qt::AlignLeft | Qt::AlignBottom);
        for (const QString& id : g.articles) {
            auto* i = new QListWidgetItem(m_guide.find(id)->name, m_contents);
            i->setData(kIdRole, id);
            i->setToolTip(m_guide.find(id)->title);
            i->setSizeHint(QSize(60, 32));
        }
    }
}

QLabel* GuidePage::words(const QString& text, const char* name)
{
    auto* l = new QLabel(guideparts::html(text, window()->palette()));
    l->setObjectName(QLatin1String(name));
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    connect(l, &QLabel::linkActivated, this, &GuidePage::go);
    return l;
}

void GuidePage::addBlocks(QVBoxLayout* to, const QList<Block>& blocks, bool now)
{
    QHBoxLayout* buttons = nullptr;
    const auto button = [&](const QString& text, std::function<void()> run) {
        auto* b = new QPushButton(text);
        if (now && !buttons) b->setObjectName(QStringLiteral("primary"));
        connect(b, &QPushButton::clicked, this, run);
        if (!buttons) {
            buttons = new QHBoxLayout;
            buttons->setSpacing(10);
            buttons->addStretch(1);
            to->addLayout(buttons);
        }
        buttons->insertWidget(buttons->count() - 1, b);
    };
    for (const Block& b : blocks) {
        switch (b.kind) {
        case Block::Open:
            if (!openText(b.text).isEmpty()) button(openText(b.text), [this, key = b.text] { emit pageWanted(key); });
            continue;
        case Block::Web:
            button(b.label, [url = b.text] { QDesktopServices::openUrl(QUrl(url)); });
            continue;
        case Block::Command:
        case Block::Copy: {
            auto* c = new CommandBox(b.text, b.kind == Block::Command);
            connect(c, &CommandBox::consoleWanted, this, &GuidePage::consoleWanted);
            to->addWidget(c);
            break;
        }
        case Block::Note:
        case Block::Tip:
        case Block::Important: {
            auto* n = new NoteBox(b.kind, b.text, window()->palette());
            connect(n, &NoteBox::linkActivated, this, &GuidePage::go);
            to->addWidget(n);
            break;
        }
        case Block::Bullet: {
            auto* row = new QHBoxLayout;
            row->setSpacing(10);
            row->addWidget(words(QStringLiteral("•")), 0, Qt::AlignTop);
            row->addWidget(words(b.text), 1);
            to->addLayout(row);
            break;
        }
        case Block::Text: to->addWidget(words(b.text)); break;
        }
        buttons = nullptr;
    }
}

void GuidePage::fillReader(const QString& part, int scroll)
{
    const Article* a = m_guide.find(m_article);
    if (!a) return;
    m_heads.clear();
    m_tocLines.clear();
    clear(m_tocIn);
    if (QLayout* old = m_page->layout()) {
        clear(old);
        delete old;
    }
    const QPalette pal = window()->palette();
    m_filledFor = pal.cacheKey();
    auto* sides = new QHBoxLayout(m_page);
    sides->setSpacing(0);
    auto* column = new QWidget;
    column->setObjectName(QStringLiteral("guideIn"));
    column->setMaximumWidth(kText);
    sides->addStretch(1);
    sides->addWidget(column, 1000);
    sides->addStretch(1);
    auto* v = new QVBoxLayout(column);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    const QString link = guideparts::link(pal).name();
    m_crumb->setText(QStringLiteral("<a href=\"guide:\" style=\"color:%1; text-decoration:none;\">Guide</a> › %2").arg(link, a->group.toHtmlEscaped()));
    updateArrows();
    auto* title = new QLabel(a->title);
    title->setObjectName(QStringLiteral("guideTitle"));
    title->setWordWrap(true);
    v->addWidget(title);
    v->addSpacing(8);
    v->addWidget(words(a->intro, "guideLead"));
    v->addSpacing(12);

    const int all = a->stepCount(), done = stepsDone(*a);
    QStringList chips{minutes(*a), a->pc && a->phone ? QStringLiteral("PC and phone") : a->id.startsWith(QLatin1String("phone")) ? QStringLiteral("Phone") : QStringLiteral("PC")};
    chips += a->chips;
    if (done > 0) chips << (done == all ? QStringLiteral("Done") : QStringLiteral("%1 of %2 steps done").arg(done).arg(all));
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    for (const QString& c : std::as_const(chips)) {
        auto* l = new QLabel(c);
        l->setObjectName(QStringLiteral("chip"));
        row->addWidget(l);
    }
    row->addStretch(1);
    v->addLayout(row);

    const auto heading = [&](const QString& text, const char* name, int above) {
        v->addSpacing(above);
        auto* l = new QLabel(text);
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        v->addWidget(l);
        m_heads.insert(text, l);
        return l;
    };
    const auto group = [&](int above) {
        auto* g = new QVBoxLayout;
        g->setSpacing(10);
        v->addSpacing(above);
        v->addLayout(g);
        return g;
    };
    const auto line = [&] {
        v->addSpacing(18);
        auto* l = new QFrame;
        l->setObjectName(QStringLiteral("fileLine"));
        l->setFixedHeight(1);
        v->addWidget(l);
    };
    auto* tocHead = new QLabel(QStringLiteral("On This Page"));
    tocHead->setObjectName(QStringLiteral("value"));
    m_tocIn->addWidget(tocHead);
    m_tocIn->addSpacing(9);
    const auto inToc = [&](const QString& text, QWidget* at) {
        auto* b = new GuideButton(GuideButton::Heading);
        b->set(text);
        m_tocIn->addWidget(b);
        m_tocLines << qMakePair(b, at);
        connect(b, &QAbstractButton::clicked, this, [this, at, line = int(m_tocLines.size()) - 1] {
            m_scroll->verticalScrollBar()->setValue(at->mapTo(m_page, QPoint()).y() - 22);
            m_tocClicked = line;                       // near the end the page can't go as far as the heading
            m_tocAt = m_scroll->verticalScrollBar()->value();
            markHere();
        });
    };

    if (!a->blocks.isEmpty()) addBlocks(group(22), a->blocks, false);
    for (const Section& s : a->sections) {
        if (s.kind == Section::Plain) {
            inToc(s.title, heading(s.title, "guideStep", 24));
            addBlocks(group(6), s.blocks, false);
            if (&s != &a->sections.last()) line();
            continue;
        }
        inToc(s.title, heading(s.title, "guideHeading", 28));
        if (s.kind == Section::Before) {
            auto* g = group(12);
            for (const Block& b : s.blocks) {
                if (b.kind != Block::Bullet) {
                    addBlocks(g, {b}, false);
                    continue;
                }
                auto* r = new QHBoxLayout;
                r->setSpacing(11);
                auto* tick = new QLabel;
                tick->setPixmap(icons::pixmap(QStringLiteral("check"), guideparts::good(pal), 16, devicePixelRatioF()));
                tick->setContentsMargins(0, 3, 0, 0);
                r->addWidget(tick, 0, Qt::AlignTop);
                r->addWidget(words(b.text), 1);
                g->addLayout(r);
            }
        } else if (s.kind == Section::Steps) {
            bool nowFound = false;
            for (int i = 0; i < s.parts.size(); ++i) {
                const Part& p = s.parts.at(i);
                const QString seen = stateOf(p);
                const bool isDone = !seen.isEmpty() || isTicked(*a, p), now = !isDone && !nowFound;
                nowFound = nowFound || now;
                v->addSpacing(i ? 26 : 14);
                auto* r = new QHBoxLayout;
                r->setSpacing(16);
                auto* mark = new StepMark(i + 1, isDone ? StepMark::Done : now ? StepMark::Now : StepMark::Later, !seen.isEmpty());
                r->addWidget(mark, 0, Qt::AlignTop);
                if (seen.isEmpty())
                    connect(mark, &QAbstractButton::clicked, this, [this, isDone, p] {
                        if (const Article* open = m_guide.find(m_article)) tick(*open, p, !isDone);
                    });
                auto* in = new QVBoxLayout;
                in->setSpacing(9);
                in->setContentsMargins(0, 4, 0, 0);
                r->addLayout(in, 1);
                v->addLayout(r);
                auto* name = new QLabel(p.title);
                name->setObjectName(QStringLiteral("guideStep"));
                name->setWordWrap(true);
                in->addWidget(name);
                m_heads.insert(p.title, name);
                const bool open = !isDone || m_unfolded.contains(p.title);
                if (isDone) {
                    // Done: one line, and the rest on a click
                    auto* l = words(QStringLiteral("Done. ") + seen);
                    l->setText(l->text().replace(QStringLiteral("</div>"), QStringLiteral(" <a href=\"step:%1\" style=\"color:%2; text-decoration:none;\">%3</a></div>")
                                                                               .arg(QString::number(i), link, open ? QStringLiteral("Hide") : QStringLiteral("Show How"))));
                    in->addWidget(l);
                }
                if (open) addBlocks(in, p.blocks, now);
            }
        } else if (s.kind == Section::Trouble) {
            for (const Part& p : s.parts) {
                heading(p.title, "guideStep", &p == &s.parts.first() ? 14 : 18);
                addBlocks(group(6), p.blocks, false);
                if (&p != &s.parts.last()) line();
            }
        } else {
            v->addSpacing(4);
            for (const QString& id : s.links) {
                auto* b = new GuideButton(GuideButton::Row);
                b->set(m_guide.find(id)->name);
                connect(b, &QAbstractButton::clicked, this, [this, id] { showArticle(id); });
                v->addWidget(b);
            }
        }
    }
    v->addSpacing(48);
    v->addStretch(1);
    // A step that's reached from a search, or the place that was left. Once the texts have their heights.
    const auto there = [this, part, scroll, id = m_article] {
        if (id != m_article) return;
        QWidget* at = part.isEmpty() ? nullptr : m_heads.value(part);
        m_scroll->verticalScrollBar()->setValue(at ? at->mapTo(m_page, QPoint()).y() - 22 : qMax(0, scroll));
        markHere();
    };
    // Now, not with the next round of events: only what's shown has its fonts and heights.
    column->show();
    for (QWidget* w : m_toc->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) w->show();
    placeToc();
    m_page->layout()->activate();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);     // from the texts up to the scroll area, so that there's a place to go to
    there();
    if (!isVisible()) QTimer::singleShot(0, this, there);     // the page is about to be shown, and gets its size only then
}

// On This Page stands beside the article where there's room for it.
void GuidePage::placeToc()
{
    if (!m_page->layout()) return;
    const int w = m_scroll->viewport()->width(), side = w < 560 ? 20 : 36;
    const bool room = w >= kText * 0.8 + 2 * side + kTocWidth + 20 && m_tocLines.size() > 1;
    m_side->setVisible(width() >= 700);
    m_page->layout()->setContentsMargins(side, 12, room ? kTocWidth + 20 + side : side, 0);
    m_toc->setVisible(room);
    const int beside = room ? kTocWidth + 20 : 0, text = qMin(kText, w - 2 * side - beside), left = side + (w - 2 * side - beside - text) / 2;
    m_bar->layout()->setContentsMargins(qMax(4, left - 8), 14, 12, 5);         // (the arrow stands level with the text's left edge)
    if (!room) return;
    m_toc->setGeometry(left + text + 40, 18, kTocWidth, m_tocIn->hasHeightForWidth() ? m_tocIn->heightForWidth(kTocWidth) : m_tocIn->sizeHint().height());
    m_toc->raise();
}

void GuidePage::markHere()
{
    const QScrollBar* bar = m_scroll->verticalScrollBar();
    const int at = bar->value(), most = bar->maximum(), room = m_scroll->viewport()->height();
    if (m_bar->property("line").toBool() != (at > 0)) {      // a line under the bar once something is under it
        m_bar->setProperty("line", at > 0);
        m_bar->style()->unpolish(m_bar);
        m_bar->style()->polish(m_bar);
    }
    if (m_tocLines.isEmpty()) return;
    int here = 0;
    if (m_tocClicked >= 0 && m_tocClicked < m_tocLines.size() && at == m_tocAt) {
        here = m_tocClicked;
    } else {
        m_tocClicked = -1;
        // The line that is being read: near the top of the view, and down to its middle at the end of the page, where the
        // last headings don't get to the top any more.
        const double end = most > 0 ? qMin(double(at) / most, qBound(0.0, 1 - (most - at) / (room * 0.4), 1.0)) : 0;
        const int line = at + 60 + int(qMax(0.0, room * 0.5 - 60) * end);
        for (int i = 0; i < m_tocLines.size(); ++i)
            if (m_tocLines.at(i).second->mapTo(m_page, QPoint()).y() <= line) here = i;
    }
    for (int i = 0; i < m_tocLines.size(); ++i) m_tocLines.at(i).first->setHere(i == here);
}

// ---- Search ------------------------------------------------------------------------------------------------------

void GuidePage::showResults(const QString& text, QVBoxLayout* to, bool wide)
{
    clear(to);
    if (text.trimmed().isEmpty()) return;
    const QList<Found> found = search(m_guide, text);
    if (found.isEmpty()) {
        auto* l = new QLabel(QStringLiteral("Nothing about that. Try a single word, such as \"password\"."));
        l->setObjectName(QStringLiteral("muted"));
        l->setWordWrap(true);
        l->setContentsMargins(14, 8, 14, 8);
        to->addWidget(l);
    }
    for (const Found& f : found.mid(0, 20)) {
        auto* b = new GuideButton(GuideButton::Result);
        b->set(f.title, f.part == f.text ? (wide ? m_guide.find(f.article)->intro : QString()) : f.text, f.part);
        connect(b, &QAbstractButton::clicked, this, [this, f] { showArticle(f.article, f.part); });
        b->setHere(to->count() == 0);
        to->addWidget(b);
    }
    to->addStretch(1);
    for (int i = 0; i < to->count(); ++i)
        if (QWidget* w = to->itemAt(i)->widget()) w->show();
}

QList<GuideButton*> GuidePage::results(const QVBoxLayout* in)
{
    QList<GuideButton*> all;
    for (int i = 0; i < in->count(); ++i)
        if (auto* b = qobject_cast<GuideButton*>(in->itemAt(i)->widget())) all << b;
    return all;
}

void GuidePage::openResult(const QVBoxLayout* in)
{
    for (GuideButton* b : results(in))
        if (b->isHere()) return b->click();
}

bool GuidePage::eventFilter(QObject* o, QEvent* e)
{
    if (e->type() != QEvent::KeyPress || (o != m_homeSearch && o != m_sideSearch)) return Page::eventFilter(o, e);
    const int key = static_cast<QKeyEvent*>(e)->key();
    if (key != Qt::Key_Down && key != Qt::Key_Up) return false;
    const bool home = o == m_homeSearch;
    const QList<GuideButton*> all = results(home ? m_homeResultsIn : m_sideResultsIn);
    int at = 0;
    for (int i = 0; i < all.size(); ++i)
        if (all.at(i)->isHere()) at = i;
    if (all.isEmpty()) return true;
    all.at(at)->setHere(false);
    at = qBound(0, at + (key == Qt::Key_Down ? 1 : -1), int(all.size()) - 1);
    all.at(at)->setHere(true);
    (home ? m_home : m_sideResults)->ensureWidgetVisible(all.at(at), 0, 30);
    return true;
}

// ---- Going around ------------------------------------------------------------------------------------------------

GuidePage::Place GuidePage::here() const
{
    return {m_article, m_article.isEmpty() ? m_home->verticalScrollBar()->value() : m_scroll->verticalScrollBar()->value()};
}

void GuidePage::remember()
{
    m_before << here();
    if (m_before.size() > 50) m_before.removeFirst();
    m_after.clear();
}

void GuidePage::updateArrows()
{
    m_backButton->setEnabled(!m_before.isEmpty());
    m_forwardButton->setEnabled(!m_after.isEmpty());
}

void GuidePage::showHome()
{
    if (!m_article.isEmpty()) remember();
    m_article.clear();
    m_homeSearch->clear();                             // the first view, not what was searched for a while ago
    m_sideSearch->clear();
    fillHome();
    m_stack->setCurrentWidget(m_home);
    m_home->verticalScrollBar()->setValue(0);
}

void GuidePage::showArticle(const QString& id, const QString& part)
{
    if (!m_guide.find(id)) return showHome();
    if (id != m_article || m_stack->currentWidget() != m_reader) {
        remember();
        m_unfolded.clear();
    }
    m_article = id;
    m_tocClicked = -1;
    // A step that was done already is shown whole when somebody asked for just that one.
    if (!part.isEmpty() && !m_unfolded.contains(part)) m_unfolded << part;
    for (int i = 0; i < m_contents->count(); ++i)
        if (m_contents->item(i)->data(kIdRole).toString() == id) {
            m_contents->setCurrentRow(i);
            m_contents->scrollToItem(m_contents->item(i));
        }
    m_stack->setCurrentWidget(m_reader);
    fillReader(part);
    if (isVisible() && !m_sideSearch->hasFocus()) m_scroll->setFocus();
}

void GuidePage::showFor(const QString& page)
{
    const QString id = m_guide.forPage(page);
    if (id.isEmpty()) showHome();
    else showArticle(id);
}

void GuidePage::goBack() { step(m_before, m_after); }
void GuidePage::goForward() { step(m_after, m_before); }

void GuidePage::step(QList<Place>& from, QList<Place>& to)
{
    if (from.isEmpty()) return;
    const Place p = from.takeLast();
    to << here();
    if (p.article.isEmpty()) {
        m_article.clear();
        fillHome();
        m_stack->setCurrentWidget(m_home);
        m_home->verticalScrollBar()->setValue(p.scroll);
        return;
    }
    const QList<Place> before = m_before, after = m_after;
    showArticle(p.article);
    m_before = before;                                 // (that remembered the place that was left)
    m_after = after;
    fillReader(QString(), p.scroll);
}

void GuidePage::go(const QString& link)
{
    if (link == QLatin1String("guide:")) return showHome();
    if (link.startsWith(QLatin1String("guide:"))) return showArticle(link.mid(6));
    if (!link.startsWith(QLatin1String("step:"))) return;
    const Article* a = m_guide.find(m_article);
    const int i = link.mid(5).toInt();
    if (!a || i >= a->stepCount()) return;
    const QString title = a->steps()->parts.at(i).title;
    if (!m_unfolded.removeOne(title)) m_unfolded << title;
    const int at = m_scroll->verticalScrollBar()->value();
    QTimer::singleShot(0, this, [this, at] { fillReader(QString(), at); });     // not inside the clicked label's own event
}

void GuidePage::focusSearch()
{
    SearchBox* s = m_article.isEmpty() || !m_side->isVisible() ? m_homeSearch : m_sideSearch;
    if (s == m_homeSearch && !m_article.isEmpty()) showHome();
    s->setFocus();
    s->selectAll();
}

// ---- What's done -------------------------------------------------------------------------------------------------

QString GuidePage::stateOf(const Part& p) const { return p.done.isEmpty() || !m_state ? QString() : m_state(p.done); }
bool GuidePage::isTicked(const Article& a, const Part& p) const { return m_s.guideTicks.contains(a.id + QLatin1Char('/') + p.title); }

int GuidePage::stepsDone(const Article& a) const
{
    if (!a.steps()) return 0;
    const QList<Part>& l = a.steps()->parts;
    return int(std::count_if(l.begin(), l.end(), [&](const Part& p) { return isTicked(a, p) || !stateOf(p).isEmpty(); }));
}

void GuidePage::tick(const Article& a, const Part& p, bool on)
{
    const QString name = a.id + QLatin1Char('/') + p.title;
    m_s.guideTicks.removeAll(name);
    if (on) m_s.guideTicks << name;
    m_s.save(appdata::settingsFile());
    const int at = m_scroll->verticalScrollBar()->value();
    QTimer::singleShot(0, this, [this, at] { fillReader(QString(), at); });
}

void GuidePage::look()
{
    if (!m_state) return;
    QHash<QString, QString> now;
    for (const Article& a : m_guide.articles)
        if (a.steps() && (m_article.isEmpty() || a.id == m_article))
            for (const Part& p : a.steps()->parts)
                if (!p.done.isEmpty()) now.insert(p.done, m_state(p.done));
    if (now == m_known) return;
    m_known = now;
    if (m_article.isEmpty()) fillHome();
    else fillReader(QString(), m_scroll->verticalScrollBar()->value());
}

// ---- The page itself ---------------------------------------------------------------------------------------------

void GuidePage::applyLook()
{
    fillHome();
    if (!m_article.isEmpty()) fillReader(QString(), m_scroll->verticalScrollBar()->value());
}

void GuidePage::showEvent(QShowEvent* e)
{
    Page::showEvent(e);
    m_known.clear();
    look();
    // Made before the page was in its window: it had other colors then.
    if (!m_article.isEmpty() && m_filledFor != window()->palette().cacheKey()) fillReader(QString(), m_scroll->verticalScrollBar()->value());
    m_lookAgain.start();
}

void GuidePage::hideEvent(QHideEvent* e)
{
    Page::hideEvent(e);
    m_lookAgain.stop();
}

void GuidePage::resizeEvent(QResizeEvent* e)
{
    Page::resizeEvent(e);
    placeToc();
}

void GuidePage::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::BackButton) return goBack();
    if (e->button() == Qt::ForwardButton) return goForward();
    Page::mousePressEvent(e);
}
