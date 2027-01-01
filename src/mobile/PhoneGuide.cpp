#include "PhoneGuide.h"

#include "AndroidSystem.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>

#include <algorithm>

using namespace core::guide;

namespace {

const QString kTicks = QStringLiteral("guide_ticks");                 // "article/step's title"

QString pageButton(const QString& page)
{
    static const QHash<QString, QString> names{
        {QStringLiteral("overview"), QStringLiteral("Open the Overview")},
        {QStringLiteral("files"), QStringLiteral("Open Files")},         {QStringLiteral("configs"), QStringLiteral("Open Config Files")},
        {QStringLiteral("console"), QStringLiteral("Open the Console")}, {QStringLiteral("network"), QStringLiteral("Open Network")},
        {QStringLiteral("tailscale"), QStringLiteral("Open Tailscale")}, {QStringLiteral("docker"), QStringLiteral("Open Docker")},
        {QStringLiteral("jellyfin"), QStringLiteral("Open Jellyfin")},
        {QStringLiteral("settings"), QStringLiteral("Open Settings")},   {QStringLiteral("servers"), QStringLiteral("Open Your Servers")},
        {QStringLiteral("add-server"), QStringLiteral("Add a Server")}};
    return names.value(page);
}

QVariantMap item(const Block& b, bool have = false)
{
    const auto of = [&b](const char* kind) { return QVariantMap{{QStringLiteral("kind"), QLatin1String(kind)}, {QStringLiteral("text"), b.text}}; };
    const auto box = [&of](const char* look, const char* title) {
        QVariantMap m = of("box");
        m.insert(QStringLiteral("look"), QLatin1String(look));
        m.insert(QStringLiteral("title"), QLatin1String(title));
        return m;
    };
    QVariantMap m;
    switch (b.kind) {
    case Block::Text: return of("text");
    case Block::Bullet: return of(have ? "have" : "bullet");
    case Block::Copy:
    case Block::Command:
        m = of("command");
        m.insert(QStringLiteral("run"), b.kind == Block::Command);
        return m;
    case Block::Note: return box("note", "Note");
    case Block::Tip: return box("tip", "Tip");
    case Block::Important: return box("important", "Important");
    case Block::Open:
        m = of("open");
        m[QStringLiteral("text")] = pageButton(b.text);
        m.insert(QStringLiteral("page"), b.text);
        return m;
    case Block::Web:
        m = of("web");
        m[QStringLiteral("text")] = b.label;
        m.insert(QStringLiteral("address"), b.text);
        return m;
    }
    return m;
}

}  // namespace

PhoneGuide::PhoneGuide(PhoneStore& store, PhoneServer& server, PhoneNetwork& network, PhoneTailscale& tailscale, PhoneDocker& docker, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_network(network), m_tailscale(tailscale), m_docker(docker), m_guide(guide(Device::Phone))
{
    connect(&m_server, &PhoneServer::changed, this, &PhoneGuide::again);
    connect(&m_store, &PhoneStore::serversChanged, this, &PhoneGuide::again);
    connect(&m_network, &PhoneNetwork::tailscaleChanged, this, &PhoneGuide::again);
    connect(&m_tailscale, &PhoneTailscale::machinesChanged, this, &PhoneGuide::again);
    connect(&m_tailscale, &PhoneTailscale::keyChanged, this, &PhoneGuide::again);
    connect(&m_docker, &PhoneDocker::changed, this, &PhoneGuide::again);
}

void PhoneGuide::look()
{
    m_network.look();                                                 // each time: the last step may have been done a moment ago
    m_tailscale.look(QStringLiteral("machines"));
    again();
}

void PhoneGuide::again()
{
    QHash<QString, QString> now;
    for (const Article& a : m_guide.articles)
        if (a.steps())
            for (const Part& p : a.steps()->parts)
                if (!p.done.isEmpty()) now.insert(p.done, seen(p.done));
    if (now == m_known) return;
    m_known = now;
    ++m_round;
    emit changed();
}

QString PhoneGuide::seen(const QString& name) const
{
    const core::SshProfile p = m_server.profile();
    if (name == QLatin1String("connected")) return m_server.isOn() ? QStringLiteral("You're connected to **%1**.").arg(p.name) : QString();
    if (name == QLatin1String("docker")) return m_docker.ready() ? QStringLiteral("Packrat is connected to Docker.") : QString();
    if (name == QLatin1String("tailscale-key")) return m_tailscale.hasKey() ? QStringLiteral("Packrat has a key.") : QString();
    if (name == QLatin1String("here")) return m_network.tailscaleOn() ? QStringLiteral("This phone is %1.").arg(m_network.address()) : QString();
    if (p.name.isEmpty()) return {};
    if (name == QLatin1String("server-saved")) return QStringLiteral("This phone knows **%1**.").arg(p.name);
    if (name == QLatin1String("server-address")) return p.tailscaleHost.isEmpty() ? QString() : QStringLiteral("**%1** is also reached at %2.").arg(p.name, p.tailscaleHost);
    for (const core::ts::Machine& m : m_tailscale.net().machines()) {
        if (m.self || !(m.isAt(p.tailscaleHost) || m.isAt(p.host) || (!m_network.serverIp().isEmpty() && m.isAt(m_network.serverIp())))) continue;
        if (name == QLatin1String("server-in")) return QStringLiteral("The server is **%1**, %2.").arg(m.name, m.ip);
        if (name == QLatin1String("never-expires") && m.keyKnown && m.keyNeverExpires) return QStringLiteral("**%1** stays signed in for good.").arg(m.name);
    }
    // Without a list of the machines: what the server said itself, or that its address there is known already.
    if (name == QLatin1String("server-in")) {
        const QString at = !m_network.serverIp().isEmpty() ? m_network.serverIp() : p.tailscaleHost;
        if (!at.isEmpty()) return QStringLiteral("The server is %1.").arg(at);
    }
    return {};
}

bool PhoneGuide::isTicked(const Article& a, const Part& p) const { return m_store.list(kTicks).contains(a.id + QLatin1Char('/') + p.title); }

int PhoneGuide::doneCount(const Article& a) const
{
    if (!a.steps()) return 0;
    const QList<Part>& l = a.steps()->parts;
    return int(std::count_if(l.begin(), l.end(), [&](const Part& p) { return isTicked(a, p) || !seen(p.done).isEmpty(); }));
}

QString PhoneGuide::foot(const QString& id) const
{
    const Article* a = m_guide.find(id);
    if (!a) return {};
    const QString time = a->minutes == 1 ? QStringLiteral("1 minute") : QStringLiteral("%1 minutes").arg(a->minutes);
    const int done = doneCount(*a);
    return done ? QStringLiteral("%1, %2 of %3 done").arg(time).arg(done).arg(a->stepCount()) : time;
}

QVariantList PhoneGuide::start() const
{
    QVariantList l;
    if (m_guide.groups.isEmpty()) return l;
    QStringList ids = m_guide.groups.first().articles;
    // Without a server, connecting one comes before reaching it from elsewhere.
    if (m_server.state() == PhoneServer::State::None && ids.removeOne(QStringLiteral("phone"))) ids.prepend(QStringLiteral("phone"));
    for (const QString& id : ids)
        l << QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("title"), m_guide.find(id)->name}, {QStringLiteral("foot"), foot(id)}};
    return l;
}

QVariantList PhoneGuide::topics() const
{
    QVariantList l;
    for (qsizetype i = 1; i + 1 < m_guide.groups.size(); ++i) {       // without Start Here and Solve a Problem
        const Group& g = m_guide.groups.at(i);
        QVariantList in;
        for (const QString& id : g.articles) {
            const Article* a = m_guide.find(id);
            in << QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("title"), a->name}, {QStringLiteral("info"), a->info}};
        }
        l << QVariantMap{{QStringLiteral("name"), g.name}, {QStringLiteral("icon"), g.icon}, {QStringLiteral("info"), g.info}, {QStringLiteral("articles"), in}};
    }
    return l;
}

QVariantList PhoneGuide::problems() const
{
    QVariantList l;
    for (const Problem& p : m_guide.problems)
        l << QVariantMap{{QStringLiteral("article"), p.article}, {QStringLiteral("part"), p.part}, {QStringLiteral("text"), p.text}};
    return l;
}

QVariantMap PhoneGuide::article(const QString& id) const
{
    const Article* a = m_guide.find(id);
    if (!a) return {};
    QVariantList items;
    const auto add = [&items](const char* kind, const QString& text) {
        items << QVariantMap{{QStringLiteral("kind"), QLatin1String(kind)}, {QStringLiteral("text"), text}};
    };
    const auto addBlocks = [](QVariantList& to, const QList<Block>& blocks, bool have = false) {
        for (const Block& b : blocks) to << item(b, have);
    };
    addBlocks(items, a->blocks);
    for (const Section& s : a->sections) {
        // The steps need no heading, unless something stands between them and the title.
        if (s.kind != Section::Steps || !items.isEmpty()) add(s.kind == Section::Plain ? "part" : "heading", s.title);
        addBlocks(items, s.blocks, s.kind == Section::Before);
        for (qsizetype i = 0; i < s.parts.size(); ++i) {
            const Part& p = s.parts.at(i);
            if (s.kind != Section::Steps) {
                add("part", p.title);
                addBlocks(items, p.blocks);
                continue;
            }
            QVariantList in;
            addBlocks(in, p.blocks);
            items << QVariantMap{{QStringLiteral("kind"), QStringLiteral("step")}, {QStringLiteral("text"), p.title}, {QStringLiteral("step"), i},
                                 {QStringLiteral("last"), i == s.parts.size() - 1}, {QStringLiteral("blocks"), in}, {QStringLiteral("done"), p.done}};
        }
        for (const QString& to : s.links) {
            add("link", m_guide.find(to)->name);
            QVariantMap m = items.last().toMap();
            m.insert(QStringLiteral("article"), to);
            items.last() = m;
        }
    }
    return {{QStringLiteral("id"), a->id}, {QStringLiteral("title"), a->title}, {QStringLiteral("name"), a->name}, {QStringLiteral("intro"), a->intro},
            {QStringLiteral("steps"), a->stepCount()}, {QStringLiteral("items"), items}};
}

QVariantList PhoneGuide::steps(const QString& id) const
{
    QVariantList l;
    const Article* a = m_guide.find(id);
    if (!a || !a->steps()) return l;
    bool now = true;                                                  // the first that isn't done yet is the next one to do
    for (const Part& p : a->steps()->parts) {
        const QString how = seen(p.done);
        const bool done = !how.isEmpty() || isTicked(*a, p);
        l << QVariantMap{{QStringLiteral("state"), done ? QStringLiteral("done") : now ? QStringLiteral("now") : QStringLiteral("later")},
                         {QStringLiteral("text"), how}, {QStringLiteral("seen"), !how.isEmpty()}};
        if (!done) now = false;
    }
    return l;
}

void PhoneGuide::tick(const QString& id, int step, bool on)
{
    const Article* a = m_guide.find(id);
    if (!a || step < 0 || step >= a->stepCount()) return;
    const QString name = a->id + QLatin1Char('/') + a->steps()->parts.at(step).title;
    QStringList l = m_store.list(kTicks);
    l.removeAll(name);
    if (on) l << name;
    m_store.set(kTicks, QJsonArray::fromStringList(l));
    ++m_round;
    emit changed();
}

QVariantList PhoneGuide::find(const QString& words) const
{
    QVariantList l;
    for (const Found& f : search(m_guide, words))
        l << QVariantMap{{QStringLiteral("article"), f.article}, {QStringLiteral("part"), f.part}, {QStringLiteral("title"), f.title}, {QStringLiteral("text"), f.text}};
    return l;
}

QString PhoneGuide::html(const QString& text, const QString& linkColor, const QString& codeColor) const { return core::guide::html(text, linkColor, codeColor); }

void PhoneGuide::copy(const QString& text)
{
    QGuiApplication::clipboard()->setText(text);
    if (!android_system::showsWhatWasCopied()) emit said(QStringLiteral("Copied."));
}
