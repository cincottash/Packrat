#include "PhoneDocker.h"

#include "AndroidSystem.h"

#include "app/DockerSample.h"
#include "core/Format.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QRegularExpression>

#include <algorithm>

using namespace core::docker;

namespace {

const QString kBusy = QStringLiteral("Something is being done to it already.");
const QString kOff = QStringLiteral("It isn't running.");
const QString kNoCompose = QStringLiteral("Docker Compose isn't installed on the server.");
const QString kNoFile = QStringLiteral("Docker doesn't say which file it was made from.");

QString percent(double n) { return core::fmt::percent(n, n < 9.95 ? 1 : 0); }
QString names(const QStringList& l) { return l.join(QLatin1String(", ")); }
QString stackKey(const Stack& s) { return QStringLiteral("stack:") + s.name; }
QString ago(const QDateTime& t) { return t.isValid() ? QStringLiteral("%1 ago").arg(span(t.secsTo(QDateTime::currentDateTime()))) : QString(); }
QString usedText(const QStringList& by) { return by.isEmpty() ? QStringLiteral("Not used") : QStringLiteral("Used by %1").arg(names(by)); }

QVariantMap chip(const QString& text, const QString& tone) { return {{QStringLiteral("text"), text}, {QStringLiteral("tone"), tone}}; }

// One line of a sheet; why: the reason it can't be done now. note: what it does, when the name doesn't say it.
QVariantMap line(const char* key, const QString& text, const char* icon, const QString& why = QString(), const QString& note = QString(), bool danger = false)
{
    return {{QStringLiteral("key"), QString::fromLatin1(key)}, {QStringLiteral("text"), text},   {QStringLiteral("icon"), QString::fromLatin1(icon)},
            {QStringLiteral("off"), !why.isEmpty()},           {QStringLiteral("info"), why},    {QStringLiteral("note"), note},
            {QStringLiteral("danger"), danger}};
}

// These change nothing on the server, so they stay with Read Only. What isn't named here doesn't.
bool onlyLooks(const QString& kind, const QString& key)
{
    static const QHash<QString, QStringList> all{
        {QStringLiteral("container"), {QStringLiteral("web"), QStringLiteral("log"), QStringLiteral("inside"), QStringLiteral("variables"), QStringLiteral("copy")}},
        {QStringLiteral("stack"), {QStringLiteral("edit"), QStringLiteral("log"), QStringLiteral("console"), QStringLiteral("copy")}},
        {QStringLiteral("image"), {QStringLiteral("copy")}},
        {QStringLiteral("volume"), {QStringLiteral("copy"), QStringLiteral("folder")}},
        {QStringLiteral("network"), {QStringLiteral("copy")}},
        {QStringLiteral("page"), {QStringLiteral("stopChange"), QStringLiteral("updates"), QStringLiteral("measure")}}};
    return kind == QLatin1String("web") || all.value(kind).contains(key);
}

}  // namespace

PhoneDocker::PhoneDocker(PhoneStore& store, PhoneServer& server, PhoneConsole& console, std::function<void(const Question&, Answer)> ask, QObject* parent)
    : QObject(parent), m_store(store), m_server(server), m_console(console), m_ask(std::move(ask))
{
    connect(&m_d, &DockerHost::changed, this, &PhoneDocker::fill);
    connect(&m_d, &DockerHost::loadChanged, this, &PhoneDocker::fillLoads);
    connect(&m_d, &DockerHost::sizesChanged, this, [this] {
        fillLists();
        fillLeftovers();
    });
    connect(&m_d, &DockerHost::working, this, &PhoneDocker::doingsChanged);
    connect(&m_d, &DockerHost::updatesChecked, this, [this] {
        emit updatesChanged();
        if (!m_d.checking()) emit said(updates());
    });
    connect(&m_d, &DockerHost::knownChanged, this, [this] {
        m_store.set(QStringLiteral("docker_stacks/") + m_store.current(), m_d.known().join(QLatin1Char('\n')));
    });
    connect(&server, &PhoneServer::connected, this, [this] {
        m_set = false;
        if (m_wanted) connectToServer();
    });
    connect(&store, &PhoneStore::currentChanged, this, [this] {       // another server
        m_set = m_wanted = false;
        m_open.clear();
        m_openStack.clear();
        m_search.clear();
        m_d.setServer({});
    });
}

// ---------------------------------------------------------------------------------------------------------------
// Asking the server

void PhoneDocker::connectToServer()
{
    if (m_set || !m_server.isOn() || sample()) return;
    m_set = true;
    m_d.setKnown(m_store.text(QStringLiteral("docker_stacks/") + m_store.current()).split(QLatin1Char('\n'), Qt::SkipEmptyParts));
    m_d.setServer([this](const QString& command, DockerHost::Reply reply) {
        m_server.run<DockerHost::Answer>([command](core::SshSession& s) { return DockerHost::execute(s, command); }, reply);
    }, m_server.signInProfile(), QString(), core::SshRoute{m_server.address(), m_server.throughTailscale()});
}

void PhoneDocker::look()
{
    m_wanted = true;
    if (!m_set) return connectToServer();
    m_ticks5 = 0;
    m_d.look();
    m_d.lookAtLoad();
}

void PhoneDocker::refresh()
{
    if (m_set) look();
    else connectToServer();
}

void PhoneDocker::tick()
{
    if (!m_set) return connectToServer();
    m_d.lookAtLoad();
    if (++m_ticks5 % 2 == 0) m_d.look();
}

// ---------------------------------------------------------------------------------------------------------------
// What the screens show

QString PhoneDocker::facts() const
{
    if (!ready()) return {};
    QStringList l{QStringLiteral("Docker %1").arg(m_d.host().version)};
    if (!m_d.load().isEmpty()) l << QStringLiteral("CPU %1").arg(percent(m_d.cpu())) << QStringLiteral("memory %1").arg(core::fmt::size(m_d.memory()));
    return names(l);
}

QVariantMap PhoneDocker::doings() const
{
    QVariantMap m;
    const QHash<QString, QString>& all = m_d.allDoing();
    for (auto it = all.begin(); it != all.end(); ++it) m.insert(it.key(), it.value());
    return m;
}

void PhoneDocker::setSearch(const QString& text)
{
    if (text == m_search) return;
    m_search = text;
    emit searchChanged();
    fillLists();
}

bool PhoneDocker::found(const QStringList& in) const
{
    const QString all = in.join(QLatin1Char(' '));
    for (const QString& word : m_search.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!all.contains(word, Qt::CaseInsensitive)) return false;
    return true;
}

void PhoneDocker::fill()
{
    fillLists();
    fillLoads();
    fillOpen();
    fillLeftovers();
    emit changed();
}

void PhoneDocker::fillLists()
{
    const Host& h = m_d.host();
    const QString name = QStringLiteral("name"), id = QStringLiteral("id"), info = QStringLiteral("info"), state = QStringLiteral("state"), tone = QStringLiteral("tone"),
                  labels = QStringLiteral("chips");
    // Only what is really different is told: a list that changes is built anew, and a tap on it at that moment is lost.
    auto put = [](QVariantList* old, const QVariantList& now) { return *old != now && (*old = now, true); };

    // By name, so a container that was stopped stays where it is; the ones in trouble come first.
    QList<const Container*> order;
    for (const Container& c : h.containers) order << &c;
    std::sort(order.begin(), order.end(), [](const Container* a, const Container* b) {
        return a->needsAttention() != b->needsAttention() ? a->needsAttention() : a->name.compare(b->name, Qt::CaseInsensitive) < 0;
    });
    QVariantList l;
    for (const Container* c : std::as_const(order)) {
        if (!found({c->name, c->image, c->stack, c->service, portsText(*c)})) continue;
        QVariantList tags;
        for (const core::ts::Chip& one : chips(*c)) tags << chip(one.text, one.tone);
        l << QVariantMap{{id, c->id}, {name, c->name}, {info, c->image}, {state, stateText(*c)}, {tone, stateTone(*c)}, {labels, tags},
                         {QStringLiteral("running"), c->running()}};
    }
    if (put(&m_containers, l)) emit containersChanged();

    l.clear();
    for (const Stack& s : h.stacks) {
        if (!found(QStringList{s.name, s.folder} + s.services)) continue;
        QVariantList tags;
        if (s.needsAttention) tags << chip(QStringLiteral("Needs Attention"), QStringLiteral("warn"));
        if (s.newer != Newer::No) tags << chip(QStringLiteral("Update Available"), QStringLiteral("info"));
        l << QVariantMap{{id, s.name}, {name, s.name}, {info, s.services.isEmpty() ? s.folder : names(s.services)}, {state, stackText(s, h)},
                         {tone, s.needsAttention ? QStringLiteral("warn") : !s.running ? QStringLiteral("idle") : s.running == s.total ? QStringLiteral("ok") : QStringLiteral("warn")}, {labels, tags}};
    }
    if (put(&m_stacks, l)) emit stacksChanged();

    l.clear();
    for (const Image& i : h.images)
        if (found(i.tags + i.usedBy + QStringList{i.name()}))
            l << QVariantMap{{id, i.id}, {name, i.name()}, {info, names({core::fmt::size(i.size), QStringLiteral("made %1").arg(ago(i.created))})}, {state, usedText(i.usedBy)}};
    if (put(&m_images, l)) emit imagesChanged();

    l.clear();
    for (const Volume& v : h.volumes) {
        if (!found(v.usedBy + QStringList{v.name, v.stack})) continue;
        QStringList about;
        if (!v.stack.isEmpty()) about << QStringLiteral("Stack %1").arg(v.stack);
        if (v.size >= 0) about << core::fmt::size(v.size);
        l << QVariantMap{{id, v.name}, {name, v.shownName()}, {info, names(about)}, {state, usedText(v.usedBy)}};
    }
    if (put(&m_volumes, l)) emit volumesChanged();

    l.clear();
    for (const Network& n : h.networks) {
        if (!found(n.usedBy + QStringList{n.name, n.subnet, n.stack})) continue;
        QStringList about{n.builtIn() ? QStringLiteral("Docker's own") : n.stack.isEmpty() ? n.driver : QStringLiteral("Stack %1").arg(n.stack)};
        if (!n.subnet.isEmpty()) about << n.subnet;
        if (n.internal) about << QStringLiteral("no internet");
        l << QVariantMap{{id, n.id}, {name, n.name}, {info, names(about)}, {state, usedText(n.usedBy)}};
    }
    if (put(&m_networks, l)) emit networksChanged();
}

void PhoneDocker::fillLoads()
{
    QVariantMap all;
    for (const Container& c : m_d.host().containers) {
        const auto it = m_d.load().constFind(c.id);
        if (!c.running() || it == m_d.load().constEnd()) continue;
        all.insert(c.id, QVariantMap{{QStringLiteral("text"), QStringLiteral("CPU %1, memory %2").arg(percent(it->cpu), core::fmt::size(it->memory))},
                                     {QStringLiteral("cpu"), percent(it->cpu)}, {QStringLiteral("cpuPart"), qBound(0.0, it->cpu / 100, 1.0)},
                                     {QStringLiteral("memory"), it->memoryLimit > 0 ? QStringLiteral("%1 of %2").arg(core::fmt::size(it->memory), core::fmt::size(it->memoryLimit)) : core::fmt::size(it->memory)},
                                     {QStringLiteral("memoryPart"), it->memoryLimit > 0 ? qBound(0.0, double(it->memory) / double(it->memoryLimit), 1.0) : 0.0},
                                     {QStringLiteral("network"), it->network}, {QStringLiteral("disk"), it->disk}});
    }
    if (all == m_loads && !all.isEmpty()) return;
    m_loads = all;
    emit loadsChanged();
}

void PhoneDocker::fillOpen()
{
    const Host& h = m_d.host();
    QVariantMap now;
    if (const Container* c = h.container(m_open)) {
        QVariantList tags, about;
        for (const core::ts::Chip& one : chips(*c)) tags << chip(one.text, one.tone);
        static const QStringList above{QStringLiteral("Status"), QStringLiteral("Stack")};                 // the screen shows them already
        static const QStringList worth{QStringLiteral("Image"), QStringLiteral("Network"), QStringLiteral("Networks"), QStringLiteral("Folders"), QStringLiteral("Folder"),
                                       QStringLiteral("Why"), QStringLiteral("ID")};                        // copying
        for (const auto& f : core::docker::facts(*c, h))
            if (!above.contains(f.first) || (f.first == QLatin1String("Stack") && !h.stack(c->stack)))
                about << QVariantMap{{QStringLiteral("name"), f.first}, {QStringLiteral("value"), f.second}, {QStringLiteral("copies"), worth.contains(f.first)},
                                     {QStringLiteral("tone"), f.first == QLatin1String("Why") ? QStringLiteral("err") : c->health == QLatin1String("unhealthy") && f.first == QLatin1String("Health") ? QStringLiteral("warn") : QString()}};
        const QStringList web = webAddresses(*c, m_d.address());
        now = {{QStringLiteral("id"), c->id},           {QStringLiteral("name"), c->name},         {QStringLiteral("image"), c->image},
               {QStringLiteral("state"), stateText(*c)}, {QStringLiteral("tone"), stateTone(*c)}, {QStringLiteral("running"), c->running()},
               {QStringLiteral("alive"), c->alive()},   {QStringLiteral("paused"), c->state == QLatin1String("paused")},
               {QStringLiteral("chips"), tags},         {QStringLiteral("facts"), about},          {QStringLiteral("web"), web.value(0)},
               {QStringLiteral("stack"), h.stack(c->stack) ? c->stack : QString()},                {QStringLiteral("whyNotUpdate"), whyNotUpdate(*c, h)}};
    }
    if (now != m_container) {
        m_container = now;
        emit containerChanged();
    }
    now.clear();
    if (const Stack* s = h.stack(m_openStack)) {
        QVariantList members;
        for (const Container* c : h.of(*s))
            members << QVariantMap{{QStringLiteral("id"), c->id}, {QStringLiteral("name"), c->name}, {QStringLiteral("state"), stateText(*c)}, {QStringLiteral("tone"), stateTone(*c)}};
        QStringList files;
        for (const QString& f : s->files) files << (f.startsWith(s->folder + QLatin1Char('/')) ? f.mid(s->folder.size() + 1) : f);
        now = {{QStringLiteral("name"), s->name},       {QStringLiteral("state"), stackText(*s, h)},  {QStringLiteral("running"), s->running > 0},
               {QStringLiteral("down"), s->down()},     {QStringLiteral("folder"), s->folder},     {QStringLiteral("file"), s->file()},
               {QStringLiteral("files"), names(files)}, {QStringLiteral("members"), members},      {QStringLiteral("update"), s->newer != Newer::No},
               {QStringLiteral("attention"), s->needsAttention}, {QStringLiteral("whyNot"), h.cli.compose.isEmpty() ? kNoCompose : QString()}};
    }
    if (now != m_stack) {
        m_stack = now;
        emit stackChanged();
    }
}

void PhoneDocker::openContainer(const QString& id)
{
    const Container* c = m_d.host().container(id);
    m_open = c ? c->id : QString();
    m_variables.clear();
    m_variablesNote.clear();
    emit variablesChanged();
    fillOpen();
}

void PhoneDocker::openStack(const QString& name)
{
    m_openStack = name;
    fillOpen();
}

void PhoneDocker::readVariables()
{
    const Container* c = m_d.host().container(m_open);
    if (!c || sample()) return;
    m_variables.clear();
    m_variablesNote = QStringLiteral("Asking Docker…");
    emit variablesChanged();
    m_d.ask(variablesCommand(m_d.host().cli, c->id), [this, id = c->id](const DockerHost::Answer& a) {
        if (id != m_open) return;
        m_variables.clear();
        for (const Variable& v : parseVariables(a.out)) m_variables << QVariantMap{{QStringLiteral("name"), v.name}, {QStringLiteral("value"), v.value}, {QStringLiteral("secret"), v.secret}};
        m_variablesNote = !a.good() ? (a.error.isEmpty() ? errorText(QString::fromUtf8(a.out + a.err), m_d.profile().user) : a.error)
                          : m_variables.isEmpty() ? QStringLiteral("It has none.") : QString();
        emit variablesChanged();
    });
}

void PhoneDocker::copy(const QString& text)
{
    QGuiApplication::clipboard()->setText(text);
    if (!android_system::showsWhatWasCopied()) emit said(QStringLiteral("Copied."));
}

// ---------------------------------------------------------------------------------------------------------------
// Asking the user

QString PhoneDocker::whyNotRemoving() const
{
    if (const QString locked = m_server.readOnly(); !locked.isEmpty()) return locked;
    return m_store.on(QStringLiteral("allow_delete"), false) ? QString() : QStringLiteral("First turn on Allow Deleting From This Phone in the app's Settings.");
}

DockerHost::Done PhoneDocker::told(const QString& good)
{
    return [this, good](bool ok, const QString& text) {
        // A long reason doesn't fit into a message that goes away by itself.
        if (!ok && text.size() > 90) m_ask(Question{QStringLiteral("That Didn't Work"), text, {}, {}, {QStringLiteral("Close")}}, {});
        else emit said(ok ? good : text);
    };
}

void PhoneDocker::sure(const core::ts::Ask& ask, std::function<void()> yes, bool gone)
{
    m_ask(Question{ask.title, ask.text, {}, {}, {ask.yes, QStringLiteral("Cancel")}, gone}, [yes](int button, const QString&) {
        if (button == 0) yes();
    });
}

// Something typed; what's wrong with it is said and it's asked again, with what was typed.
void PhoneDocker::type(const QString& title, const QString& text, const QString& typed, const QString& yes, std::function<QString(const QString&)> problem,
                       std::function<void(const QString&)> then)
{
    m_ask(Question{title, text, QStringLiteral("text"), typed, {yes, QStringLiteral("Cancel")}, false, [problem](const QString& now) { return problem(now.trimmed()); }, {}},
          [then](int button, const QString& now) {
              if (button == 0) then(now.trimmed());
          });
}

// ---------------------------------------------------------------------------------------------------------------
// What can be done

QVariantList PhoneDocker::actions(const QString& kind, const QString& id) const
{
    const Host& h = m_d.host();
    QVariantList l;
    if (kind == QLatin1String("container")) {
        const Container* c = h.container(id);
        if (!c) return l;
        const QString busy = m_d.doing(c->id).isEmpty() ? QString() : kBusy, off = c->running() ? QString() : kOff;
        const bool web = !webAddresses(*c, m_d.address()).isEmpty();
        if (web) l << line("web", QStringLiteral("Open Web Page"), "open");
        if (c->alive()) l << line("stop", QStringLiteral("Stop…"), "stop", busy) << line("restart", QStringLiteral("Restart…"), "refresh", busy);
        else l << line("start", QStringLiteral("Start"), "play", busy);
        if (c->state == QLatin1String("paused")) l << line("resume", QStringLiteral("Resume"), "play", busy);
        else if (c->running()) l << line("pause", QStringLiteral("Pause"), "pause", busy, QStringLiteral("Its programs stand still, and go on where they were"));
        l << line("log", QStringLiteral("Log"), "log");
        l << line("inside", QStringLiteral("Console Inside"), "console", off, QStringLiteral("A command line in the container"));
        l << line("variables", QStringLiteral("Variables"), "text", QString(), QStringLiteral("The settings it was started with"));
        l << line("update", QStringLiteral("Update…"), "down", busy.isEmpty() ? whyNotUpdate(*c, h) : busy);
        l << line("policies", QStringLiteral("Autostart…"), "power", busy, restartText(c->restart));
        l << line("rename", QStringLiteral("Rename…"), "rename", !busy.isEmpty() ? busy : c->stack.isEmpty() ? QString() : QStringLiteral("Its name comes from the stack's file: container_name there."));
        l << line("copy", QStringLiteral("Copy Name"), "copy");
        l << line("remove", QStringLiteral("Remove…"), "trash", busy.isEmpty() ? whyNotRemoving() : busy, QString(), true);
    } else if (kind == QLatin1String("stack")) {
        const Stack* s = h.stack(id);
        if (!s) return l;
        const QString busy = !m_d.doing(stackKey(*s)).isEmpty() ? kBusy : h.cli.compose.isEmpty() ? kNoCompose : QString();
        const QString noFile = s->files.isEmpty() ? kNoFile : QString(), down = s->down() ? QStringLiteral("It has no containers now.") : QString();
        auto first = [](std::initializer_list<QString> why) {
            for (const QString& one : why)
                if (!one.isEmpty()) return one;
            return QString();
        };
        l << line("start", QStringLiteral("Start"), "play", busy, QStringLiteral("Starts what's off, and makes what's new or changed in its file"));
        if (s->running) l << line("stop", QStringLiteral("Stop…"), "stop", busy);
        if (!s->down()) l << line("restart", QStringLiteral("Restart…"), "refresh", busy);
        l << line("update", QStringLiteral("Update…"), "down", first({busy, noFile}));
        l << line("edit", QStringLiteral("Edit File"), "edit", noFile);
        l << line("log", QStringLiteral("Log"), "log", first({busy, down}));
        if (!s->folder.isEmpty()) l << line("console", QStringLiteral("Open Its Folder in the Console"), "console");
        l << line("copy", QStringLiteral("Copy Path"), "copy", noFile);
        l << line("takeDown", QStringLiteral("Take Down…"), "trash", first({busy, down, noFile, whyNotRemoving()}), QStringLiteral("Its containers go; volumes, folders and the file stay"), true);
    } else if (kind == QLatin1String("image")) {
        const Image* i = h.image(id);
        if (!i) return l;
        const QString busy = m_d.doing(QStringLiteral("image:") + i->id).isEmpty() ? QString() : kBusy;
        l << line("pull", QStringLiteral("Download the Newest"), "down", !busy.isEmpty() ? busy : i->tags.isEmpty() ? QStringLiteral("It has no name any more: a newer one took it.") : QString());
        l << line("copy", QStringLiteral("Copy Name"), "copy");
        const QString used = whyNotRemove(*i);
        l << line("remove", QStringLiteral("Remove…"), "trash", !busy.isEmpty() ? busy : used.isEmpty() ? whyNotRemoving() : used, QString(), true);
    } else if (kind == QLatin1String("volume")) {
        const Volume* v = h.volume(id);
        if (!v) return l;
        l << line("copy", QStringLiteral("Copy Name"), "copy");
        if (!v->folder.isEmpty()) l << line("folder", QStringLiteral("Copy Its Folder"), "folder", QString(), v->folder);
        const QString used = whyNotRemove(*v);
        l << line("remove", QStringLiteral("Remove…"), "trash", used.isEmpty() ? whyNotRemoving() : used, QString(), true);
    } else if (kind == QLatin1String("network")) {
        const Network* n = h.network(id);
        if (!n) return l;
        l << line("copy", QStringLiteral("Copy Name"), "copy");
        const QString used = whyNotRemove(*n);
        l << line("remove", QStringLiteral("Remove…"), "trash", used.isEmpty() ? whyNotRemoving() : used, QString(), true);
    } else if (kind == QLatin1String("web")) {
        const Container* c = h.container(id);
        if (!c) return l;
        for (const QString& one : webAddresses(*c, m_d.address())) l << line(one.toLatin1().constData(), one, "open");
    } else if (kind == QLatin1String("policy")) {
        const Container* c = h.container(id);
        if (!c) return l;
        for (const Policy& p : policies()) {
            QVariantMap one = line(p.key.toLatin1().constData(), p.text, "", QString(), p.info);
            one.insert(QStringLiteral("checked"), p.key == c->restart);
            l << one;
        }
    } else if (kind == QLatin1String("page")) {
        const QString not_ = ready() ? QString() : QStringLiteral("Docker hasn't answered yet.");
        if (m_d.busy()) l << line("stopChange", QStringLiteral("Stop What's Running"), "stop", QString(), m_d.doingNow());
        l << line("updates", QStringLiteral("Check for Updates"), "refresh", !not_.isEmpty() ? not_ : m_d.checking() ? QStringLiteral("It's being checked.") : QString(), QStringLiteral("Asks the registries; downloads nothing"));
        l << line("download", QStringLiteral("Download an Image…"), "down", not_);
        l << line("newStack", QStringLiteral("New Stack…"), "plus", !not_.isEmpty() ? not_ : h.cli.compose.isEmpty() ? kNoCompose : QString());
        l << line("newVolume", QStringLiteral("New Volume…"), "plus", not_);
        l << line("newNetwork", QStringLiteral("New Network…"), "plus", not_);
        l << line("measure", QStringLiteral("Measure the Volumes"), "drive", !not_.isEmpty() ? not_ : m_d.measuring() ? QStringLiteral("It's being measured.") : QString(), QStringLiteral("With a lot of files that takes a while"));
        l << line("clean", QStringLiteral("Clean Up…"), "trash", not_.isEmpty() ? whyNotRemoving() : not_, QStringLiteral("Choose what goes: stopped containers, unused images"));
    }
    if (const QString locked = m_server.readOnly(); !locked.isEmpty())
        for (QVariant& v : l) {
            QVariantMap one = v.toMap();
            const QString key = one.value(QStringLiteral("key")).toString();
            if (key == QLatin1String("edit")) {
                one.insert(QStringLiteral("text"), QStringLiteral("View File"));
                one.insert(QStringLiteral("icon"), QStringLiteral("eye"));
            }
            if (onlyLooks(kind, key)) {
                v = one;
                continue;
            }
            one.insert(QStringLiteral("off"), true);
            one.insert(QStringLiteral("info"), locked);
            v = one;
        }
    return l;
}

void PhoneDocker::act(const QString& kind, const QString& id, const QString& key)
{
    if (!onlyLooks(kind, key) && !m_server.mayChange()) return;
    const Host& h = m_d.host();
    if (kind == QLatin1String("page")) return actPage(key);
    if (kind == QLatin1String("container") || kind == QLatin1String("web") || kind == QLatin1String("policy")) {
        const Container* c = h.container(id);
        if (!c) return;
        if (kind == QLatin1String("web")) {
            emit webWanted(key);
        } else if (kind == QLatin1String("policy")) {
            const QList<Policy> all = policies();
            for (const Policy& p : all)
                if (p.key == key && key != c->restart)
                    m_d.setRestart(*c, key, told(c->stack.isEmpty() ? QStringLiteral("%1 starts again: %2.").arg(c->name, p.text)
                                                                    : QStringLiteral("%1 starts again: %2, until its stack makes it again.").arg(c->name, p.text)));
        } else {
            actContainer(Container(*c), key);
        }
        return;
    }
    if (kind == QLatin1String("stack")) {
        if (const Stack* s = h.stack(id)) actStack(Stack(*s), key);
        return;
    }
    if (kind == QLatin1String("image")) {
        const Image* one = h.image(id);
        if (!one) return;
        const Image i = *one;
        if (key == QLatin1String("copy")) copy(i.name());
        if (key == QLatin1String("pull")) m_d.pull(i.tags.value(0), told(QStringLiteral("%1 is up to date here. A container takes it up with Update.").arg(i.tags.value(0))));
        if (key == QLatin1String("remove") && whyNotRemoving().isEmpty())
            sure(askRemove(i), [this, i] { m_d.removeImage(i, told(QStringLiteral("%1 is removed.").arg(i.name()))); }, true);
        return;
    }
    if (kind == QLatin1String("volume")) {
        const Volume* one = h.volume(id);
        if (!one) return;
        const Volume v = *one;
        if (key == QLatin1String("copy")) copy(v.name);
        if (key == QLatin1String("folder")) copy(v.folder);
        if (key == QLatin1String("remove") && whyNotRemoving().isEmpty()) {
            const core::ts::Ask ask = askRemove(v);
            const QString name = v.nameless() ? v.name.left(12) : v.name;
            m_ask(Question{ask.title, QStringLiteral("%1\n\nType %2 to be sure it's the right one.").arg(ask.text, name), QStringLiteral("text"), {}, {ask.yes, QStringLiteral("Cancel")}, true,
                           [name](const QString& typed) { return typed.trimmed() == name ? QString() : QStringLiteral("That isn't its name."); }, {}},
                  [this, v](int button, const QString&) {
                      if (button == 0) m_d.removeVolume(v, told(QStringLiteral("%1 is removed.").arg(v.shownName())));
                  });
        }
        return;
    }
    if (kind == QLatin1String("network")) {
        const Network* one = h.network(id);
        if (!one) return;
        const Network n = *one;
        if (key == QLatin1String("copy")) copy(n.name);
        if (key == QLatin1String("remove") && whyNotRemoving().isEmpty())
            sure(askRemove(n), [this, n] { m_d.removeNetwork(n, told(QStringLiteral("%1 is removed.").arg(n.name))); }, true);
    }
}

void PhoneDocker::run(const Container& c, Do what)
{
    static const char* const done[] = {"started", "stopped", "restarted", "paused", "going on"};
    auto go = [this, c, what] { m_d.container(c, what, told(QStringLiteral("%1 is %2.").arg(c.name, QLatin1String(done[int(what)])))); };
    const bool through = m_d.throughTailscale();
    if (what == Do::Stop) sure(askStop(c, m_d.host(), through), go);
    else if (what == Do::Restart) sure(askRestart(c, m_d.host(), through), go);
    else go();
}

void PhoneDocker::run(const Stack& s, StackDo what)
{
    static const char* const done[] = {"%1 is running.", "%1 is stopped.", "%1 is restarted.", "%1 has the newest images.", "%1 is taken down. Start makes it again."};
    auto go = [this, s, what] { m_d.stack(s, what, told(QString::fromLatin1(done[int(what)]).arg(s.name))); };
    const Host& h = m_d.host();
    const bool through = m_d.throughTailscale();
    switch (what) {
    case StackDo::Start: return go();
    case StackDo::Stop: return sure(askStop(s, h, through), go);
    case StackDo::Restart: return sure(askRestart(s, h, through), go);
    case StackDo::Update: return sure(askUpdate(s, h, through), go);
    case StackDo::TakeDown: return sure(askTakeDown(s, h, through), go, true);
    }
}

void PhoneDocker::actContainer(const Container& c, const QString& key)
{
    const Host& h = m_d.host();
    if (key == QLatin1String("web")) {
        const QStringList web = webAddresses(c, m_d.address());
        if (web.size() == 1) emit webWanted(web.first());
        else if (!web.isEmpty()) emit sheetWanted(QStringLiteral("Open Web Page"), QStringLiteral("%1 offers these").arg(c.name), QStringLiteral("web"), c.id);
    } else if (key == QLatin1String("start")) {
        run(c, Do::Start);
    } else if (key == QLatin1String("stop")) {
        run(c, Do::Stop);
    } else if (key == QLatin1String("restart")) {
        run(c, Do::Restart);
    } else if (key == QLatin1String("pause")) {
        run(c, Do::Pause);
    } else if (key == QLatin1String("resume")) {
        run(c, Do::Resume);
    } else if (key == QLatin1String("log")) {
        openLog(c.name, [this, id = c.id] { return logCommand(m_d.host().cli, id, 500, false); });
    } else if (key == QLatin1String("inside")) {
        m_console.startInside(insideCommand(h.cli, c.name));
        emit pageWanted(QStringLiteral("ConsolePage"));
    } else if (key == QLatin1String("variables")) {
        openContainer(c.id);
        readVariables();
        emit pageWanted(QStringLiteral("DockerVariables"));
    } else if (key == QLatin1String("update")) {
        sure(askUpdate(c, h, m_d.throughTailscale()), [this, c] { m_d.updateContainer(c, told(QStringLiteral("%1 has the newest image.").arg(c.name))); });
    } else if (key == QLatin1String("policies")) {
        emit sheetWanted(QStringLiteral("Autostart"), QStringLiteral("When does Docker start %1 automatically?").arg(c.name), QStringLiteral("policy"), c.id);
    } else if (key == QLatin1String("rename")) {
        type(QStringLiteral("Rename %1").arg(c.name), QString(), c.name, QStringLiteral("Rename"), [this, c](const QString& n) {
            return n != c.name && m_d.host().container(n) ? QStringLiteral("A container has that name already.") : nameProblem(n);
        }, [this, c](const QString& n) {
            if (n != c.name) m_d.rename(c, n, told(QStringLiteral("%1 is now %2.").arg(c.name, n)));
        });
    } else if (key == QLatin1String("copy")) {
        copy(c.name);
    } else if (key == QLatin1String("remove") && whyNotRemoving().isEmpty()) {
        sure(askRemove(c, m_d.host(), m_d.throughTailscale()), [this, c] { m_d.removeContainer(c, told(QStringLiteral("%1 is removed.").arg(c.name))); }, true);
    }
}

void PhoneDocker::actStack(const Stack& s, const QString& key)
{
    if (key == QLatin1String("start")) run(s, StackDo::Start);
    if (key == QLatin1String("stop")) run(s, StackDo::Stop);
    if (key == QLatin1String("restart")) run(s, StackDo::Restart);
    if (key == QLatin1String("update")) run(s, StackDo::Update);
    if (key == QLatin1String("takeDown") && whyNotRemoving().isEmpty()) run(s, StackDo::TakeDown);
    if (key == QLatin1String("edit") && !s.files.isEmpty()) emit fileWanted(s.file());
    if (key == QLatin1String("log")) openLog(s.name, [this, s] { return stackLogCommand(m_d.host().cli, s, 500, false); });
    if (key == QLatin1String("copy")) copy(s.file());
    if (key == QLatin1String("console")) {
        m_console.startAt(s.folder);
        emit pageWanted(QStringLiteral("ConsolePage"));
    }
}

void PhoneDocker::actPage(const QString& key)
{
    if (key == QLatin1String("stopChange")) {
        m_d.stopChange();
    } else if (key == QLatin1String("updates")) {
        m_d.checkForUpdates();
        emit updatesChanged();
    } else if (key == QLatin1String("download")) {
        type(QStringLiteral("Download an Image"), QStringLiteral("Its name on Docker Hub or in another registry, for example jellyfin/jellyfin:latest."), QString(), QStringLiteral("Download"), imageProblem,
             [this](const QString& name) { m_d.pull(name, told(QStringLiteral("%1 is downloaded.").arg(name))); });
    } else if (key == QLatin1String("newVolume")) {
        type(QStringLiteral("New Volume"), QStringLiteral("An empty one, for a container made manually. A stack makes its own."), QString(), QStringLiteral("Create"), [this](const QString& n) {
            return m_d.host().volume(n) ? QStringLiteral("There's one with that name already.") : nameProblem(n);
        }, [this](const QString& n) { m_d.createVolume(n, told(QStringLiteral("The volume is made."))); });
    } else if (key == QLatin1String("newNetwork")) {
        type(QStringLiteral("New Network"), QStringLiteral("Containers in the same network reach each other by name."), QString(), QStringLiteral("Create"), [this](const QString& n) {
            return m_d.host().network(n) ? QStringLiteral("There's one with that name already.") : nameProblem(n);
        }, [this](const QString& n) { m_d.createNetwork(n, told(QStringLiteral("The network is made."))); });
    } else if (key == QLatin1String("newStack")) {
        newStack();
    } else if (key == QLatin1String("measure")) {
        m_d.measure();
        emit said(QStringLiteral("Docker adds up their files."));
    } else if (key == QLatin1String("clean") && whyNotRemoving().isEmpty()) {
        emit pageWanted(QStringLiteral("DockerClean"));
    }
}

void PhoneDocker::newStack()
{
    const QString in = m_server.homeFolder() + QStringLiteral("/docker/");
    type(QStringLiteral("New Stack"), QStringLiteral("Its name. The app makes the folder %1 and an example file in it, and opens that for you to change.").arg(in + QStringLiteral("<name>")), QString(),
         QStringLiteral("Create"), [this](const QString& n) {
             static const QRegularExpression ok(QStringLiteral("^[a-z0-9][a-z0-9_-]*$"));      // Compose's own rule
             if (!ok.match(n).hasMatch()) return QStringLiteral("Small letters, digits, dashes and underscores; the first one a letter or a digit.");
             return m_d.host().stack(n) ? QStringLiteral("There's a stack with that name already.") : QString();
         }, [this, in](const QString& n) {
             const QString folder = in + n;
             m_d.change(QStringLiteral("stack:") + n, QStringLiteral("Making %1").arg(n), newStackCommand(folder, newStackText()), [this, folder](bool ok, const QString& text) {
                 if (ok) emit fileWanted(folder + QStringLiteral("/compose.yml"));
                 else emit said(text);
             });
         });
}

// ---------------------------------------------------------------------------------------------------------------
// Clean Up

namespace {
QString keyOf(const Leftover& one) { return QStringLiteral("%1:%2").arg(int(one.kind)).arg(one.id); }
}

void PhoneDocker::prepareClean()
{
    m_ticks.clear();
    fillLeftovers();
    if (!m_d.sizes().ok) m_d.measure();
    emit leftoversChanged();
}

void PhoneDocker::fillLeftovers()
{
    QVariantList now;
    QVariantMap ticks;
    for (const Leftover& one : core::docker::leftovers(m_d.host(), m_d.sizes())) {
        const QString key = keyOf(one);
        QStringList about;
        if (leftoverText(one.kind) != one.text) about << leftoverText(one.kind);
        if (one.size >= 0) about << core::fmt::size(one.size);
        now << QVariantMap{{QStringLiteral("key"), key}, {QStringLiteral("text"), one.text}, {QStringLiteral("info"), names(about)}, {QStringLiteral("note"), one.note}};
        ticks.insert(key, m_ticks.value(key, one.usual));
    }
    m_ticks = ticks;
    m_leftovers = now;
    emit leftoversChanged();
    emit ticksChanged();
}

void PhoneDocker::setTick(const QString& key, bool on)
{
    if (!m_ticks.contains(key)) return;
    m_ticks.insert(key, on);
    emit ticksChanged();
}

QString PhoneDocker::ticked() const
{
    int n = 0;
    qint64 bytes = 0;
    for (const Leftover& one : core::docker::leftovers(m_d.host(), m_d.sizes())) {
        if (!m_ticks.value(keyOf(one)).toBool()) continue;
        ++n;
        bytes += qMax<qint64>(0, one.size);
    }
    const QString count = core::fmt::countOf(n, QStringLiteral("item"), QStringLiteral("items"));
    // (images share parts, so what's gained can be less than their sizes together)
    return !n ? QString() : bytes ? QStringLiteral("%1, up to %2").arg(count, core::fmt::size(bytes)) : count;
}

void PhoneDocker::clean()
{
    if (!whyNotRemoving().isEmpty()) return;
    DockerHost::Clean c;
    QStringList who;
    for (const Leftover& one : core::docker::leftovers(m_d.host(), m_d.sizes())) {
        if (!m_ticks.value(keyOf(one)).toBool()) continue;
        who << one.text;
        switch (one.kind) {
        case Leftover::StoppedContainer: c.containers << one.id; break;
        case Leftover::UnusedImage: c.images << one.id; break;
        case Leftover::UnusedNetwork: c.networks << one.id; break;
        case Leftover::BuildCache: c.cache = true; break;
        }
    }
    if (!c.count()) return;
    sure({QStringLiteral("Remove %1?").arg(core::fmt::countOf(c.count(), QStringLiteral("Item"), QStringLiteral("Items"))), who.join(QLatin1Char('\n')), QStringLiteral("Remove")}, [this, c] {
        m_d.clean(c, [this](bool ok, const QString& text) { told(text)(ok, text); });
        emit cleaned();
    }, true);
}

// ---------------------------------------------------------------------------------------------------------------
// Logs

// ---------------------------------------------------------------------------------------------------------------
// Asked for on another screen

void PhoneDocker::whenKnown(std::function<void()> then)
{
    m_wanted = true;
    connectToServer();
    if (ready() || sample()) then();
    else m_d.lookAgain(std::move(then));
}

void PhoneDocker::startByName(const QString& name, std::function<void(bool)> then)
{
    if (!m_server.mayChange()) return;
    m_ask(Question{QStringLiteral("Start “%1”?").arg(name), QStringLiteral("Docker starts it on %1 as it was set up before.").arg(m_store.current()), {}, {},
                   {QStringLiteral("Start"), QStringLiteral("Cancel")}},
          [this, name, then](int button, const QString&) {
              if (button != 0) return;
              then(true);
              m_wanted = true;
              connectToServer();
              // Looked at once more: it may be running again by now.
              m_d.lookAgain([this, name, then] {
                  const Container* c = m_d.host().container(name);
                  if (!c || c->state == QLatin1String("running")) {
                      emit said(!ready() ? (problem().isEmpty() ? QStringLiteral("Docker didn't answer.") : problem())
                                : c      ? QStringLiteral("%1 is running already.").arg(name) : QStringLiteral("The server has no container with the name %1 any more.").arg(name));
                      return then(false);
                  }
                  m_d.container(*c, Do::Start, [then, tell = told(QStringLiteral("%1 is started.").arg(name))](bool ok, const QString& text) {
                      tell(ok, text);
                      then(false);
                  });
              });
          });
}

void PhoneDocker::showLogOf(const QString& name)
{
    m_logTitle = name;
    m_logCommand = {};
    m_log.clear();
    m_logLoading = !sample();
    emit logChanged();
    emit pageWanted(QStringLiteral("LogPage"));
    whenKnown([this, name, round = ++m_logRound] {
        if (round != m_logRound) return;                              // another log was opened meanwhile
        m_logCommand = [this, name] { return logCommand(m_d.host().cli, name, 500, false); };
        refreshLog();
    });
}

void PhoneDocker::openLog(const QString& title, std::function<QString()> command)
{
    m_logTitle = title;
    m_logCommand = std::move(command);
    m_log.clear();
    refreshLog();
    emit pageWanted(QStringLiteral("LogPage"));
}

void PhoneDocker::refreshLog()
{
    if (!m_logCommand || sample()) return emit logChanged();
    m_logLoading = true;
    emit logChanged();
    m_d.ask(m_logCommand(), [this, round = ++m_logRound](const DockerHost::Answer& a) {
        if (round != m_logRound) return;
        m_logLoading = false;
        m_log = !a.ran ? a.error : a.code != 0 ? errorText(QString::fromUtf8(a.out + a.err), m_d.profile().user) : QString::fromUtf8(withoutColours(a.out)).trimmed();
        emit logChanged();
    });
}

void PhoneDocker::copyLog()
{
    QGuiApplication::clipboard()->setText(m_log);
    emit said(QStringLiteral("The log was copied."));
}

// ---------------------------------------------------------------------------------------------------------------
// A stack's file in the editor

const Stack* PhoneDocker::stackOf(const QString& path) const
{
    for (const Stack& s : m_d.host().stacks)
        if (s.files.contains(path)) return &s;
    return nullptr;
}

bool PhoneDocker::knows(const QString& path) const { return m_set && ready() && !m_d.host().cli.compose.isEmpty() && stackOf(path); }

void PhoneDocker::check(const QString& path, const QString& text)
{
    const Stack* s = stackOf(path);
    if (!s) return;
    m_d.ask(checkCommand(m_d.host().cli, s->folder.isEmpty() ? core::parentRemote(path) : s->folder, s->nameKnown ? s->name : QString(), text.toUtf8()), [this](const DockerHost::Answer& a) {
        if (a.good()) return emit said(QStringLiteral("Docker understands it."));
        m_ask(Question{QStringLiteral("Docker Doesn't Understand It"), a.ran ? errorText(QString::fromUtf8(a.out + a.err), m_d.profile().user) : a.error, {}, {}, {QStringLiteral("Close")}}, {});
    });
}

bool PhoneDocker::apply(const QString& path)
{
    if (!knows(path)) return false;
    run(Stack(*stackOf(path)), StackDo::Start);
    return true;
}

void PhoneDocker::showSample()
{
    sampleDocker(m_d);
    fill();
}
