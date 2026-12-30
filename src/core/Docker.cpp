#include "Docker.h"

#include "Format.h"
#include "ServerJob.h"
#include "Ssh.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace core::docker {

namespace {

// Everything runs in a plain sh, whatever shell the user has on the server, with the places added where Docker is found
// on some systems but a command over SSH doesn't look.
QString sh(const QString& script) { return QStringLiteral("sh -c ") + shellQuote(QStringLiteral("PATH=$PATH:/usr/local/bin:/snap/bin; ") + script); }
QString docker(const Cli& c) { return c.sudo ? QStringLiteral("sudo -n docker") : QStringLiteral("docker"); }
QString compose(const Cli& c)
{
    if (!c.oldCompose) return docker(c) + QStringLiteral(" compose");
    return c.sudo ? QStringLiteral("sudo -n docker-compose") : QStringLiteral("docker-compose");
}
QString quoted(const QStringList& l)
{
    QStringList q;
    for (const QString& s : l) q << shellQuote(s);
    return q.join(QLatin1Char(' '));
}

const QLatin1String kTemplate(
    // The whole state: asked for one by one, a field that is missing (Health, without a check) would cost the container's line.
    R"({"id":{{json .Id}},"name":{{json .Name}},"image":{{json .Config.Image}},"imageId":{{json .Image}},"state":{{json .State}},"created":{{json .Created}},)"
    R"("labels":{{json .Config.Labels}},"restart":{{json .HostConfig.RestartPolicy.Name}},"mode":{{json .HostConfig.NetworkMode}},)"
    R"("ports":{{json .NetworkSettings.Ports}},"networks":{{json .NetworkSettings.Networks}},"mounts":{{json .Mounts}},"restarts":{{json .RestartCount}}})");
const QLatin1String kImageTemplate(R"({"id":{{json .Id}},"tags":{{json .RepoTags}},"digests":{{json .RepoDigests}},"size":{{json .Size}},"created":{{json .Created}}})");
const QLatin1String kNetworkTemplate(
    R"({"id":{{json .Id}},"name":{{json .Name}},"driver":{{json .Driver}},"internal":{{json .Internal}},"ipam":{{json .IPAM.Config}},"labels":{{json .Labels}}})");

const QLatin1String kProject("com.docker.compose.project");

QString str(const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toString(); }
QStringList strings(const QJsonValue& v)
{
    QStringList l;
    for (const QJsonValue& one : v.toArray()) l << one.toString();
    return l;
}
QDateTime time(const QString& text)
{
    const QDateTime t = QDateTime::fromString(text, Qt::ISODateWithMs);
    return t.isValid() && t.date().year() > 1971 ? t : QDateTime();      // "0001-01-01T00:00:00Z": never
}

// "nginx" -> "nginx:latest", "docker.io/library/redis:7" -> "redis:7": the way Docker writes an image's own tags.
QString fullTag(QString image)
{
    if (image.startsWith(QLatin1String("docker.io/"))) image.remove(0, 10);
    if (image.startsWith(QLatin1String("library/"))) image.remove(0, 8);
    if (!image.contains(QLatin1Char('@')) && !image.section(QLatin1Char('/'), -1).contains(QLatin1Char(':'))) image += QLatin1String(":latest");
    return image;
}

QString endingWithLine(QByteArray text)
{
    if (!text.endsWith('\n')) text += '\n';
    return QString::fromLatin1(text.toBase64());
}

const QLatin1String kThrough("\n\nThis app is connected through Tailscale right now: the connection may end with it, and then only the home network gets you back in.");
QString listOf(const QStringList& names)
{
    if (names.size() < 2) return names.value(0);
    if (names.size() > 6) return QStringLiteral("%1 and %2 more").arg(names.mid(0, 5).join(QLatin1String(", "))).arg(names.size() - 5);
    return names.mid(0, names.size() - 1).join(QLatin1String(", ")) + QLatin1String(" and ") + names.last();
}
QStringList namesOf(const QList<const Container*>& l)
{
    QStringList n;
    for (const Container* c : l) n << c->name;
    return n;
}
bool anyCarries(const QList<const Container*>& l)
{
    return std::any_of(l.begin(), l.end(), [](const Container* c) { return c->carriesTailscale(); });
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The things

bool Container::failed() const
{
    // 137 and 143: it was told to stop. Somebody (or the server) did that; it's no fault of the program.
    return (state == QLatin1String("exited") && code != 0 && code != 137 && code != 143) || state == QLatin1String("dead") || outOfMemory ||
           (!error.isEmpty() && !running());
}
bool Container::needsAttention() const
{
    return failed() || health == QLatin1String("unhealthy") || state == QLatin1String("restarting");
}
bool Container::carriesTailscale() const
{
    return name.contains(QLatin1String("tailscale"), Qt::CaseInsensitive) || image.contains(QLatin1String("tailscale"), Qt::CaseInsensitive);
}

QString Image::name() const
{
    if (!tags.isEmpty()) return tags.first();
    // One that lost its name to a newer one is still known by where it came from.
    const QString from = digests.value(0).section(QLatin1Char('@'), 0, 0);
    const QString shortId = id.section(QLatin1Char(':'), -1).left(12);
    return from.isEmpty() ? QStringLiteral("Untagged, %1").arg(shortId) : QStringLiteral("%1 (older, %2)").arg(from, shortId);
}

bool Volume::nameless() const
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
    return hex.match(name).hasMatch();
}
QString Volume::shownName() const { return nameless() ? QStringLiteral("Nameless, %1").arg(name.left(12)) : name; }

const Container* Host::container(const QString& k) const
{
    for (const Container& c : containers)
        if (c.id == k || c.name == k) return &c;
    return nullptr;
}
const Stack* Host::stack(const QString& k) const
{
    for (const Stack& s : stacks)
        if (s.name == k) return &s;
    return nullptr;
}
const Image* Host::image(const QString& k) const
{
    const QString tag = fullTag(k);
    for (const Image& i : images)
        if (i.id == k || i.tags.contains(k) || i.tags.contains(tag)) return &i;
    return nullptr;
}
const Volume* Host::volume(const QString& k) const
{
    for (const Volume& v : volumes)
        if (v.name == k) return &v;
    return nullptr;
}
const Network* Host::network(const QString& k) const
{
    for (const Network& n : networks)
        if (n.id == k || n.name == k) return &n;
    return nullptr;
}
QList<const Container*> Host::of(const Stack& s) const
{
    QList<const Container*> l;
    for (const Container& c : containers)
        if (!s.name.isEmpty() && c.stack == s.name) l << &c;
    return l;
}
QList<const Container*> Host::sharingNetworkOf(const Container& one) const
{
    QList<const Container*> l;
    for (const Container& c : containers)
        if (c.running() && !c.networkOf.isEmpty() && (c.networkOf == one.id || c.networkOf == one.name)) l << &c;
    return l;
}
QList<QPair<const Container*, const Container*>> Host::followersOf(const Stack& s, bool ownToo) const
{
    QList<QPair<const Container*, const Container*>> l;
    for (const Container* c : of(s))
        for (const Container* with : sharingNetworkOf(*c))
            if (ownToo || with->stack != s.name) l << qMakePair(with, c);
    return l;
}
int Host::running() const
{
    return int(std::count_if(containers.begin(), containers.end(), [](const Container& c) { return c.running(); }));
}
QString Host::summary() const
{
    if (containers.isEmpty()) return QStringLiteral("No containers");
    const int n = running();
    if (n == containers.size()) return n == 1 ? QStringLiteral("1 container, running") : QStringLiteral("%1 containers, all running").arg(n);
    return QStringLiteral("%1 of %2 containers running").arg(n).arg(containers.size());
}

// ---------------------------------------------------------------------------------------------------------------
// Looking

QString knownLine(const Stack& s)
{
    return QStringList{s.nameKnown ? s.name : QString(), s.folder, s.files.join(QLatin1Char('\t'))}.join(QLatin1Char('\t'));
}

QString lookCommand(const QStringList& known)
{
    QString s = QStringLiteral(
        "command -v docker >/dev/null 2>&1 || { echo @@none; exit 0; }; d=docker; "
        // As root, if this user may be that without a password. Only when Docker says it's about the rights.
        "v=$(docker version --format '{{.Server.Version}}' 2>&1) || { e=$v; "
        "case $e in *ermission*) v=$(sudo -n docker version --format '{{.Server.Version}}' 2>/dev/null) && d='sudo -n docker' || { echo @@error; echo \"$e\"; exit 0; };; "
        "*) echo @@error; echo \"$e\"; exit 0;; esac; }; "
        "echo @@version; echo \"$v\"; [ \"$d\" = docker ] || echo @@sudo; "
        "echo @@containers; i=$($d ps -aq --no-trunc); [ -n \"$i\" ] && $d inspect --type container --format '%1' $i; "
        "echo @@images; i=$($d image ls -q --no-trunc | sort -u); [ -n \"$i\" ] && $d image inspect --format '%2' $i; "
        "echo @@volumes; i=$($d volume ls -q); [ -n \"$i\" ] && $d volume inspect --format '{{json .}}' $i; "
        "echo @@networks; i=$($d network ls -q --no-trunc); [ -n \"$i\" ] && $d network inspect --format '%3' $i; "
        "if c=$($d compose version --short 2>/dev/null); then echo @@compose; echo \"$c\"; "
        "elif c=$(docker-compose version --short 2>/dev/null); then echo @@oldcompose; echo \"$c\"; fi; "
        "echo @@files; ");
    s.replace(QLatin1String("%1"), kTemplate).replace(QLatin1String("%2"), kImageTemplate).replace(QLatin1String("%3"), kNetworkTemplate);
    for (const QString& line : known) {
        const QString file = line.section(QLatin1Char('\t'), 2, 2);
        if (!file.isEmpty()) s += QStringLiteral("[ -f %1 ] && printf '%s\\n' %2; ").arg(shellQuote(file), shellQuote(line));
    }
    // The usual places of stacks that aren't running; of several files in a folder, the one Compose takes.
    s += QStringLiteral(
        "for p in \"$HOME\" \"$HOME\"/*/ \"$HOME\"/docker/*/ \"$HOME\"/stacks/*/ /srv/docker /srv/docker/*/ /opt/docker /opt/docker/*/ /opt/stacks/*/ /docker /docker/*/; do "
        "p=${p%/}; for f in compose.yaml compose.yml docker-compose.yml docker-compose.yaml; do "
        "if [ -f \"$p/$f\" ]; then "
        // ... and the one beside it whose settings it adds: named with -f, Compose doesn't look for it itself.
        "o=; for g in compose.override.yml compose.override.yaml docker-compose.override.yml docker-compose.override.yaml; do if [ -f \"$p/$g\" ]; then o=\"\t$p/$g\"; break; fi; done; "
        "printf '\\t%s\\t%s%s\\n' \"$p\" \"$p/$f\" \"$o\"; break; fi; done; done; echo @@end");
    return sh(s);
}

Host parseLook(const QByteArray& output, const QString& user)
{
    Host h;
    h.asked = true;
    QString section, error;
    QList<QStringList> files;
    QSet<QString> anonymous;
    bool ended = false;
    for (const QByteArray& raw : output.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.startsWith("@@")) {
            section = QString::fromLatin1(line.mid(2));
            if (section == QLatin1String("sudo")) h.cli.sudo = true;
            if (section == QLatin1String("end")) ended = true;
            continue;
        }
        if (section == QLatin1String("files")) {
            const QStringList f = QString::fromUtf8(raw).remove(QLatin1Char('\r')).split(QLatin1Char('\t'));
            if (f.size() >= 3 && f.at(2).startsWith(QLatin1Char('/'))) files << f;
            continue;
        }
        if (line.isEmpty()) continue;
        if (section == QLatin1String("error")) {
            error += QString::fromUtf8(line) + QLatin1Char('\n');
        } else if (section == QLatin1String("version")) {
            h.version = QString::fromUtf8(line);
        } else if (section == QLatin1String("compose") || section == QLatin1String("oldcompose")) {
            h.cli.compose = QString::fromUtf8(line);
            h.cli.oldCompose = section == QLatin1String("oldcompose");
        } else if (section == QLatin1String("containers")) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (str(o, "id").isEmpty()) continue;
            Container c;
            c.id = str(o, "id");
            c.name = str(o, "name");
            if (c.name.startsWith(QLatin1Char('/'))) c.name.remove(0, 1);
            c.image = str(o, "image");
            c.imageId = str(o, "imageId");
            const QJsonObject now = o.value(QLatin1String("state")).toObject();
            c.state = str(now, "Status");
            c.health = str(now.value(QLatin1String("Health")).toObject(), "Status");
            if (c.health == QLatin1String("none")) c.health.clear();
            c.error = str(now, "Error");
            c.code = now.value(QLatin1String("ExitCode")).toInt();
            c.outOfMemory = now.value(QLatin1String("OOMKilled")).toBool() && c.state != QLatin1String("running");
            c.created = time(str(o, "created"));
            c.started = time(str(now, "StartedAt"));
            c.finished = time(str(now, "FinishedAt"));
            c.restart = str(o, "restart").isEmpty() ? QStringLiteral("no") : str(o, "restart");
            c.restarts = o.value(QLatin1String("restarts")).toInt();
            const QJsonObject labels = o.value(QLatin1String("labels")).toObject();
            if (labels.value(QLatin1String("com.docker.compose.oneoff")).toString().compare(QLatin1String("True"), Qt::CaseInsensitive) != 0) {
                c.stack = labels.value(kProject).toString();
                c.service = labels.value(QLatin1String("com.docker.compose.service")).toString();
                c.folder = labels.value(QLatin1String("com.docker.compose.project.working_dir")).toString();
                c.files = labels.value(QLatin1String("com.docker.compose.project.config_files")).toString().split(QLatin1Char(','), Qt::SkipEmptyParts);
            }
            const QString mode = str(o, "mode");
            if (mode.startsWith(QLatin1String("container:"))) c.networkOf = mode.mid(10);
            const QJsonObject ports = o.value(QLatin1String("ports")).toObject();
            for (auto it = ports.begin(); it != ports.end(); ++it)
                for (const QJsonValue& v : it.value().toArray()) {
                    Port p;
                    p.inside = it.key().section(QLatin1Char('/'), 0, 0).toInt();
                    p.kind = it.key().section(QLatin1Char('/'), 1, 1);
                    p.address = str(v.toObject(), "HostIp");
                    p.outside = str(v.toObject(), "HostPort").toInt();
                    // The same port on IPv4 and IPv6 is one.
                    const bool there = std::any_of(c.ports.begin(), c.ports.end(), [&p](const Port& q) { return q.outside == p.outside && q.inside == p.inside && q.kind == p.kind; });
                    if (p.outside && !there) c.ports << p;
                }
            std::sort(c.ports.begin(), c.ports.end(), [](const Port& a, const Port& b) { return a.outside != b.outside ? a.outside < b.outside : a.kind < b.kind; });
            const QJsonObject nets = o.value(QLatin1String("networks")).toObject();
            for (auto it = nets.begin(); it != nets.end(); ++it) c.networks << qMakePair(it.key(), str(it.value().toObject(), "IPAddress"));
            for (const QJsonValue& v : o.value(QLatin1String("mounts")).toArray()) {
                const QJsonObject m = v.toObject();
                Mount one;
                one.volume = str(m, "Type") == QLatin1String("volume");
                one.from = one.volume ? str(m, "Name") : str(m, "Source");
                one.to = str(m, "Destination");
                one.readOnly = !m.value(QLatin1String("RW")).toBool(true);
                c.mounts << one;
            }
            h.containers << c;
        } else if (section == QLatin1String("images")) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (str(o, "id").isEmpty()) continue;
            Image i;
            i.id = str(o, "id");
            i.tags = strings(o.value(QLatin1String("tags")));
            i.tags.removeAll(QStringLiteral("<none>:<none>"));
            i.digests = strings(o.value(QLatin1String("digests")));
            i.size = qint64(o.value(QLatin1String("size")).toDouble());
            i.created = time(str(o, "created"));
            h.images << i;
        } else if (section == QLatin1String("volumes")) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (str(o, "Name").isEmpty()) continue;
            Volume v;
            v.name = str(o, "Name");
            v.driver = str(o, "Driver");
            v.folder = str(o, "Mountpoint");
            v.created = time(str(o, "CreatedAt"));
            v.stack = o.value(QLatin1String("Labels")).toObject().value(kProject).toString();
            h.volumes << v;
        } else if (section == QLatin1String("networks")) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (str(o, "id").isEmpty()) continue;
            Network n;
            n.id = str(o, "id");
            n.name = str(o, "name");
            n.driver = str(o, "driver");
            n.internal = o.value(QLatin1String("internal")).toBool();
            QStringList nets;
            for (const QJsonValue& v : o.value(QLatin1String("ipam")).toArray()) nets << str(v.toObject(), "Subnet");
            n.subnet = nets.join(QLatin1String(", "));
            n.stack = o.value(QLatin1String("labels")).toObject().value(kProject).toString();
            h.networks << n;
        }
    }
    if (section == QLatin1String("none")) h.problem = QStringLiteral("Docker isn't installed on this server.");
    else if (!error.isEmpty()) h.problem = errorText(error, user);
    else if (!ended) h.problem = QStringLiteral("The server's answer broke off.");

    auto byName = [](const auto& a, const auto& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; };
    std::stable_sort(h.containers.begin(), h.containers.end(), [](const Container& a, const Container& b) {
        if (a.alive() != b.alive()) return a.alive();
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    // What uses what
    for (Container& c : h.containers) {
        for (Image& i : h.images)
            if (i.id == c.imageId) i.usedBy << c.name;
        for (const Mount& m : std::as_const(c.mounts))
            for (Volume& v : h.volumes)
                if (m.volume && v.name == m.from && !v.usedBy.contains(c.name)) v.usedBy << c.name;
        for (const auto& net : std::as_const(c.networks))
            for (Network& n : h.networks)
                if (n.name == net.first) n.usedBy << c.name;
        const Image* now = h.image(c.image);
        if (now && now->id != c.imageId && !c.image.startsWith(QLatin1String("sha256:"))) c.newer = Newer::Here;
        if (c.stack.isEmpty()) continue;
        Stack* s = nullptr;
        for (Stack& one : h.stacks)
            if (one.name == c.stack) s = &one;
        if (!s) {
            h.stacks << Stack();
            s = &h.stacks.last();
            s->name = c.stack;
        }
        if (s->files.isEmpty()) {
            s->folder = c.folder;
            s->files = c.files;
        }
        if (!s->services.contains(c.service)) s->services << c.service;
        ++s->total;
        if (c.running()) ++s->running;
        s->needsAttention = s->needsAttention || c.needsAttention();
        if (c.newer != Newer::No) s->newer = c.newer;
    }
    // The files of stacks that don't run (each file once; the ones known by name come first).
    for (const QStringList& f : std::as_const(files)) {
        const QStringList paths = f.mid(2);
        const auto there = std::find_if(h.stacks.begin(), h.stacks.end(), [&](const Stack& s) { return s.files.contains(paths.first()) || (!f.at(0).isEmpty() && s.name == f.at(0)); });
        if (there != h.stacks.end()) {
            // Known from before, and by now there's an override file beside it.
            if (there->down() && there->files.size() == 1 && there->file() == paths.first()) there->files = paths;
            continue;
        }
        Stack s;
        s.nameKnown = !f.at(0).isEmpty();
        s.name = f.at(0);
        s.folder = f.at(1);
        s.files = paths;
        if (!s.nameKnown) {
            // Shown by its folder's name, as Compose would name it.
            static const QRegularExpression odd(QStringLiteral("[^a-z0-9_-]"));
            s.name = s.folder.section(QLatin1Char('/'), -1).toLower().remove(odd);
            if (s.name.isEmpty()) s.name = s.file().section(QLatin1Char('/'), -1);
            while (h.stack(s.name)) s.name += QLatin1Char('*');
        }
        h.stacks << s;
    }
    std::stable_sort(h.stacks.begin(), h.stacks.end(), [&](const Stack& a, const Stack& b) { return a.down() != b.down() ? b.down() : byName(a, b); });
    std::stable_sort(h.images.begin(), h.images.end(), [](const Image& a, const Image& b) { return a.name().compare(b.name(), Qt::CaseInsensitive) < 0; });
    std::stable_sort(h.volumes.begin(), h.volumes.end(), [&](const Volume& a, const Volume& b) { return a.nameless() != b.nameless() ? b.nameless() : byName(a, b); });
    std::stable_sort(h.networks.begin(), h.networks.end(), [&](const Network& a, const Network& b) { return a.builtIn() != b.builtIn() ? b.builtIn() : byName(a, b); });
    return h;
}

QString loadCommand(const Cli& c) { return sh(docker(c) + QStringLiteral(" stats --no-stream --no-trunc --format '{{json .}}'")); }

qint64 parseSize(const QString& text)
{
    static const QRegularExpression re(QStringLiteral("^\\s*([0-9.]+)\\s*([kKMGTP]?)(i?)B"));
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch()) return -1;
    double n = m.captured(1).toDouble();
    const qsizetype power = m.captured(2).isEmpty() ? 0 : QStringLiteral("KMGTP").indexOf(m.captured(2).toUpper()) + 1;
    for (qsizetype i = 0; i < power; ++i) n *= m.captured(3).isEmpty() ? 1000 : 1024;
    return qint64(n);
}

QHash<QString, Load> parseLoad(const QByteArray& output)
{
    QHash<QString, Load> all;
    for (const QByteArray& line : output.split('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(line.trimmed()).object();
        const QString id = str(o, "Container").isEmpty() ? str(o, "ID") : str(o, "Container");
        if (id.isEmpty()) continue;
        Load l;
        l.cpu = str(o, "CPUPerc").remove(QLatin1Char('%')).toDouble();
        const QString mem = str(o, "MemUsage");
        l.memory = qMax<qint64>(0, parseSize(mem.section(QLatin1Char('/'), 0, 0)));
        l.memoryLimit = qMax<qint64>(0, parseSize(mem.section(QLatin1Char('/'), 1, 1)));
        // "1.59kB / 126B": written as every other size in the app.
        const auto two = [](const QString& s) {
            QStringList l;
            for (const QString& one : s.split(QLatin1Char('/'), Qt::SkipEmptyParts))
                if (const qint64 n = parseSize(one); n >= 0) l << fmt::size(n);
            return l.join(QStringLiteral(" / "));
        };
        l.network = two(str(o, "NetIO"));
        l.disk = two(str(o, "BlockIO"));
        all.insert(id, l);
    }
    return all;
}

QString sizesCommand(const Cli& c) { return sh(docker(c) + QStringLiteral(" system df -v --format '{{json .}}'")); }

Sizes parseSizes(const QByteArray& output)
{
    Sizes s;
    for (const QByteArray& line : output.split('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(line.trimmed()).object();
        if (!o.contains(QLatin1String("Volumes"))) continue;
        s.ok = true;
        for (const QJsonValue& v : o.value(QLatin1String("Volumes")).toArray()) {
            const qint64 n = parseSize(str(v.toObject(), "Size"));
            if (n >= 0) s.volumes.insert(str(v.toObject(), "Name"), n);
        }
        for (const QJsonValue& v : o.value(QLatin1String("BuildCache")).toArray()) {
            const QJsonObject b = v.toObject();
            if (str(b, "InUse") != QLatin1String("true") && str(b, "Shared") != QLatin1String("true")) s.cache += qMax<qint64>(0, parseSize(str(b, "Size")));
        }
    }
    return s;
}

void addSizes(Host& h, const Sizes& s)
{
    for (Volume& v : h.volumes) v.size = s.volumes.value(v.name, -1);
}

QStringList updatable(const Host& h)
{
    QStringList l;
    for (const Container& c : h.containers) {
        const Image* i = h.image(c.imageId);
        // Not those built here (no registry has them) nor those held to one version by its fingerprint.
        if (!i || i->digests.isEmpty() || c.image.contains(QLatin1Char('@')) || c.image.startsWith(QLatin1String("sha256:"))) continue;
        if (!l.contains(c.image)) l << c.image;
    }
    return l;
}

QString updatesCommand(const Cli& c, const QStringList& images)
{
    // All at once, each answer on a line of its own. Only the fingerprint is asked for, which registries don't count as
    // a download.
    return sh(QStringLiteral("d='%1'; $d buildx version >/dev/null 2>&1 || { echo @@nobuildx; exit 0; }; for i in %2; do "
                             "( if x=$($d buildx imagetools inspect \"$i\" --format '{{.Manifest.Digest}}' 2>&1); then printf 'ok\\t%s\\t%s\\n' \"$i\" \"$x\"; "
                             "else printf 'no\\t%s\\t%s\\n' \"$i\" \"$(printf '%s' \"$x\" | tail -n 1)\"; fi ) & done; wait; echo @@end")
                  .arg(docker(c), quoted(images)));
}

Updates parseUpdates(const QByteArray& output)
{
    Updates u;
    QString why;
    for (const QByteArray& raw : output.split('\n')) {
        const QStringList f = QString::fromUtf8(raw).remove(QLatin1Char('\r')).split(QLatin1Char('\t'));
        if (f.first() == QLatin1String("@@nobuildx")) u.problem = QStringLiteral("Docker on this server is missing its buildx part, which asks for newer images. Update still works: it downloads what's newer.");
        if (f.size() < 3) continue;
        if (f.first() == QLatin1String("ok") && f.at(2).startsWith(QLatin1String("sha256:"))) u.digests.insert(f.at(1), f.at(2).trimmed());
        else {
            u.unknown << f.at(1);
            why = f.at(2);
        }
    }
    if (u.digests.isEmpty() && !u.unknown.isEmpty()) u.problem = errorText(why);
    return u;
}

void addUpdates(Host& h, const Updates& u)
{
    for (Container& c : h.containers) {
        const QString digest = u.digests.value(c.image);
        if (digest.isEmpty()) continue;
        auto has = [&digest](const Image* i) {
            return i && std::any_of(i->digests.begin(), i->digests.end(), [&digest](const QString& d) { return d.endsWith(QLatin1Char('@') + digest); });
        };
        if (has(h.image(c.imageId))) c.newer = Newer::No;
        else c.newer = has(h.image(c.image)) ? Newer::Here : Newer::Online;
    }
    for (Stack& s : h.stacks) {
        s.newer = Newer::No;
        for (const Container* c : h.of(s))
            if (c->newer != Newer::No) s.newer = c->newer;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Changing

QString containerCommand(const Cli& c, Do what, const QStringList& ids)
{
    static const char* const verbs[] = {"start", "stop", "restart", "pause", "unpause"};
    const QString whole = what == Do::Restart ? job::noStopFromHere() : QString();
    if (what == Do::Start && ids.size() > 1) return sh(QStringLiteral("%1 start %2 && %1 restart %3").arg(docker(c), shellQuote(ids.first()), quoted(ids.mid(1))));
    return sh(whole + QStringLiteral("%1 %2 %3").arg(docker(c), QLatin1String(verbs[int(what)]), quoted(ids)));
}

QString removeCommand(const Cli& c, const Container& k)
{
    if (!k.alive()) return removeStoppedCommand(c, k.id);
    // Stopped first, so its program can finish what it's writing. Never with its volumes.
    return sh(QStringLiteral("%1 stop %2 >/dev/null 2>&1; %1 rm %2").arg(docker(c), shellQuote(k.id)));
}

QString removeStoppedCommand(const Cli& c, const QString& id) { return sh(QStringLiteral("%1 rm %2").arg(docker(c), shellQuote(id))); }

QString renameCommand(const Cli& c, const QString& id, const QString& name) { return sh(QStringLiteral("%1 rename %2 %3").arg(docker(c), shellQuote(id), shellQuote(name))); }
QString restartPolicyCommand(const Cli& c, const QString& id, const QString& policy)
{
    return sh(QStringLiteral("%1 update --restart %2 %3").arg(docker(c), shellQuote(policy), shellQuote(id)));
}
QString logCommand(const Cli& c, const QString& id, int lines, bool times)
{
    return sh(QStringLiteral("%1 logs --tail %2%3 %4 2>&1").arg(docker(c)).arg(lines).arg(times ? QStringLiteral(" --timestamps") : QString(), shellQuote(id)));
}
QString insideCommand(const Cli& c, const QString& name)
{
    return QStringLiteral("%1 exec -it %2 sh -c 'command -v bash >/dev/null 2>&1 && exec bash || exec sh'").arg(docker(c), shellQuote(name));
}
QString detailsCommand(const Cli& c, const QString& id) { return sh(QStringLiteral("%1 inspect --type container %2").arg(docker(c), shellQuote(id))); }
QString variablesCommand(const Cli& c, const QString& id)
{
    return sh(QStringLiteral("%1 inspect --type container --format '{{json .Config.Env}}' %2").arg(docker(c), shellQuote(id)));
}

namespace {
// What Docker and Compose leave undone for a container behind another one's network, looked at once that one runs:
// - it was started later than the one behind it: that one's network is a dead one, until it's restarted;
// - it's a new container (made again: another id): then the one behind it has to be made again too. One made by hand can't
//   be: the question before said so.
QString lookBehind(const Cli& c, const Followers& followers)
{
    if (followers.isEmpty()) return {};
    QString s = QStringLiteral(
        "behind() { n=$1; a=$(%1 inspect --type container -f '{{.Id}} {{.State.Running}} {{.State.StartedAt}}' \"$1\" 2>/dev/null) || return 0; "
        "b=$(%1 inspect --type container -f '{{.State.Running}} {{.HostConfig.NetworkMode}} {{.State.StartedAt}}' \"$2\" 2>/dev/null) || return 0; "
        "set -- \"$2\" $a $b; [ \"$3$5\" = truetrue ] || return 0; "
        "case \"$6\" in \"container:$2\"|\"container:$n\") if [ \"$7\" \\< \"$4\" ]; then %1 restart \"$1\" >/dev/null || return 1; fi;; container:*) return 9;; esac; }; ").arg(docker(c));
    for (const auto& [one, through] : followers) {
        QString again;
        if (one->madeByCompose()) {
            QString files;
            for (const QString& f : one->files) files += QStringLiteral(" -f ") + shellQuote(f);
            again = QStringLiteral("( cd %1 2>/dev/null || cd /; %2 -p %3%4 up -d --no-deps --force-recreate %5 ) || bad=1")
                        .arg(shellQuote(one->folder.isEmpty() ? parentRemote(one->files.first()) : one->folder), compose(c), shellQuote(one->stack), files, shellQuote(one->service));
        }
        s += QStringLiteral("behind %1 %2; case $? in 0) ;; 9) %3;; *) bad=1;; esac; ").arg(shellQuote(through->name), shellQuote(one->name), again);
    }
    return QStringLiteral(" && { bad=; %1%2[ -z \"$bad\" ]; }").arg(job::noStopFromHere(), s);
}
}

QString stackCommand(const Cli& c, const Stack& s, StackDo what, const QString& service, const Followers& followers)
{
    // With its files, as they are now...
    QString withFiles = compose(c);
    if (s.nameKnown) withFiles += QStringLiteral(" -p ") + shellQuote(s.name);
    for (const QString& f : s.files) withFiles += QStringLiteral(" -f ") + shellQuote(f);
    const QString folder = s.folder.isEmpty() ? parentRemote(s.file()) : s.folder;
    const QString go = QStringLiteral("cd %1 2>/dev/null || cd /; ").arg(shellQuote(folder));
    QString there;
    for (const QString& f : s.files) there += QStringLiteral("[ -r %1 ] || { echo @@nofile %1; exit 66; }; ").arg(shellQuote(f));
    if (s.files.isEmpty()) there = QStringLiteral("echo @@nofile; exit 66; ");
    // ... or by its name alone: all its containers, also those that aren't in the file any more. Run from /, where no
    // other stack's file is picked up by mistake.
    const QString byName = c.oldCompose ? go + withFiles : QStringLiteral("cd /; unset COMPOSE_FILE COMPOSE_PROJECT_NAME; %1 -p %2").arg(compose(c), shellQuote(s.name));
    const QString one = service.isEmpty() ? QString() : QLatin1Char(' ') + shellQuote(service);
    switch (what) {
    case StackDo::Start:
        if (s.files.isEmpty() && !s.down()) return sh(QStringLiteral("{ %1 start%2; } 2>&1").arg(byName, lookBehind(c, followers)));
        return sh(QStringLiteral("{ %1%2%3 up -d%4%5; } 2>&1").arg(there, go, withFiles, one, lookBehind(c, followers)));
    case StackDo::Stop: return sh(QStringLiteral("{ %1 stop; } 2>&1").arg(byName));
    case StackDo::Restart: return sh(QStringLiteral("{ %1%2 restart%3; } 2>&1").arg(job::noStopFromHere(), byName, lookBehind(c, followers)));
    case StackDo::TakeDown: return sh(QStringLiteral("{ %1 down; } 2>&1").arg(byName));
    case StackDo::Update: {
        // Images the file has built here have no newer version to download. Once they're there, the old containers make
        // way for the new ones, and that isn't stopped halfway.
        const QString known = QStringLiteral("b=; %1 pull --help 2>/dev/null | grep -q ignore-buildable && b=--ignore-buildable; ").arg(compose(c));
        return sh(QStringLiteral("{ %1%2%3%4 pull $b%5 && { %6%4 up -d%5; }%7; } 2>&1").arg(there, go, known, withFiles, one, job::noStopFromHere(), lookBehind(c, followers)));
    }
    }
    return {};
}

QString stackLogCommand(const Cli& c, const Stack& s, int lines, bool times)
{
    QString files;
    if (c.oldCompose)
        for (const QString& f : s.files) files += QStringLiteral(" -f ") + shellQuote(f);
    return sh(QStringLiteral("cd /; unset COMPOSE_FILE COMPOSE_PROJECT_NAME; %1 -p %2%3 logs --no-color --tail %4%5 2>&1")
                  .arg(compose(c), shellQuote(s.name), files).arg(lines).arg(times ? QStringLiteral(" --timestamps") : QString()));
}

QString checkCommand(const Cli& c, const QString& folder, const QString& name, const QByteArray& text)
{
    return sh(QStringLiteral("cd %1 2>/dev/null || cd /; printf %s %2 | base64 -d | %3%4 -f - config -q 2>&1")
                  .arg(shellQuote(folder), shellQuote(endingWithLine(text)), compose(c), name.isEmpty() ? QString() : QStringLiteral(" -p ") + shellQuote(name)));
}

QString pullCommand(const Cli& c, const QString& image) { return sh(QStringLiteral("%1 pull %2 2>&1").arg(docker(c), shellQuote(image))); }
QString removeImageCommand(const Cli& c, const Image& i)
{
    // By its names: Docker takes the image away with the last of them. Without -f, so one that's in use stays.
    return sh(QStringLiteral("%1 image rm %2").arg(docker(c), i.tags.isEmpty() ? shellQuote(i.id) : quoted(i.tags)));
}
QString removeVolumeCommand(const Cli& c, const QString& name) { return sh(QStringLiteral("%1 volume rm %2").arg(docker(c), shellQuote(name))); }
QString removeNetworkCommand(const Cli& c, const QString& name) { return sh(QStringLiteral("%1 network rm %2").arg(docker(c), shellQuote(name))); }
QString createVolumeCommand(const Cli& c, const QString& name) { return sh(QStringLiteral("%1 volume create %2").arg(docker(c), shellQuote(name))); }
QString createNetworkCommand(const Cli& c, const QString& name) { return sh(QStringLiteral("%1 network create %2").arg(docker(c), shellQuote(name))); }
QString clearCacheCommand(const Cli& c) { return sh(docker(c) + QStringLiteral(" builder prune -f")); }

QString leftoverText(Leftover::Kind k)
{
    static const char* const names[] = {"Stopped Container", "Unused Image", "Unused Network", "Build Cache"};
    return QLatin1String(names[int(k)]);
}

QList<Leftover> leftovers(const Host& h, const Sizes& s)
{
    QList<Leftover> l;
    for (const Container& c : h.containers) {
        if (c.alive() || c.state == QLatin1String("removing")) continue;
        Leftover one{Leftover::StoppedContainer, c.id, c.name, QString(), -1, false};
        one.note = c.stack.isEmpty() ? QStringLiteral("Made by hand: it can't be made again here") : QStringLiteral("Starting the stack %1 makes it again").arg(c.stack);
        l << one;
    }
    for (const Image& i : h.images) {
        if (!i.usedBy.isEmpty()) continue;
        Leftover one{Leftover::UnusedImage, i.id, i.name(), QString(), i.size, i.tags.isEmpty()};
        one.note = i.tags.isEmpty() ? QStringLiteral("An older version, replaced by a newer one") : i.digests.isEmpty() ? QStringLiteral("Built on this server") : QStringLiteral("No container uses it now");
        l << one;
    }
    for (const Network& n : h.networks) {
        if (n.builtIn() || !n.usedBy.isEmpty()) continue;
        l << Leftover{Leftover::UnusedNetwork, n.id, n.name, n.stack.isEmpty() ? QStringLiteral("No container is in it") : QStringLiteral("Starting the stack %1 makes it again").arg(n.stack), -1, false};
    }
    if (s.cache > 0) l << Leftover{Leftover::BuildCache, QStringLiteral("cache"), QStringLiteral("Build Cache"), QStringLiteral("Left over from building images; the next build takes longer"), s.cache, true};
    return l;
}

QString newStackCommand(const QString& folder, const QByteArray& text)
{
    // (set -C: the shell itself refuses to write over a file, also one made this very moment)
    return sh(QStringLiteral("f=%1; mkdir -p \"$f\" || exit 1; for n in compose.yaml compose.yml docker-compose.yml docker-compose.yaml; do "
                             "[ -e \"$f/$n\" ] && { echo @@there; exit 17; }; done; set -C; printf %s %2 | base64 -d > \"$f/compose.yml\"")
                  .arg(shellQuote(folder), shellQuote(endingWithLine(text))));
}

QByteArray newStackText()
{
    return "services:\n"
           "  app:\n"
           "    image: nginx:latest\n"
           "    container_name: app\n"
           "    restart: unless-stopped\n"
           "    ports:\n"
           "      - \"8085:80\"          # on the server : in the container\n"
           "    volumes:\n"
           "      - ./data:/usr/share/nginx/html\n";
}

QString errorText(const QString& output, const QString& user)
{
    const QString all = QString::fromUtf8(withoutColours(output.toUtf8())).trimmed();
    auto has = [&all](const char* s) { return all.contains(QLatin1String(s), Qt::CaseInsensitive); };
    if (has("@@nofile")) {
        const QString f = all.mid(all.indexOf(QLatin1String("@@nofile")) + 8).section(QLatin1Char('\n'), 0, 0).trimmed();
        return f.isEmpty() ? QStringLiteral("Docker doesn't say which file this stack was made from.")
                           : QStringLiteral("The stack's file can't be read on the server: %1. If another program made the stack (Portainer, for example), change it there.").arg(f);
    }
    if (has("@@there")) return QStringLiteral("There's a stack in that folder already. Choose another name.");
    if (has("permission denied") && (has("docker API") || has("docker.sock") || has("daemon socket")))
        return QStringLiteral("This user name may not use Docker on the server. Once, in the console: sudo usermod -aG docker %1. Then connect again.")
            .arg(user.isEmpty() ? QStringLiteral("$USER") : user);
    if (has("cannot connect to the docker daemon") || has("is the docker daemon running"))
        return QStringLiteral("Docker isn't running on the server. In the console: sudo systemctl start docker");
    if (has("password is required") || has("sudo:")) return QStringLiteral("That needs administrator rights on the server.");
    static const QRegularExpression busy(QStringLiteral(":(\\d+)(?: failed: port is already allocated|: bind: address already in use)"));
    if (const auto m = busy.match(all); m.hasMatch())
        return QStringLiteral("Port %1 is already used by something else on the server. Give the container another one, or stop what uses it.").arg(m.captured(1));
    if (has("toomanyrequests") || has("too many requests") || has("rate limit")) return QStringLiteral("The image's registry gives no more downloads for now (its limit for everybody without an account). Try again in a few hours.");
    if (has("no space left on device")) return QStringLiteral("The server's drive is full. Clean Up shows what can go.");
    static const QRegularExpression denied(QStringLiteral("pull access denied for ([^\\s,]+)"));
    if (const auto m = denied.match(all); m.hasMatch()) return QStringLiteral("There is no image \"%1\", or it needs a sign-in (docker login, in the console).").arg(m.captured(1));
    static const QRegularExpression noTag(QStringLiteral("(?:^|\\s)((?:[\\w.-]+:\\d+/)?[\\w./-]+:[\\w.-]+): not found"));
    if (const auto m = noTag.match(all); m.hasMatch() || has("manifest unknown"))
        return QStringLiteral("There is no such image or version%1.").arg(m.hasMatch() ? QStringLiteral(": ") + m.captured(1) : QString());
    if (has("no such container")) return QStringLiteral("The container isn't there any more.");
    if (has("container is running") || has("cannot remove a running container")) return QStringLiteral("It runs by now, so it wasn't removed.");
    if (has("could not resolve host") || has("no such host") || has("network is unreachable") || has("i/o timeout"))
        return QStringLiteral("The server couldn't reach the image's registry on the internet.");
    // Docker's own words, without what's around them.
    static const QRegularExpression step(QStringLiteral("^\\s*(?:Container|Network|Volume|Image)?\\s*\\S+\\s+(?:Pulling|Pulled|Creating|Created|Starting|Started|Stopping|Stopped|Removing|Removed|Recreate|Recreated|Running|Waiting|Healthy)\\b.*$"));
    QStringList keep;
    for (QString line : all.split(QLatin1Char('\n'))) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("exit status")) || line.startsWith(QLatin1String("Run 'docker")) || line.startsWith(QLatin1String("Using default tag")) ||
            step.match(line).hasMatch())
            continue;
        for (const char* lead : {"docker: ", "Error response from daemon: ", "Error: ", "failed to parse -: ", "validating -: ", "yaml: "})
            if (line.startsWith(QLatin1String(lead))) line.remove(0, int(qstrlen(lead)));
        if (line.startsWith(QLatin1String("line "))) line[0] = QLatin1Char('L');      // "yaml: line 6: did not find expected key"
        if (!keep.contains(line)) keep << line;
    }
    return keep.isEmpty() ? QStringLiteral("The server gave no reason.") : keep.mid(qMax<qsizetype>(0, keep.size() - 6)).join(QLatin1Char('\n')).left(900);
}

QByteArray withoutColours(QByteArray log)
{
    if (!log.contains('\x1b') && !log.contains('\r')) return log;
    static const QRegularExpression codes(QStringLiteral("\x1b\\[[0-9;?]*[A-Za-z]|\x1b[()][A-Z0-9]"));
    QString s = QString::fromUtf8(log);
    s.remove(codes);
    // A line written over itself (a progress bar): its last state.
    s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    static const QRegularExpression over(QStringLiteral("[^\\n]*\\r(?=[^\\n])"));
    s.remove(over);
    s.remove(QLatin1Char('\r'));
    return s.toUtf8();
}

QString progressText(const QByteArray& output)
{
    static const QRegularExpression layer(QStringLiteral("^([0-9a-f]{12}):?\\s+(.+)$"));
    QSet<QString> all, done;
    QString last;
    bool layers = false;
    for (const QString& raw : QString::fromUtf8(withoutColours(output)).split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) continue;
        const auto m = layer.match(line);
        layers = m.hasMatch();
        if (!m.hasMatch()) {
            last = line;
            continue;
        }
        all << m.captured(1);
        const QString what = m.captured(2);
        if (what.startsWith(QLatin1String("Pull complete")) || what.startsWith(QLatin1String("Already exists")) || what.startsWith(QLatin1String("Download complete"))) done << m.captured(1);
    }
    if (layers) return QStringLiteral("Downloaded %1 of %2 parts").arg(done.size()).arg(all.size());
    for (const char* lead : {"Container ", "Network ", "Volume ", "Image "})
        if (last.startsWith(QLatin1String(lead))) last.remove(0, int(qstrlen(lead)));
    return last.left(120);
}

// ---------------------------------------------------------------------------------------------------------------
// Words

QString span(qint64 s)
{
    auto of = [](qint64 n, const char* one, const char* many) { return fmt::countOf(n, QLatin1String(one), QLatin1String(many)); };
    if (s < 60) return of(qMax<qint64>(s, 1), "second", "seconds");
    if (s < 3600) return of(s / 60, "minute", "minutes");
    if (s < 2 * 86400) return s < 86400 ? of(s / 3600, "hour", "hours") : QStringLiteral("1 day");
    if (s < 14 * 86400) return of(s / 86400, "day", "days");
    if (s < 60 * 86400) return of(s / (7 * 86400), "week", "weeks");
    if (s < 2 * 365 * qint64(86400)) return of(s / (30 * 86400), "month", "months");
    return of(s / (365 * qint64(86400)), "year", "years");
}

QString stateText(const Container& c, const QDateTime& now)
{
    const QString up = c.started.isValid() ? QStringLiteral(", ") + span(c.started.secsTo(now)) : QString();
    if (c.state == QLatin1String("running")) return QStringLiteral("Running") + up;
    if (c.state == QLatin1String("paused")) return QStringLiteral("Paused");
    if (c.state == QLatin1String("restarting")) return QStringLiteral("Keeps Restarting (Error %1)").arg(c.code);
    if (c.state == QLatin1String("created")) return c.error.isEmpty() ? QStringLiteral("Never Started") : QStringLiteral("Couldn't Start");
    if (c.state == QLatin1String("removing")) return QStringLiteral("Being Removed");
    if (c.state == QLatin1String("dead")) return QStringLiteral("Broken");
    const QString ago = c.finished.isValid() ? QStringLiteral(", %1 ago").arg(span(c.finished.secsTo(now))) : QString();
    if (c.outOfMemory) return QStringLiteral("Out of Memory") + ago;
    if (c.failed()) return QStringLiteral("Ended With Error %1").arg(c.code) + ago;
    return QStringLiteral("Stopped") + ago;
}

QString stateTone(const Container& c)
{
    if (c.failed()) return QStringLiteral("err");
    if (c.needsAttention() || c.state == QLatin1String("paused")) return QStringLiteral("warn");
    return c.running() ? QStringLiteral("ok") : QStringLiteral("idle");
}

QString stackText(const Stack& s)
{
    if (s.down()) return QStringLiteral("Not Running");
    if (s.running == s.total) return s.total == 1 ? QStringLiteral("Running") : s.total == 2 ? QStringLiteral("Both Running") : QStringLiteral("All %1 Running").arg(s.total);
    if (!s.running) return QStringLiteral("Stopped");
    return QStringLiteral("%1 of %2 Running").arg(s.running).arg(s.total);
}

QString portsText(const Container& c)
{
    QStringList l;
    for (const Port& p : c.ports) {
        const QString text = (p.outside == p.inside ? QString::number(p.outside) : QStringLiteral("%1:%2").arg(p.outside).arg(p.inside)) +
                             (p.kind == QLatin1String("udp") ? QStringLiteral("/udp") : QString());
        if (!l.contains(text)) l << text;
    }
    return l.join(QLatin1String(", "));
}

QList<Policy> policies()
{
    return {{QStringLiteral("unless-stopped"), QStringLiteral("Always, Unless You Stopped It"), QStringLiteral("After an error and when the server starts. One you stopped stays off.")},
            {QStringLiteral("always"), QStringLiteral("Always"), QStringLiteral("After an error and when the server starts, also one you had stopped.")},
            {QStringLiteral("on-failure"), QStringLiteral("After an Error"), QStringLiteral("Not when the server starts after it had ended well.")},
            {QStringLiteral("no"), QStringLiteral("Never"), QStringLiteral("It stays off until somebody starts it.")}};
}
QString restartText(const QString& policy)
{
    for (const Policy& p : policies())
        if (p.key == policy) return p.text;
    return policy;
}

QList<ts::Chip> chips(const Container& c)
{
    QList<ts::Chip> l;
    if (c.health == QLatin1String("unhealthy")) l << ts::Chip{QStringLiteral("Not Healthy"), QStringLiteral("warn")};
    if (c.health == QLatin1String("starting") && c.running()) l << ts::Chip{QStringLiteral("Getting Ready"), QStringLiteral("idle")};
    if (c.newer == Newer::Online) l << ts::Chip{QStringLiteral("Update Available"), QStringLiteral("info")};
    if (c.newer == Newer::Here) l << ts::Chip{QStringLiteral("Newer Image Downloaded"), QStringLiteral("info")};
    return l;
}

QList<QPair<QString, QString>> facts(const Container& c, const Host& h, const QDateTime& now)
{
    QList<QPair<QString, QString>> f;
    auto add = [&f](const char* what, const QString& text) {
        if (!text.isEmpty()) f << qMakePair(QLatin1String(what), text);
    };
    add("Status", stateText(c, now));
    add("Health", c.health == QLatin1String("healthy") ? QStringLiteral("Healthy, by its own check") : c.health == QLatin1String("unhealthy") ? QStringLiteral("Its own check fails")
                  : c.health == QLatin1String("starting") ? QStringLiteral("Its first check is still under way") : QString());
    add("Why", c.running() ? QString() : c.error);
    add("Image", c.image);
    if (const Image* i = h.image(c.imageId); i && i->created.isValid()) add("Image From", i->created.toLocalTime().toString(QStringLiteral("M/d/yyyy")));
    add("Stack", c.stack.isEmpty() ? QStringLiteral("None (made by hand)") : c.service.isEmpty() || c.service == c.name ? c.stack : QStringLiteral("%1, as %2").arg(c.stack, c.service));
    add("Ports", portsText(c));
    if (!c.networkOf.isEmpty()) {
        const Container* o = h.container(c.networkOf);
        add("Network", QStringLiteral("Shares the one of %1").arg(o ? o->name : c.networkOf.left(12)));
    } else {
        QStringList nets;
        for (const auto& n : c.networks) nets << (n.second.isEmpty() ? n.first : QStringLiteral("%1 (%2)").arg(n.first, n.second));
        add(nets.size() > 1 ? "Networks" : "Network", nets.join(QLatin1Char('\n')));
    }
    QStringList folders;
    for (const Mount& m : c.mounts) {
        QString from = m.from;
        if (m.volume) {
            Volume v;
            v.name = m.from;
            from = v.shownName();
        }
        folders << QStringLiteral("%1 → %2%3").arg(from, m.to, m.readOnly ? QStringLiteral(" (read only)") : QString());
    }
    add(folders.size() > 1 ? "Folders" : "Folder", folders.join(QLatin1Char('\n')));
    add("Starts Again", restartText(c.restart));
    add("Restarts", c.restarts ? QStringLiteral("%1 since it was made").arg(c.restarts) : QString());
    add("Made", c.created.isValid() ? c.created.toLocalTime().toString(QStringLiteral("M/d/yyyy h:mm AP")) : QString());
    add("ID", c.shortId());
    return f;
}

QStringList webAddresses(const Container& c, const QString& host)
{
    // Ports that are never a page to look at: SSH, mail, names, shares, databases, torrents, VPNs.
    static const QSet<int> notPages{21, 22, 25, 53, 111, 139, 445, 465, 587, 993, 995, 1194, 1433, 1883, 1900, 2049, 3306, 5353, 5432, 6379, 6881, 7359, 8388, 8555, 11211, 27017, 51413, 51820};
    QList<Port> l;
    if (host.isEmpty() || !c.running()) return {};
    for (const Port& p : c.ports)
        if (p.kind == QLatin1String("tcp") && !notPages.contains(p.inside) && p.address != QLatin1String("127.0.0.1") && p.address != QLatin1String("::1")) l << p;
    auto secure = [](const Port& p) { return p.inside == 443 || p.inside == 8443 || p.inside == 9443 || p.inside == 8920; };
    auto rank = [&](const Port& p) {
        if (p.inside == 81) return 0;                                         // Nginx Proxy Manager's own page, before the sites it serves
        if (secure(p)) return p.inside == 9443 ? 1 : 4;                       // Portainer has only that one
        static const QSet<int> usual{80, 3000, 5000, 8000, 8080, 8096, 9000};
        return usual.contains(p.inside) ? 2 : 3;
    };
    std::stable_sort(l.begin(), l.end(), [&](const Port& a, const Port& b) { return rank(a) < rank(b); });
    const QString shown = host.contains(QLatin1Char(':')) ? QStringLiteral("[%1]").arg(host) : host;
    QStringList urls;
    for (const Port& p : std::as_const(l)) {
        const bool usual = (secure(p) && p.outside == 443) || (!secure(p) && p.outside == 80);
        urls << QStringLiteral("%1://%2%3").arg(secure(p) ? QStringLiteral("https") : QStringLiteral("http"), shown, usual ? QString() : QStringLiteral(":%1").arg(p.outside));
    }
    return urls;
}

QList<Variable> parseVariables(const QByteArray& json)
{
    static const QRegularExpression hide(QStringLiteral("PASS|PWD|SECRET|TOKEN|KEY|CREDENTIAL|AUTH|PRIVATE|SALT|COOKIE|WEBHOOK"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression inUrl(QStringLiteral("://[^/@\\s:]+:[^/@\\s]+@"));                                 // postgres://user:password@host
    QList<Variable> l;
    for (const QString& one : strings(QJsonDocument::fromJson(json.trimmed()).array())) {
        Variable v;
        v.name = one.section(QLatin1Char('='), 0, 0);
        v.value = one.section(QLatin1Char('='), 1);
        v.secret = !v.value.isEmpty() && (hide.match(v.name).hasMatch() || inUrl.match(v.value).hasMatch());
        l << v;
    }
    std::stable_sort(l.begin(), l.end(), [](const Variable& a, const Variable& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return l;
}

QString nameProblem(const QString& name)
{
    if (name.isEmpty()) return QStringLiteral("Type a name.");
    static const QRegularExpression ok(QStringLiteral("^[a-zA-Z0-9][a-zA-Z0-9_.-]+$"));
    return ok.match(name).hasMatch() ? QString() : QStringLiteral("Letters without accents, digits, dots, dashes and underscores, two or more; the first one a letter or a digit.");
}
QString imageProblem(const QString& image)
{
    if (image.isEmpty()) return QStringLiteral("Type an image's name, for example jellyfin/jellyfin:latest.");
    static const QRegularExpression ok(QStringLiteral("^[a-z0-9][a-z0-9._-]*(:[0-9]+)?(/[a-z0-9._-]+)*(:[\\w][\\w.-]*)?(@sha256:[0-9a-f]{64})?$"));
    return ok.match(image).hasMatch() ? QString() : QStringLiteral("An image's name is in small letters, with a version after a colon: jellyfin/jellyfin:latest.");
}

// ---------------------------------------------------------------------------------------------------------------
// Questions

namespace {
QString isAre(const QStringList& l) { return l.size() == 1 ? QStringLiteral("is") : QStringLiteral("are"); }
QString hasHave(const QStringList& l) { return l.size() == 1 ? QStringLiteral("has") : QStringLiteral("have"); }
Followers followersOf(const Container& c, const Host& h)
{
    Followers l;
    for (const Container* with : h.sharingNetworkOf(c)) l << qMakePair(with, &c);
    return l;
}
QStringList names(const Followers& l)
{
    QStringList n;
    for (const auto& f : l) n << f.first->name;
    return n;
}
QString throughWhat(const Followers& l)
{
    QStringList n;
    for (const auto& f : l)
        if (!n.contains(f.second->name)) n << f.second->name;
    return listOf(n);
}
// What becomes of the containers that reach the network through one that makes way for a new one, ...
QString madeAgain(const Followers& l)
{
    QStringList can, byHand;
    for (const auto& f : l) (f.first->madeByCompose() ? can : byHand) << f.first->name;
    QString t;
    if (!can.isEmpty()) t += QStringLiteral(" %1 %2 made again after it, because the network goes through %3.").arg(listOf(can), isAre(can), throughWhat(l));
    if (byHand.size() == 1) t += QStringLiteral("\n\n%1 was made by hand and has no network after this, because it goes through %2: you'd have to make it again yourself.").arg(byHand.first(), throughWhat(l));
    if (byHand.size() > 1) t += QStringLiteral("\n\n%1 were made by hand and have no network after this, because it goes through %2: you'd have to make them again yourself.").arg(listOf(byHand), throughWhat(l));
    return t;
}
// ... that is off for a while, ...
QString offMeanwhile(const Followers& l)
{
    return l.isEmpty() ? QString() : QStringLiteral(" %1 %2 no network until then, because it goes through %3.").arg(listOf(names(l)), hasHave(names(l)), throughWhat(l));
}
// ... or that is gone.
QString cutOff(const Followers& l)
{
    if (l.isEmpty()) return {};
    const QStringList n = names(l);
    QString t = n.size() == 1 ? QStringLiteral("\n\n%1 reaches the network through %2 and has none after this, until it's made again") : QStringLiteral("\n\n%1 reach the network through %2 and have none after this, until they're made again");
    t = t.arg(listOf(n), throughWhat(l));
    if (std::all_of(l.begin(), l.end(), [](const auto& f) { return f.first->madeByCompose(); }))
        t += n.size() == 1 ? QStringLiteral(": remove it, then start its stack") : QStringLiteral(": remove them, then start their stacks");
    return t + QLatin1Char('.');
}
}

ts::Ask askStop(const Container& c, const Host& h, bool through)
{
    QString t = QStringLiteral("It stays off until it's started again.");
    if (c.restart == QLatin1String("always")) t = QStringLiteral("It stays off until it's started again, or until the server restarts.");
    t += offMeanwhile(followersOf(c, h));
    return {QStringLiteral("Stop %1?").arg(c.name), t + (through && c.carriesTailscale() ? QString(kThrough) : QString()), QStringLiteral("Stop")};
}

ts::Ask askRestart(const Container& c, const Host& h, bool through)
{
    QString t = QStringLiteral("It's off for a moment.");
    if (const QStringList with = namesOf(h.sharingNetworkOf(c)); !with.isEmpty()) t += QStringLiteral(" So %1 %2, which reach the network through it.").arg(with.size() == 1 ? QStringLiteral("is") : QStringLiteral("are"), listOf(with));
    return {QStringLiteral("Restart %1?").arg(c.name), t + (through && c.carriesTailscale() ? QString(kThrough) : QString()), QStringLiteral("Restart")};
}

ts::Ask askRemove(const Container& c, const Host& h, bool through)
{
    QString t = c.alive() ? QStringLiteral("It's stopped and removed.") : QStringLiteral("It's removed.");
    t += QStringLiteral(" Its volumes, its folders on the server and its image stay; what it wrote anywhere else inside itself is gone.");
    t += c.stack.isEmpty() ? QStringLiteral("\n\nIt was made by hand (docker run). This app can't make it again the same way.")
                           : QStringLiteral("\n\nIt belongs to the stack %1: starting the stack makes it again.").arg(c.stack);
    t += cutOff(followersOf(c, h));
    return {QStringLiteral("Remove %1?").arg(c.name), t + (through && c.carriesTailscale() ? QString(kThrough) : QString()), QStringLiteral("Remove")};
}

ts::Ask askUpdate(const Container& c, const Host& h, bool through)
{
    QString t = QStringLiteral("The newest %1 is downloaded, and the container is made again with it: off for a moment, with the same settings, volumes and folders.").arg(c.image);
    t += QStringLiteral(" The old image stays until Clean Up.") + madeAgain(followersOf(c, h));
    return {QStringLiteral("Update %1?").arg(c.name), t + (through && c.carriesTailscale() ? QString(kThrough) : QString()), QStringLiteral("Update")};
}

ts::Ask askStop(const Stack& s, const Host& h, bool through)
{
    return {QStringLiteral("Stop %1?").arg(s.name), QStringLiteral("%1 %2 off until the stack is started again.").arg(listOf(namesOf(h.of(s))), s.total == 1 ? QStringLiteral("stays") : QStringLiteral("stay")) + offMeanwhile(h.followersOf(s)) + (through && anyCarries(h.of(s)) ? QString(kThrough) : QString()),
            QStringLiteral("Stop")};
}
ts::Ask askRestart(const Stack& s, const Host& h, bool through)
{
    const QStringList off = namesOf(h.of(s)) + names(h.followersOf(s));      // those that go through one of them, too
    return {QStringLiteral("Restart %1?").arg(s.name), QStringLiteral("%1 %2 off for a moment. Changes in the stack's file aren't taken up by this: Start does that.").arg(listOf(off), isAre(off)) + (through && anyCarries(h.of(s)) ? QString(kThrough) : QString()),
            QStringLiteral("Restart")};
}
ts::Ask askUpdate(const Stack& s, const Host& h, bool through)
{
    return {QStringLiteral("Update %1?").arg(s.name),
            QStringLiteral("The newest images of its file are downloaded, and the containers with a newer one are made again: off for a moment, with the same volumes and folders. The old images stay until Clean Up.%1")
                .arg(s.running < s.total ? QStringLiteral("\n\nContainers of the stack that are stopped now are started too.") : QString()) + madeAgain(h.followersOf(s)) + (through && anyCarries(h.of(s)) ? QString(kThrough) : QString()),
            QStringLiteral("Update")};
}
ts::Ask askTakeDown(const Stack& s, const Host& h, bool through)
{
    return {QStringLiteral("Take %1 Down?").arg(s.name),
            QStringLiteral("%1 %2 stopped and removed, with the stack's own network. Volumes, folders, images and the stack's file stay: Start makes everything again.")
                .arg(listOf(namesOf(h.of(s))), s.total == 1 ? QStringLiteral("is") : QStringLiteral("are")) + cutOff(h.followersOf(s)) + (through && anyCarries(h.of(s)) ? QString(kThrough) : QString()),
            QStringLiteral("Take Down")};
}
ts::Ask askRemove(const Image& i)
{
    return {QStringLiteral("Remove the Image?"), QStringLiteral("%1 (%2) is removed from the server. No container uses it. %3").arg(i.name(), fmt::size(i.size),
                i.digests.isEmpty() ? QStringLiteral("It looks like it was built on this server: it can't be downloaded again.") : QStringLiteral("It can be downloaded again, unless it was built on this server.")),
            QStringLiteral("Remove")};
}
ts::Ask askRemove(const Volume& v)
{
    return {QStringLiteral("Remove the Volume?"),
            QStringLiteral("Everything in %1%2 is deleted for good. It holds a program's own data (its settings, its database), and there is no Trash for it.%3")
                .arg(v.shownName(), v.size >= 0 ? QStringLiteral(" (%1)").arg(fmt::size(v.size)) : QString(),
                     v.stack.isEmpty() ? QString() : QStringLiteral("\n\nIt belongs to the stack %1, which starts with an empty one next time.").arg(v.stack)),
            QStringLiteral("Delete for Good")};
}
ts::Ask askRemove(const Network& n)
{
    return {QStringLiteral("Remove the Network?"), QStringLiteral("%1 is removed. No container is in it.%2").arg(n.name, n.stack.isEmpty() ? QString() : QStringLiteral(" The stack %1 makes it again when it starts.").arg(n.stack)), QStringLiteral("Remove")};
}

QString whyNotUpdate(const Container& c, const Host& h)
{
    if (c.stack.isEmpty() || c.files.isEmpty()) return QStringLiteral("It was made by hand (docker run), so this app doesn't know how to make it again. Pull its image, then make it again with the command you used.");
    if (h.cli.compose.isEmpty()) return QStringLiteral("Docker Compose isn't installed on the server.");
    if (const Image* i = h.image(c.imageId); i && i->digests.isEmpty()) return QStringLiteral("Its image was built on this server: no registry has a newer one.");
    if (c.image.contains(QLatin1Char('@'))) return QStringLiteral("Its file holds it to one exact version.");
    return {};
}
QString whyNotRemove(const Image& i) { return i.usedBy.isEmpty() ? QString() : QStringLiteral("Used by %1.").arg(listOf(i.usedBy)); }
QString whyNotRemove(const Volume& v) { return v.usedBy.isEmpty() ? QString() : QStringLiteral("Used by %1. Remove the container first.").arg(listOf(v.usedBy)); }
QString whyNotRemove(const Network& n)
{
    if (n.builtIn()) return QStringLiteral("Docker's own: it can't be removed.");
    return n.usedBy.isEmpty() ? QString() : QStringLiteral("Used by %1.").arg(listOf(n.usedBy));
}

}  // namespace core::docker
