#include "Settings.h"
#include "core/KeptFile.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {

// One table drives load and save, so the two never disagree. Unknown keys in the file are ignored and missing
// keys keep their defaults, so old or newer settings files never stop the app from starting.
template <typename F>
void fields(Settings& s, F&& f)
{
    f("theme", s.theme);
    f("folded_cards", s.foldedCards);
    f("left_cards", s.leftCards);
    f("right_cards", s.rightCards);
    f("lock_cards", s.lockCards);
    f("snap_cards", s.snapCards);
    f("locked_cards", s.lockedCards);
    f("board_cards", s.boardCards);
    f("guide_ticks", s.guideTicks);
    f("sidebar_hidden", s.sidebarHidden);
    f("panel_widths", s.panelWidths);
    f("staging_left_cards", s.stagingLeftCards);
    f("staging_right_cards", s.stagingRightCards);
    f("page", s.page);
    f("imdb_in_folders", s.imdbInFolders);
    f("staging_subtitles", s.stagingSubtitles);
    f("staging_table_state", s.stagingTableState);
    f("current_server", s.currentServer);
    f("server_path", s.serverPath);
    f("files_table_state", s.serverTableState);   // (server_table_state, server_preview and server_split were the old list's)
    f("server_show_hidden", s.serverShowHidden);
    f("files_details", s.serverPreview);
    f("files_quiet_details", s.filesQuietDetails);
    f("files_command_row", s.filesCommandRow);
    f("files_view", s.filesView);
    f("files_icon_view", s.filesIconView);
    f("files_list_view", s.filesListView);
    f("files_folder_views", s.filesFolderViews);
    f("files_columns_off", s.filesColumnsOff);
    f("files_tabs", s.filesTabs);
    f("files_tab", s.filesTab);
    f("files_tabs_server", s.filesTabsServer);
    f("files_server_tabs", s.filesServerTabs);
    f("files_parent_row", s.filesParentRow);
    f("files_download_to", s.filesDownloadTo);
    f("files_upload_from", s.filesUploadFrom);
    f("files_activity", s.filesActivity);
    f("files_split", s.filesSplit);
    f("files_inner_split", s.filesInnerSplit);
    f("transfer_tab", s.transferTab);
    f("staging_tab", s.stagingTab);
    f("way_show", s.wayShow);
    f("way_before_hidden", s.wayBeforeHidden);
    f("way_table_state", s.wayTableState);
    f("torrents_tab", s.torrentsTab);
    f("auto_rule", s.autoRule);
    f("auto_show", s.autoShow);
    f("transfer_method", s.transferMethod);
    f("transfer_remove_after", s.transferRemoveAfter);
    f("transfer_left_cards", s.transferLeftCards);
    f("transfer_right_cards", s.transferRightCards);
    f("torrent_engine", s.torrentEngine);
    f("torrent_port", s.torrentPort);
    f("torrent_down_kib", s.torrentDownKiB);
    f("torrent_up_kib", s.torrentUpKiB);
    f("torrent_save_to", s.torrentSaveTo);
    f("torrent_vpn_only", s.torrentVpnOnly);
    f("qbt_url", s.qbtUrl);
    f("qbt_user", s.qbtUser);
    f("torrents_table_state", s.torrentsTableState);
    f("torrent_search_table_state", s.torrentSearchTableState);
    f("torrents_left_cards", s.torrentsLeftCards);
    f("torrents_right_cards", s.torrentsRightCards);
    f("duck_domains", s.duckDomains);
    f("npm_url", s.npmUrl);
    f("npm_email", s.npmEmail);
    f("network_left_cards", s.networkLeftCards);
    f("network_right_cards", s.networkRightCards);
    f("vpn", s.vpn);
    f("vpn_recent", s.vpnRecent);
    f("vpn_time", s.vpnTime);
    f("vpn_background", s.vpnBackground);
    f("vpn_speed_tests", s.vpnSpeedTests);
    f("own_vpns", s.ownVpns);
    f("own_vpns_table_state", s.ownVpnsTableState);
    f("detailed_log", s.detailedLog);
    f("always_on_top", s.alwaysOnTop);
    f("show_thumbnails", s.showThumbnails);
    f("window_opacity", s.windowOpacity);
    f("data_unit", s.dataUnit);
    f("speed_unit", s.speedUnit);
    f("speed_average_seconds", s.speedAverageSeconds);
    f("shortcuts", s.shortcuts);
    f("go_recent", s.goRecent);
    // The kinds shown are each channel's Include now (ChannelOptions); "show_kinds" is no longer read.
    f("uploaded_range", s.uploadedRange);
    f("geometry", s.geometry);
    f("layout_version", s.layoutVersion);
    // The video list's layout: "table_state" held it before the Type column; that layout no longer fits the columns.
    f("video_table_state", s.tableState);
    f("selected_channel", s.selectedChannel);
    f("transfer_table_state", s.transferTableState);
    f("network_devices_table_state", s.networkDevicesTableState);
    f("network_hosts_table_state", s.networkHostsTableState);
    f("tailscale_machines_table_state", s.tailscaleMachinesTableState);
    f("tailscale_services_table_state", s.tailscaleServicesTableState);
    f("tailscale_users_table_state", s.tailscaleUsersTableState);
    f("tailscale_log_table_state", s.tailscaleLogTableState);
    f("tailscale_keys_table_state", s.tailscaleKeysTableState);
    f("docker_containers_table_state", s.dockerContainersTableState);
    f("docker_stacks_table_state", s.dockerStacksTableState);
    f("docker_images_table_state", s.dockerImagesTableState);
    f("docker_volumes_table_state", s.dockerVolumesTableState);
    f("docker_networks_table_state", s.dockerNetworksTableState);
    f("overview_server", s.overviewServer);
    f("overview_tab", s.overviewTab);
    f("health_on", s.healthOn);
    f("health_rules", s.healthRules);
    f("health_servers", s.healthServers);
    f("overview_connects", s.overviewConnects);
    f("jellyfin_server", s.jellyfinServer);
    f("jellyfin_user", s.jellyfinUser);
    f("jellyfin_stay", s.jellyfinStay);
    f("jellyfin_device", s.jellyfinDevice);
    f("jellyfin_place", s.jellyfinPlace);
    f("jellyfin_poster", s.jellyfinPoster);
    f("jellyfin_sort", s.jellyfinSort);
    f("jellyfin_player", s.jellyfinPlayer);
    f("play_videos_in", s.playVideosIn);
    f("player_volume", s.playerVolume);
    f("player_muted", s.playerMuted);
    f("player_text_size", s.playerTextSize);
    f("player_subtitles", s.playerSubtitles);
    f("player_corner", s.playerCorner);
    f("list_states", s.listStates);
    f("docker_server", s.dockerServer);
    f("check_server", s.checkServer);
    f("check_connects", s.checkConnects);
    f("check_look_in", s.checkLookIn);
    f("check_languages", s.checkLanguages);
    f("check_foreign_only", s.checkForeignOnly);
    f("check_when", s.checkWhen);
    f("check_repeat", s.checkRepeat);
    f("check_keep", s.checkKeep);
    f("check_load", s.checkLoad);
    f("docker_connects", s.dockerConnects);
    f("docker_stacks", s.dockerStacks);
    f("space_server", s.spaceServer);
    f("space_places", s.spacePlaces);
    f("space_connects", s.spaceConnects);
    f("space_tab", s.spaceTab);
    f("room_drive", s.roomDrive);
    f("backup_server", s.backupServer);
    f("backup_connects", s.backupConnects);
    f("backup_folder", s.backupFolder);
    f("backup_when", s.backupWhen);
    f("backup_repeat", s.backupRepeat);
    f("backup_since", s.backupSince);
    f("backup_ran", s.backupRan);
    f("backup_keep", s.backupKeep);
    f("backup_tell", s.backupTell);
    f("backup_parts", s.backupParts);
    f("backup_extra", s.backupExtra);
    f("scheduler_server", s.schedulerServer);
    f("scheduler_show", s.schedulerShow);
    f("scheduler_known", s.schedulerKnown);
    f("tables_keep_widths", s.tablesKeepWidths);
    f("staging_show", s.stagingShow);
    f("torrents_show", s.torrentsShow);
    f("console_text_size", s.consoleTextSize);
    f("write_nfo", s.writeNfo);
    f("save_art", s.saveArt);
    f("embed_chapters", s.embedChapters);
    f("embed_subtitles", s.embedSubtitles);
    f("start_with", s.startWith);
    f("parallel", s.parallel);
    f("limit_mbps", s.limitMBps);
    f("pause_seconds", s.pauseSeconds);
    f("retries", s.retries);
    f("auto_check", s.autoCheck);
    f("auto_check_hours", s.autoCheckHours);
    f("after_download", s.afterDownload);
    f("jellyfin_refresh", s.jellyfinRefresh);
    f("jellyfin_url", s.jellyfinUrl);
    f("cookies_browser", s.cookiesBrowser);
    f("auto_update_tools", s.autoUpdateTools);
    f("tell_failed", s.tellFailed);
    f("tell_done", s.tellDone);
    f("tell_look", s.tellLook);
    f("quiet_hours", s.quietHours);
    f("keep_running", s.keepRunning);
    f("tray_told", s.trayTold);
}

void get(const QJsonObject& o, const char* k, QString& v) { if (o.value(QLatin1String(k)).isString()) v = o.value(QLatin1String(k)).toString(); }
void get(const QJsonObject& o, const char* k, bool& v) { if (o.value(QLatin1String(k)).isBool()) v = o.value(QLatin1String(k)).toBool(); }
void get(const QJsonObject& o, const char* k, int& v) { if (o.value(QLatin1String(k)).isDouble()) v = o.value(QLatin1String(k)).toInt(); }
void get(const QJsonObject& o, const char* k, QByteArray& v)
{
    if (o.value(QLatin1String(k)).isString()) v = QByteArray::fromBase64(o.value(QLatin1String(k)).toString().toLatin1());
}
void get(const QJsonObject& o, const char* k, QStringList& v)
{
    if (!o.value(QLatin1String(k)).isArray()) return;
    v.clear();
    for (const QJsonValue& x : o.value(QLatin1String(k)).toArray()) v << x.toString();
}

void get(const QJsonObject& o, const char* k, std::map<QString, QStringList>& v)
{
    if (!o.value(QLatin1String(k)).isObject()) return;
    for (auto& one : v) one.second.clear();   // (never erased: Cards keep pointers to them)
    const QJsonObject all = o.value(QLatin1String(k)).toObject();
    for (auto it = all.begin(); it != all.end(); ++it)
        for (const QJsonValue& x : it.value().toArray()) v[it.key()] << x.toString();
}

void get(const QJsonObject& o, const char* k, std::map<QString, QByteArray>& v)
{
    if (!o.value(QLatin1String(k)).isObject()) return;
    for (auto& one : v) one.second.clear();   // (never erased: the lists keep pointers to them)
    const QJsonObject all = o.value(QLatin1String(k)).toObject();
    for (auto it = all.begin(); it != all.end(); ++it) v[it.key()] = QByteArray::fromBase64(it.value().toString().toLatin1());
}

void get(const QJsonObject& o, const char* k, core::Repeat& v) { if (o.value(QLatin1String(k)).isObject()) v = core::Repeat::fromJson(o.value(QLatin1String(k)).toObject()); }
void put(QJsonObject& o, const char* k, const core::Repeat& v) { o[QLatin1String(k)] = v.toJson(); }
void put(QJsonObject& o, const char* k, const QString& v) { o[QLatin1String(k)] = v; }
void put(QJsonObject& o, const char* k, bool v) { o[QLatin1String(k)] = v; }
void put(QJsonObject& o, const char* k, int v) { o[QLatin1String(k)] = v; }
void put(QJsonObject& o, const char* k, const QByteArray& v) { o[QLatin1String(k)] = QString::fromLatin1(v.toBase64()); }
void put(QJsonObject& o, const char* k, const QStringList& v) { o[QLatin1String(k)] = QJsonArray::fromStringList(v); }
void put(QJsonObject& o, const char* k, const std::map<QString, QStringList>& v)
{
    QJsonObject all;
    for (const auto& [name, list] : v)
        if (!list.isEmpty()) all[name] = QJsonArray::fromStringList(list);
    o[QLatin1String(k)] = all;
}
void put(QJsonObject& o, const char* k, const std::map<QString, QByteArray>& v)
{
    QJsonObject all;
    for (const auto& [name, state] : v)
        if (!state.isEmpty()) all[name] = QString::fromLatin1(state.toBase64());
    o[QLatin1String(k)] = all;
}

template <typename T>
void pick(T& v, std::initializer_list<T> allowed, const T& fallback)
{
    for (const T& a : allowed)
        if (v == a) return;
    v = fallback;
}

}  // namespace

bool Settings::load(const QString& path)
{
    core::kept::Was was;
    const QJsonObject o = core::kept::read(path, &was);
    if (was != core::kept::Was::Fine) return false;
    layoutVersion = 0;   // a file without it is from before it was kept
    fields(*this, [&](const char* k, auto& v) { get(o, k, v); });
    if (layoutVersion < kLayoutVersion) layoutTidied = resetLayout();
    layoutVersion = kLayoutVersion;
    defaults = core::ChannelOptions::fromJson(o.value(QLatin1String("channel_defaults")).toObject(), core::ChannelOptions());
    servers.clear();
    for (const QJsonValue& v : o.value(QLatin1String("servers")).toArray()) {
        const core::SshProfile p = core::SshProfile::fromJson(v.toObject());
        if (!p.name.isEmpty()) servers << p;
    }
    for (const core::SshProfile& p : std::as_const(servers)) core::SshSession::setReadOnly(p.name, p.readOnly);
    syncPairs.clear();
    for (const QJsonValue& v : o.value(QLatin1String("sync_pairs")).toArray()) {
        const SyncPair p = SyncPair::fromJson(v.toObject());
        if (!p.id.isEmpty() && std::none_of(syncPairs.cbegin(), syncPairs.cend(), [&p](const SyncPair& q) { return q.id == p.id; })) syncPairs << p;
    }
    if (o.contains(QLatin1String("folder_links"))) {
        links = core::links::fromJson(o.value(QLatin1String("folder_links")).toObject());
    } else {                             // an older version's: one staging folder, one Ready folder, one place to send to
        const auto was = [&o](const char* k) { return o.value(QLatin1String(k)).toString(); };
        const core::links::Single one{was("staging_folder"), was("ready_folder"), was("transfer_from"), was("transfer_target"), was("transfer_server"), was("transfer_to"), was("transfer_folder")};
        links = one.isEmpty() ? core::links::Links() : core::links::takenOver(one);
    }
    chosenTargets = o.value(QLatin1String("chosen_targets")).toObject();
    targetRooms = o.value(QLatin1String("target_rooms")).toObject();
    QStringList media;                   // the ones the app comes with are about the server's own folders
    for (const core::SshProfile& p : std::as_const(servers))
        if (media.isEmpty() || p.name == currentServer) media = p.mediaPaths();
    savedCommands = core::commands::Store::fromJson(o.value(QLatin1String("saved_commands")).toObject(), media);
    schedulerJobs.clear();
    const QJsonObject jobs = o.value(QLatin1String("scheduler_jobs")).toObject();
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        const QJsonObject j = it.value().toObject();
        Watched w;
        w.tell = j.value(QLatin1String("tell")).toString(w.tell);
        w.told = qint64(j.value(QLatin1String("told")).toDouble());
        w.seen = qint64(j.value(QLatin1String("seen")).toDouble());
        w.asked = j.value(QLatin1String("asked")).toBool();
        schedulerJobs.insert(it.key(), w);
    }
    pick(transferMethod, {QStringLiteral("rsync"), QStringLiteral("sftp")}, QStringLiteral("rsync"));
    // Keep values sane even if the file was edited by hand.
    const Settings d;
    windowOpacity = qBound(30, windowOpacity, 100);
    parallel = qBound(1, parallel, 4);
    limitMBps = qBound(0, limitMBps, 1000);
    pauseSeconds = qBound(0, pauseSeconds, 600);
    retries = qBound(0, retries, 10);
    autoCheckHours = qBound(1, autoCheckHours, 168);
    pick(dataUnit, {QStringLiteral("auto"), QStringLiteral("KB"), QStringLiteral("MB"), QStringLiteral("GB"), QStringLiteral("TB")}, d.dataUnit);
    pick(speedUnit, {QStringLiteral("auto"), QStringLiteral("KB/s"), QStringLiteral("MB/s"), QStringLiteral("Mbit/s")}, d.speedUnit);
    pick(speedAverageSeconds, {5, 10, 30, 60}, d.speedAverageSeconds);
    pick(uploadedRange, {QStringLiteral("any"), QStringLiteral("week"), QStringLiteral("month"), QStringLiteral("year")}, d.uploadedRange);
    pick(startWith, {QStringLiteral("all"), QStringLiteral("newest10"), QStringLiteral("newest50"), QStringLiteral("none")}, d.startWith);
    pick(afterDownload, {QStringLiteral("nothing"), QStringLiteral("quit"), QStringLiteral("sleep"), QStringLiteral("shutdown")}, d.afterDownload);
    pick(stagingShow, {QStringLiteral("all"), QStringLiteral("needs"), QStringLiteral("ready"), QStringLiteral("done"), QStringLiteral("clash"),
                       QStringLiteral("sent"), QStringLiteral("out"), QStringLiteral("half")}, d.stagingShow);
    pick(wayShow, {QStringLiteral("today"), QStringLiteral("look"), QStringLiteral("way"), QStringLiteral("arrived"), QStringLiteral("out"), QStringLiteral("before")}, d.wayShow);
    stagingTab = qBound(0, stagingTab, 1);
    consoleTextSize = qBound(7, consoleTextSize, 28);
    pick(torrentsShow, {QStringLiteral("all"), QStringLiteral("downloading"), QStringLiteral("done"), QStringLiteral("paused")}, d.torrentsShow);
    return true;
}

bool Settings::save(const QString& path) const
{
    QJsonObject o;
    fields(const_cast<Settings&>(*this), [&](const char* k, auto& v) { put(o, k, v); });
    o[QLatin1String("channel_defaults")] = defaults.toJson();
    QJsonArray list;
    for (const core::SshProfile& p : servers) {
        list.append(p.toJson());
        core::SshSession::setReadOnly(p.name, p.readOnly);
    }
    o[QLatin1String("servers")] = list;
    o[QLatin1String("folder_links")] = core::links::toJson(links);
    o[QLatin1String("chosen_targets")] = chosenTargets;
    o[QLatin1String("target_rooms")] = targetRooms;
    QJsonArray pairs;
    for (const SyncPair& p : syncPairs) pairs.append(p.toJson());
    o[QLatin1String("sync_pairs")] = pairs;
    o[QLatin1String("saved_commands")] = savedCommands.toJson();
    QJsonObject jobs;
    for (auto it = schedulerJobs.cbegin(); it != schedulerJobs.cend(); ++it)
        jobs.insert(it.key(), QJsonObject{{QStringLiteral("tell"), it->tell}, {QStringLiteral("told"), double(it->told)}, {QStringLiteral("seen"), double(it->seen)}, {QStringLiteral("asked"), it->asked}});
    o[QLatin1String("scheduler_jobs")] = jobs;
    return core::kept::write(path, QJsonDocument(o).toJson(QJsonDocument::Indented));
}

void Settings::resetView()
{
    const Settings d;
    resetLayout();                         // (the theme stays: it isn't something that got into disorder)
    foldedCards = d.foldedCards;
    serverPreview = d.serverPreview;
    filesQuietDetails = d.filesQuietDetails;
    filesCommandRow = d.filesCommandRow;
    filesView = d.filesView;
    filesIconView = d.filesIconView;
    filesListView = d.filesListView;
    filesFolderViews.clear();
    filesParentRow = d.filesParentRow;
    filesColumnsOff.clear();
    filesActivity = d.filesActivity;
    lockCards = d.lockCards;
    snapCards = d.snapCards;
    lockedCards = d.lockedCards;
    sidebarHidden = d.sidebarHidden;
    detailedLog = d.detailedLog;
    alwaysOnTop = d.alwaysOnTop;
    showThumbnails = d.showThumbnails;
    windowOpacity = d.windowOpacity;
    dataUnit = d.dataUnit;
    speedUnit = d.speedUnit;
    speedAverageSeconds = d.speedAverageSeconds;
    uploadedRange = d.uploadedRange;
    stagingShow = d.stagingShow;
    wayShow = d.wayShow;
    torrentsShow = d.torrentsShow;
    consoleTextSize = d.consoleTextSize;
}

bool Settings::resetLayout()
{
    bool changed = false;
    // The cards' places, the dragged widths of columns and sidebar, and the lists that keep a dragged width.
    for (QStringList* list : {&leftCards, &rightCards, &stagingLeftCards, &stagingRightCards, &transferLeftCards, &transferRightCards,
                              &torrentsLeftCards, &torrentsRightCards, &networkLeftCards,
                              &networkRightCards, &panelWidths, &tablesKeepWidths}) {
        changed = changed || !list->isEmpty();
        list->clear();
    }
    for (auto& one : boardCards) {
        changed = changed || !one.second.isEmpty();
        one.second.clear();
    }
    // The lists' own states (also kept when nothing was dragged, so they don't count as a change).
    for (QByteArray* state : {&tableState, &stagingTableState, &wayTableState, &serverTableState, &filesSplit, &filesInnerSplit, &torrentsTableState,
                              &torrentSearchTableState, &transferTableState, &networkDevicesTableState, &networkHostsTableState, &ownVpnsTableState,
                              &tailscaleMachinesTableState, &tailscaleServicesTableState, &tailscaleUsersTableState, &tailscaleLogTableState,
                              &tailscaleKeysTableState, &dockerContainersTableState, &dockerStacksTableState, &dockerImagesTableState,
                              &dockerVolumesTableState, &dockerNetworksTableState})
        state->clear();
    for (auto& one : listStates) one.second.clear();
    return changed;
}

int Settings::panelWidth(const QString& key, int usual) const
{
    const QString prefix = key + QLatin1Char('=');
    for (const QString& e : panelWidths)
        if (e.startsWith(prefix)) {
            bool ok = false;
            const int px = e.mid(prefix.size()).toInt(&ok);
            return ok && px > 0 ? px : usual;
        }
    return usual;
}

void Settings::setPanelWidth(const QString& key, int px)
{
    const QString prefix = key + QLatin1Char('=');
    panelWidths.erase(std::remove_if(panelWidths.begin(), panelWidths.end(), [&](const QString& e) { return e.startsWith(prefix); }),
                      panelWidths.end());
    if (px > 0) panelWidths << prefix + QString::number(px);
}

QStringList* Settings::cardOrder(const QString& page, bool left)
{
    if (page == QLatin1String("youtube")) return left ? &leftCards : &rightCards;
    if (page == QLatin1String("staging")) return left ? &stagingLeftCards : &stagingRightCards;
    if (page == QLatin1String("torrents")) return left ? &torrentsLeftCards : &torrentsRightCards;
    if (page == QLatin1String("transfer")) return left ? &transferLeftCards : &transferRightCards;
    if (page == QLatin1String("network")) return left ? &networkLeftCards : &networkRightCards;
    return &boardCards[page + (left ? QStringLiteral("/left") : QStringLiteral("/right"))];
}

void Settings::resetOptions()
{
    const Settings d;
    writeNfo = d.writeNfo;
    saveArt = d.saveArt;
    embedChapters = d.embedChapters;
    embedSubtitles = d.embedSubtitles;
    const QString keepFolder = defaults.folder;   // the library folder is the user's own choice: kept
    defaults = d.defaults;
    defaults.folder = keepFolder;
    startWith = d.startWith;
    parallel = d.parallel;
    limitMBps = d.limitMBps;
    pauseSeconds = d.pauseSeconds;
    retries = d.retries;
    autoCheck = d.autoCheck;
    autoCheckHours = d.autoCheckHours;
    jellyfinRefresh = d.jellyfinRefresh;
    jellyfinUrl = d.jellyfinUrl;
    cookiesBrowser = d.cookiesBrowser;
    autoUpdateTools = d.autoUpdateTools;
    tellFailed = d.tellFailed;
    tellDone = d.tellDone;
    tellLook = d.tellLook;
    quietHours = d.quietHours;
    keepRunning = d.keepRunning;
    healthOn = d.healthOn;
    shortcuts = d.shortcuts;
}

void Settings::restoreOptions(const Settings& b)
{
    // Only what the Settings window edits: the rest (the torrent engine's port, the servers, card orders, ...) may
    // have been changed elsewhere meanwhile and stays.
    defaults.folder = b.defaults.folder;
    defaults.naming = b.defaults.naming;
    defaults.quality = b.defaults.quality;
    defaults.format = b.defaults.format;
    defaults.subtitles = b.defaults.subtitles;
    defaults.sponsors = b.defaults.sponsors;
    defaults.newKinds = b.defaults.newKinds;
    defaults.keepNewest = b.defaults.keepNewest;
    writeNfo = b.writeNfo;
    saveArt = b.saveArt;
    embedChapters = b.embedChapters;
    embedSubtitles = b.embedSubtitles;
    startWith = b.startWith;
    parallel = b.parallel;
    limitMBps = b.limitMBps;
    pauseSeconds = b.pauseSeconds;
    retries = b.retries;
    autoCheck = b.autoCheck;
    autoCheckHours = b.autoCheckHours;
    jellyfinRefresh = b.jellyfinRefresh;
    jellyfinUrl = b.jellyfinUrl;
    cookiesBrowser = b.cookiesBrowser;
    autoUpdateTools = b.autoUpdateTools;
    tellFailed = b.tellFailed;
    tellDone = b.tellDone;
    tellLook = b.tellLook;
    quietHours = b.quietHours;
    keepRunning = b.keepRunning;
    healthOn = b.healthOn;
    shortcuts = b.shortcuts;
}
