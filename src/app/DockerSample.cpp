#include "DockerSample.h"

#include "DockerHost.h"

using namespace core::docker;

void sampleDocker(DockerHost& d)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    Host h;
    h.asked = true;
    h.version = QStringLiteral("29.1.3");
    h.cli.compose = QStringLiteral("5.0.1");
    QHash<QString, Load> load;
    constexpr qint64 kDay = 86400, kMiB = 1024 * 1024;
    auto image = [&](const char* id, const char* name, qint64 mib, int days, const char* digest) {
        Image i;
        i.id = QLatin1String(id);
        if (*name) i.tags << QLatin1String(name);
        i.digests << QStringLiteral("%1@sha256:%2").arg(QLatin1String(digest), i.id);
        i.size = mib * kMiB;
        i.created = now.addDays(-days);
        h.images << i;
    };
    image("9d1c0a4be7f2", "jellyfin/jellyfin:latest", 1120, 12, "jellyfin/jellyfin");
    image("3be0c21fa9d4", "lscr.io/linuxserver/sonarr:latest", 205, 6, "lscr.io/linuxserver/sonarr");
    image("77ab12cd90ef", "lscr.io/linuxserver/radarr:latest", 212, 9, "lscr.io/linuxserver/radarr");
    image("c0ffee12ab34", "lscr.io/linuxserver/prowlarr:latest", 188, 8, "lscr.io/linuxserver/prowlarr");
    image("5a5a11b2c3d4", "qmcgaw/gluetun:v3", 42, 40, "qmcgaw/gluetun");
    image("e1f2a3b4c5d6", "lscr.io/linuxserver/qbittorrent:latest", 196, 5, "lscr.io/linuxserver/qbittorrent");
    image("1a2b3c4d5e6f", "jc21/nginx-proxy-manager:latest", 1010, 33, "jc21/nginx-proxy-manager");
    image("aa00bb11cc22", "ghcr.io/kiwix/kiwix-serve:latest", 28, 70, "ghcr.io/kiwix/kiwix-serve");
    image("0f1e2d3c4b5a", "", 1108, 45, "jellyfin/jellyfin");
    auto container = [&](const char* id, const char* name, const char* img, const char* stack, qint64 days, const QList<QPair<int, int>>& ports, double cpu, qint64 mib) -> Container& {
        Container c;
        c.id = QLatin1String(id);
        c.name = c.service = QLatin1String(name);
        c.imageId = QLatin1String(img);
        for (const Image& i : std::as_const(h.images))
            if (i.id == c.imageId) c.image = i.tags.value(0);
        c.stack = QLatin1String(stack);
        c.folder = QStringLiteral("/home/sam/docker/") + c.stack;
        c.files = QStringList{c.folder + QStringLiteral("/compose.yml")};
        c.state = QStringLiteral("running");
        c.restart = QStringLiteral("unless-stopped");
        c.created = now.addDays(-days - 1);
        c.started = now.addSecs(-days * kDay - 4000);
        c.networks << qMakePair(c.stack + QStringLiteral("_default"), QStringLiteral("172.18.0.%1").arg(h.containers.size() + 2));
        for (const auto& p : ports) c.ports << Port{QStringLiteral("0.0.0.0"), p.first, p.second, QStringLiteral("tcp")};
        if (mib) {
            Load l;
            l.cpu = cpu;
            l.memory = mib * kMiB;
            l.memoryLimit = 16384 * kMiB;
            l.network = QStringLiteral("18.2 GB in, 1.4 TB out");
            l.disk = QStringLiteral("212 GB read, 3.1 GB written");
            load.insert(c.id, l);
        }
        h.containers << c;
        return h.containers.last();
    };
    Container& jellyfin = container("c1", "jellyfin", "9d1c0a4be7f2", "media", 23, {{8096, 8096}}, 12.4, 812);
    jellyfin.health = QStringLiteral("healthy");
    jellyfin.newer = Newer::Online;
    jellyfin.mounts = {{QStringLiteral("/home/sam/docker/media/jellyfin"), QStringLiteral("/config"), false, false}, {QStringLiteral("/srv/media"), QStringLiteral("/media"), false, true}};
    Container& vpn = container("c5", "gluetun", "5a5a11b2c3d4", "downloads", 9, {{8080, 8080}}, 0.4, 31);
    vpn.health = QStringLiteral("healthy");
    container("c2", "sonarr", "3be0c21fa9d4", "media", 23, {{8989, 8989}}, 0.6, 264);
    container("c3", "radarr", "77ab12cd90ef", "media", 23, {{7878, 7878}}, 0.5, 241);
    Container& prowlarr = container("c4", "prowlarr", "c0ffee12ab34", "media", 23, {{9696, 9696}}, 0.3, 190);
    prowlarr.health = QStringLiteral("unhealthy");
    Container& torrents = container("c6", "qbittorrent", "e1f2a3b4c5d6", "downloads", 9, {}, 3.1, 455);
    torrents.networkOf = QStringLiteral("c5");
    torrents.networks.clear();
    torrents.newer = Newer::Online;
    container("c7", "proxy", "1a2b3c4d5e6f", "proxy", 61, {{80, 80}, {81, 81}, {443, 443}}, 0.2, 143);
    Container& kiwix = container("c8", "kiwix", "aa00bb11cc22", "library", 0, {}, 0, 0);
    kiwix.state = QStringLiteral("exited");
    kiwix.finished = now.addDays(-4);
    auto stack = [&](const char* name) {
        Stack s;
        s.name = QLatin1String(name);
        s.folder = QStringLiteral("/home/sam/docker/") + s.name;
        s.files = QStringList{s.folder + QStringLiteral("/compose.yml")};
        for (const Container& c : std::as_const(h.containers)) {
            if (c.stack != s.name) continue;
            ++s.total;
            s.running += c.running();
            s.services << c.service;
            s.needsAttention = s.needsAttention || c.needsAttention();
            if (c.newer != Newer::No) s.newer = c.newer;
        }
        h.stacks << s;
    };
    for (const char* name : {"media", "downloads", "proxy", "library", "photos"}) stack(name);
    for (Image& i : h.images)
        for (const Container& c : std::as_const(h.containers))
            if (c.imageId == i.id) i.usedBy << c.name;
    auto volume = [&](const char* name, const char* of, const char* stack) {
        Volume v;
        v.name = QLatin1String(name);
        v.driver = QStringLiteral("local");
        v.folder = QStringLiteral("/var/lib/docker/volumes/%1/_data").arg(v.name);
        v.stack = QLatin1String(stack);
        v.created = now.addDays(-61);
        if (*of) v.usedBy << QLatin1String(of);
        h.volumes << v;
    };
    volume("proxy_data", "proxy", "proxy");
    volume("proxy_letsencrypt", "proxy", "proxy");
    volume("media_cache", "jellyfin", "media");
    volume("4f0c2a9be17d4f0c2a9be17d4f0c2a9be17d4f0c2a9be17d4f0c2a9be17d4f0c", "", "");
    auto network = [&](const char* name, const char* driver, const char* subnet, const char* stack) {
        Network n;
        n.id = n.name = QLatin1String(name);
        n.driver = QLatin1String(driver);
        n.subnet = QLatin1String(subnet);
        n.stack = QLatin1String(stack);
        for (const Container& c : std::as_const(h.containers))
            for (const auto& in : c.networks)
                if (in.first == n.name) n.usedBy << c.name;
        h.networks << n;
    };
    network("media_default", "bridge", "172.18.0.0/16", "media");
    network("downloads_default", "bridge", "172.19.0.0/16", "downloads");
    network("proxy_default", "bridge", "172.20.0.0/16", "proxy");
    network("bridge", "bridge", "172.17.0.0/16", "");
    network("host", "host", "", "");
    network("none", "null", "", "");
    Sizes sizes;
    sizes.ok = true;
    sizes.cache = 640 * kMiB;
    sizes.volumes = {{QStringLiteral("proxy_data"), 3 * kMiB}, {QStringLiteral("proxy_letsencrypt"), kMiB / 5}, {QStringLiteral("media_cache"), 2210 * kMiB}, {h.volumes.last().name, 14 * kMiB}};
    d.showSample(h, load, sizes);
}
