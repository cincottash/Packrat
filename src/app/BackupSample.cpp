#include "BackupSample.h"

#include "core/SecretText.h"
#include "core/SetupBackup.h"
#include "core/SetupServer.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QTime>

using namespace core::backup;

namespace backupsample {

namespace {

QString q(const char* s) { return QString::fromUtf8(s); }

QDateTime on(int month, int day, int hour, int minute = 0) { return QDateTime(QDate(2026, month, day), QTime(hour, minute)); }

const char* const kMedia = R"(name: media
services:
  gluetun:
    image: qmcgaw/gluetun:v3.40
    cap_add:
      - NET_ADMIN
    environment:
      VPN_SERVICE_PROVIDER: ${VPN_PROVIDER}
      WIREGUARD_PRIVATE_KEY: ${VPN_KEY}

  jellyfin:
    image: jellyfin/jellyfin:10.11.4
    restart: unless-stopped
    volumes:
      - ./config:/config
      - /srv/media:/media:ro
    ports:
      - 8096:8096
)";
const char* const kMediaNow = R"(name: media
services:
  gluetun:
    image: qmcgaw/gluetun:v3.40
    cap_add:
      - NET_ADMIN
    environment:
      VPN_SERVICE_PROVIDER: ${VPN_PROVIDER}
      WIREGUARD_PRIVATE_KEY: ${VPN_KEY}

  jellyfin:
    image: jellyfin/jellyfin:10.11.5
    restart: unless-stopped
    volumes:
      - ./config:/config
      - /srv/media:/media:ro
      - /srv/archive:/archive:ro
    ports:
      - 8096:8096
)";
const char* const kSmb = R"([global]
   workgroup = WORKGROUP
   server string = Media Server

[media]
   path = /srv/media
   read only = yes
)";
const char* const kSmbNow = R"([global]
   workgroup = WORKGROUP
   server string = Media Server

[media]
   path = /srv/media
   read only = yes

[archive]
   path = /srv/archive
   read only = yes
)";
const char* const kWiki = R"(name: wiki
services:
  wiki:
    image: requarks/wiki:2
    restart: unless-stopped
    environment:
      DB_TYPE: postgres
      DB_PASS: PACKRAT_LEFT_OUT
    ports:
      - 3000:3000
)";
const char* const kPhotos = R"(name: photos
services:
  photos:
    image: ghcr.io/immich-app/immich-server:release
    restart: unless-stopped
    volumes:
      - /srv/photos:/usr/src/app/upload
    ports:
      - 2283:2283
)";

File file(const QString& path, const QString& part, const QString& name, const QByteArray& bytes, const QDateTime& changed, const QString& stack = {})
{
    File f;
    f.path = path;
    f.part = part;
    f.name = name;
    f.stack = stack;
    f.size = bytes.size();
    f.sum = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    f.changed = changed;
    f.mode = 0644;
    f.owner = f.group = q("root");
    return f;
}

// version: of the files that change between the backups.
struct State {
    int media = 0, smb = 0, env = 0, fstab = 0;
    bool downloads = true, streams = true;
};

Manifest manifest(const QDateTime& made, const QString& how, const State& s, qint64 rest)
{
    Manifest m;
    m.server = q("Media Server");
    m.made = made;
    m.how = how;
    m.parts = QStringList{kDocker, kNpm, kJellyfin, kMore, kPackrat};
    const QDateTime old = on(9, 14, 20, 12);
    const auto version = [](const char* text, int n) { return QByteArray(text) + QByteArray(n, '\n'); };
    m.files << file(q("/srv/docker/media/compose.yml"), kDocker, q("media/compose.yml"), s.media ? version(kMedia, s.media) : QByteArray(kMedia), old, q("media"))
            << file(q("/srv/docker/media/.env"), kDocker, q("media/.env"), version("VPN_PROVIDER=mullvad\nVPN_KEY=PACKRAT_LEFT_OUT\n", s.env), old, q("media"))
            << file(q("/srv/docker/wiki/compose.yml"), kDocker, q("wiki/compose.yml"), kWiki, old, q("wiki"))
            << file(q("/srv/docker/proxy/compose.yml"), kDocker, q("proxy/compose.yml"), "name: proxy\n", old, q("proxy"))
            << file(q("/srv/docker/downloads/.env"), kDocker, q("downloads/.env"), "WEBUI_PORT=8080\n", old, q("downloads"));
    if (s.downloads) m.files << file(q("/srv/docker/downloads/compose.yml"), kDocker, q("downloads/compose.yml"), "name: downloads\n", old, q("downloads"));
    m.files[2].left << core::secrettext::Left{q("DB_PASS"), 0, core::secrettext::Style::Plain};
    for (const char* name : {"proxy-hosts.json", "redirection-hosts.json", "404-hosts.json", "access-lists.json", "certificates.json"}) m.files << file(q("Nginx Proxy Manager/") + q(name), kNpm, q(name), name, old);
    if (s.streams) m.files << file(q("Nginx Proxy Manager/streams.json"), kNpm, q("streams.json"), "streams", old);
    for (int i = 1; i <= 21; ++i) {
        const QString path = i <= 4 ? q("proxy_host/%1.conf").arg(i) : i <= 16 ? q("letsencrypt/renewal/npm-%1.conf").arg(i - 4) : q("custom/%1.conf").arg(i - 16);
        m.files << file(q("/srv/docker/proxy/data/nginx/") + path, kNpm, path, path.toUtf8(), old);
    }
    m.files << file(q("/etc/fstab"), kMore, q("fstab"), version("# fstab\n", s.fstab), old) << file(q("/etc/samba/smb.conf"), kMore, q("smb.conf"), version(kSmb, s.smb), old)
            << file(q("/etc/ssh/sshd_config"), kMore, q("sshd_config"), "PermitRootLogin no\n", old) << file(q("crontab"), kMore, q("crontab"), "0 5 * * 1 docker image prune -f\n", old);
    m.files << file(q("Jellyfin/jellyfin-backup.zip"), kJellyfin, q("jellyfin-backup.zip"), "zip", made);
    m.files.last().size = rest;
    for (const char* name : {"settings.json", "channels.json", "known_hosts"}) m.files << file(q("Packrat/") + q(name), kPackrat, q(name), name, made);
    return m;
}

}  // namespace

BackupRunner::Sample make()
{
    BackupRunner::Sample s;
    s.time = on(12, 30, 10, 24);
    const auto add = [&s](const QDateTime& made, const char* how, const State& state, double mb) {
        Backup b;
        b.manifest = manifest(made, q(how), state, qint64(mb * 1024 * 1024));
        b.folder = q("E:/Backups/Set-Up/") + made.toString(q("yyyy-MM-dd HH-mm-ss"));
        s.backups << b;
    };
    add(on(12, 27, 4), "itself", {}, 37.9);
    add(on(12, 23, 19, 15), "hand", {.media = 1, .smb = 1}, 37.8);
    add(on(12, 20, 4), "itself", {.media = 1, .smb = 1}, 37.8);
    add(on(12, 13, 4), "itself", {.media = 2, .smb = 2, .env = 1, .fstab = 1, .streams = false}, 36.9);
    const State older{.media = 2, .smb = 2, .env = 1, .fstab = 1, .downloads = false, .streams = false};
    add(on(12, 6, 4), "itself", older, 36.1);
    add(on(11, 29, 4), "itself", older, 36.0);
    add(on(11, 22, 4), "itself", older, 35.8);
    add(on(11, 15, 4), "itself", older, 35.2);
    add(on(11, 8, 4), "itself", older, 35.0);

    // The server now: two of the files are others, one is gone, one is new.
    s.now.manifest = s.backups.first().manifest;
    s.now.manifest.made = s.time;
    const auto change = [&s](const QString& path, const char* text, const QDateTime& when) {
        for (File& f : s.now.manifest.files)
            if (f.path == path) f = file(path, f.part, f.name, text, when, f.stack);
        Copy c;
        c.file = *s.now.manifest.at(path);
        c.bytes = text;
        s.now.files << c;
    };
    s.now.manifest.files.removeIf([](const File& f) { return f.path == QLatin1String("/srv/docker/wiki/compose.yml"); });
    s.now.manifest.files << file(q("/srv/docker/photos/compose.yml"), kDocker, q("photos/compose.yml"), kPhotos, on(12, 28, 21, 3), q("photos"));
    change(q("/srv/docker/media/compose.yml"), kMediaNow, on(12, 29, 18, 40));
    change(q("/etc/samba/smb.conf"), kSmbNow, on(12, 28, 20, 51));
    change(q("/srv/docker/photos/compose.yml"), kPhotos, on(12, 28, 21, 3));

    s.texts = {{q("/srv/docker/media/compose.yml"), kMedia}, {q("/etc/samba/smb.conf"), kSmb}, {q("/srv/docker/wiki/compose.yml"), kWiki}};
    s.there.ok = true;
    s.parts = {{kDocker, {q("6 files, the passwords in them are left out"), {}, {}}},
               {kNpm, {q("4 hosts, the keys of their certificates are left out"), {}, {}}},
               {kJellyfin, {q("Its own backup, made by Jellyfin and copied here"), {}, {}}},
               {kMore, {q("fstab, smb.conf and 2 more"), {}, {}}},
               {kPackrat, {q("Channels, servers, layouts, rules"), {}, {}}},
               {kLocked, {q("Locked with the backup password"), q("Needs a password for the backup."), {}}}};
    s.amount = q("41 files, 38 MB");
    return s;
}

}  // namespace backupsample
