// Sync through a synced folder (OneDrive, Dropbox, ...), a Windows stand-in for upstream iCloud sync.
// Each machine writes its own `<folder>\NanoCast\<machine-id>.tinycast` (upstream's backup format, built
// with backup.h) and pulls the other machines' files, merging the slices upstream syncs.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdint>
#include <atomic>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "backup.h"

namespace sync {

constexpr double kDebounceSeconds = 60;
constexpr double kTombstoneDays = 90;
constexpr double kTombstoneSeconds = kTombstoneDays * 86400;
constexpr wchar_t kSubfolder[] = L"NanoCast";
constexpr wchar_t kIdentityFile[] = L"sync-device.json";
constexpr wchar_t kStateFile[] = L"sync-state.json";
constexpr char kTombstonesEntry[] = "sync-tombstones.json";

inline std::wstring fold(const std::wstring& s) {
    std::wstring out = s;
    for (auto& c : out) c = (wchar_t)towlower(c);
    return out;
}

inline bool validMachineId(const std::wstring& id) {
    if (id.empty() || id.size() > 64) return false;
    for (wchar_t c : id)
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'-' ||
              c == L'_'))
            return false;
    return true;
}

inline std::wstring randomId() {
    BYTE bytes[16] = {};
    if (BCryptGenRandom(nullptr, bytes, sizeof bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        ULONGLONG seed = GetTickCount64() ^ ((ULONGLONG)GetCurrentProcessId() << 32);
        for (size_t i = 0; i < sizeof bytes; ++i) {
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            bytes[i] = (BYTE)(seed >> 33);
        }
    }
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (BYTE b : bytes) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return backup::wide(out);
}

inline std::wstring computerName() {
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD n = (DWORD)std::size(name);
    if (GetComputerNameW(name, &n) && n > 0) return std::wstring(name, n);
    return L"This PC";
}

struct Identity {
    std::wstring id, name;
};

inline std::wstring identityPath(const std::wstring& dataDir) { return dataDir + L"\\" + kIdentityFile; }

inline bool loadIdentity(const std::wstring& dataDir, Identity& out) {
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(identityPath(dataDir), bytes, 64u << 10)) return false;
    auto json = backup::parseJson(backup::utf8(backup::decodeText(bytes)));
    if (!json || json->kind != backup::Json::Kind::Object) return false;
    auto id = backup::jsonWide(&*json, "id");
    if (!id || !validMachineId(*id)) return false;
    auto name = backup::jsonWide(&*json, "name");
    out.id = *id;
    out.name = name && !name->empty() ? *name : computerName();
    return true;
}

inline bool saveIdentity(const std::wstring& dataDir, const Identity& id) {
    backup::Json j = backup::Json::objectValue();
    j.object["id"] = backup::wideJson(id.id);
    j.object["name"] = backup::wideJson(id.name);
    return backup::writeFileTextAtomic(identityPath(dataDir), backup::wide(backup::dumpJson(j, true)), false);
}

inline Identity loadOrCreateIdentity(const std::wstring& dataDir) {
    Identity id;
    if (loadIdentity(dataDir, id)) return id;
    id.id = randomId();
    id.name = computerName();
    saveIdentity(dataDir, id);
    return id;
}

struct PeerState {
    std::string hash;  // SHA-256 of the peer's last applied file
    long long mtime = 0;
    std::wstring name;
    double lastSeen = 0;
};

struct Tombstone {
    double at = 0;
    std::wstring by;  // machine id of the PC that deleted the item
};

inline bool tombstoneNewer(const Tombstone& a, const Tombstone& b) {
    if (a.at != b.at) return a.at > b.at;
    return a.by > b.by;
}

// Last-writer-wins for a deletion vs an item: timestamp first, then PC id. Larger PC id wins ties.
inline bool tombstoneBeats(const Tombstone& t, double itemTime, const std::wstring& itemBy) {
    if (t.at != itemTime) return t.at > itemTime;
    return t.by > itemBy;
}

struct State {
    std::string lastPushHash;
    double lastPushAt = 0, lastPullAt = 0;
    std::wstring lastError;
    std::map<std::wstring, PeerState> peers;
    std::map<std::wstring, Tombstone> tombstones;
    std::set<std::wstring> known;  // item keys present at the last local scan/push, to spot local deletions
};

inline std::wstring statePath(const std::wstring& dataDir) { return dataDir + L"\\" + kStateFile; }

inline std::optional<State> parseState(const std::string& text) {
    auto json = backup::parseJson(text);
    if (!json || json->kind != backup::Json::Kind::Object) return std::nullopt;
    State state;
    if (const backup::Json* v = json->get("lastPushHash"); v && v->kind == backup::Json::Kind::String)
        state.lastPushHash = v->string;
    if (const backup::Json* v = json->get("lastPushAt"); v && v->kind == backup::Json::Kind::Number)
        state.lastPushAt = v->isInteger ? (double)v->integer : v->number;
    if (const backup::Json* v = json->get("lastPullAt"); v && v->kind == backup::Json::Kind::Number)
        state.lastPullAt = v->isInteger ? (double)v->integer : v->number;
    if (auto e = backup::jsonWide(&*json, "lastError")) state.lastError = *e;
    if (const backup::Json* peers = json->get("peers"); peers && peers->kind == backup::Json::Kind::Object) {
        for (auto& [key, value] : peers->object) {
            if (value.kind != backup::Json::Kind::Object) continue;
            PeerState p;
            if (const backup::Json* h = value.get("hash"); h && h->kind == backup::Json::Kind::String) p.hash = h->string;
            if (const backup::Json* m = value.get("mtime"); m && m->kind == backup::Json::Kind::Number)
                p.mtime = m->isInteger ? m->integer : (long long)m->number;
            if (auto n = backup::jsonWide(&value, "name")) p.name = *n;
            if (const backup::Json* s = value.get("lastSeen"); s && s->kind == backup::Json::Kind::Number)
                p.lastSeen = s->isInteger ? (double)s->integer : s->number;
            state.peers[backup::wide(key)] = std::move(p);
        }
    }
    if (const backup::Json* tombs = json->get("tombstones"); tombs && tombs->kind == backup::Json::Kind::Object) {
        for (auto& [key, value] : tombs->object) {
            if (value.kind != backup::Json::Kind::Object) continue;
            Tombstone t;
            if (const backup::Json* a = value.get("at"); a && a->kind == backup::Json::Kind::Number)
                t.at = a->isInteger ? (double)a->integer : a->number;
            if (auto by = backup::jsonWide(&value, "by")) t.by = *by;
            if (t.at > 0 && !key.empty()) state.tombstones[backup::wide(key)] = std::move(t);
        }
    }
    if (const backup::Json* known = json->get("known"); known && known->kind == backup::Json::Kind::Array)
        for (auto& item : known->array)
            if (item.kind == backup::Json::Kind::String && !item.string.empty())
                state.known.insert(backup::wide(item.string));
    return state;
}

inline bool saveState(const std::wstring& dataDir, const State& state) {
    backup::Json j = backup::Json::objectValue();
    j.object["lastPushHash"] = backup::Json::stringValue(state.lastPushHash);
    j.object["lastPushAt"] = backup::Json::intValue((long long)state.lastPushAt);
    j.object["lastPullAt"] = backup::Json::intValue((long long)state.lastPullAt);
    j.object["lastError"] = backup::wideJson(state.lastError);
    backup::Json peers = backup::Json::objectValue();
    for (auto& [id, p] : state.peers) {
        backup::Json o = backup::Json::objectValue();
        o.object["hash"] = backup::Json::stringValue(p.hash);
        o.object["mtime"] = backup::Json::intValue(p.mtime);
        o.object["name"] = backup::wideJson(p.name);
        o.object["lastSeen"] = backup::Json::intValue((long long)p.lastSeen);
        peers.object[backup::utf8(id)] = std::move(o);
    }
    j.object["peers"] = std::move(peers);
    backup::Json tombs = backup::Json::objectValue();
    for (auto& [key, t] : state.tombstones) {
        backup::Json o = backup::Json::objectValue();
        o.object["at"] = backup::Json::intValue((long long)t.at);
        o.object["by"] = backup::wideJson(t.by);
        tombs.object[backup::utf8(key)] = std::move(o);
    }
    j.object["tombstones"] = std::move(tombs);
    backup::Json known = backup::Json::arrayValue();
    for (auto& key : state.known) known.array.push_back(backup::wideJson(key));
    j.object["known"] = std::move(known);
    return backup::writeFileTextAtomic(statePath(dataDir), backup::wide(backup::dumpJson(j, true)), false);
}

inline bool loadState(const std::wstring& dataDir, State& out) {
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(statePath(dataDir), bytes, 4u << 20)) return false;
    auto parsed = parseState(backup::utf8(backup::decodeText(bytes)));
    if (!parsed) return false;
    out = std::move(*parsed);
    return true;
}

// Debounce: push only once local edits have settled for kDebounceSeconds. Clock is passed in so tests can fake it.
struct Debouncer {
    bool pending = false;
    double dueAt = 0;
    void note(double now) {
        pending = true;
        dueAt = now + kDebounceSeconds;
    }
    bool due(double now) const { return pending && now >= dueAt; }
    void clear() { pending = false; }
};

struct FileSig {
    long long mtime = 0;
    unsigned long long size = 0;
    bool operator==(const FileSig&) const = default;
};
struct LocalState {
    std::map<std::wstring, FileSig> files;
    bool operator==(const LocalState&) const = default;
};

inline FileSig fileSig(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return {};
    ULARGE_INTEGER size{};
    size.LowPart = fad.nFileSizeLow;
    size.HighPart = fad.nFileSizeHigh;
    ULARGE_INTEGER ticks{};
    ticks.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    ticks.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    return {(long long)ticks.QuadPart, size.QuadPart};
}

inline long long fileMtimeSeconds(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return 0;
    return (long long)backup::fileTimeToUnix(fad.ftLastWriteTime);
}

// Synced slices; ranking and custom commands stay local, and only pinned clips are shared from clipboard history.
inline LocalState scanLocal(const std::wstring& dataDir) {
    LocalState state;
    for (auto* name : {L"settings.ini", L"snippets.ini", L"clipboard.bin"})
        state.files[name] = fileSig(dataDir + L"\\" + name);
    std::wstring notesDir = dataDir + L"\\notes";
    for (auto& name : backup::listDirectoryFiles(notesDir, L"*.md"))
        state.files[L"notes\\" + name] = fileSig(notesDir + L"\\" + name);
    return state;
}

inline std::wstring ownFilePath(const std::wstring& folder, const std::wstring& machineId) {
    return folder + L"\\" + kSubfolder + L"\\" + machineId + L".tinycast";
}

// Item keys for tombstones. Names are folded the same way as merge comparisons (case-insensitive on Windows).
inline std::wstring generalKey(const wchar_t* name) { return std::wstring(L"general:") + name; }
inline std::wstring hotkeyKey(const std::wstring& target) { return L"hotkey:" + fold(target); }
inline std::wstring aliasKey(const std::wstring& name) { return L"alias:" + fold(name); }
inline std::wstring favoriteKey(const std::wstring& target) { return L"favorite:" + fold(target); }
inline std::wstring quicklinkKey(const std::wstring& name) { return L"quicklink:" + fold(name); }
inline std::wstring snippetKey(const std::wstring& name) { return L"snippet:" + fold(name); }
inline std::wstring noteKey(const std::wstring& name) { return L"note:" + fold(name); }

inline std::wstring clipKeyMaterial(const std::wstring& material) {
    std::string bytes = backup::utf8(material);
    return L"clip:" + clip::hashBytes(bytes.data(), bytes.size());
}

// Incoming entries from a parsed bundle carry their full text inline.
inline std::wstring clipKey(const clip::Entry& e) {
    std::wstring material;
    if (e.kind == clip::Kind::Text) {
        material = L"text\n" + e.text;
    } else if (e.kind == clip::Kind::Files) {
        material = L"files\n";
        for (auto& path : e.paths) {
            material += path;
            material += L'\n';
        }
    } else {
        material = L"image\n" + e.hash;
    }
    return clipKeyMaterial(material);
}

inline std::wstring clipKey(const clip::History& h, const clip::Entry& e) {
    if (e.kind == clip::Kind::Text) {
        std::wstring text;
        if (!h.loadText(e, text)) return {};
        return clipKeyMaterial(L"text\n" + text);
    }
    return clipKey(e);
}

inline std::map<std::wstring, double> itemTimes(const backup::Model& local, const std::wstring& dataDir) {
    std::map<std::wstring, double> times;
    double settingsTime = (double)fileMtimeSeconds(dataDir + L"\\settings.ini");
    double snippetsTime = (double)fileMtimeSeconds(dataDir + L"\\snippets.ini");
    if (!local.hotkey.empty()) times[generalKey(L"hotkey")] = settingsTime;
    if (!local.clipboardHotkey.empty()) times[generalKey(L"clipboardHotkey")] = settingsTime;
    for (auto& [key, target] : local.hotkeys) times[hotkeyKey(target)] = settingsTime;
    for (auto& a : local.aliases) times[aliasKey(a.name)] = settingsTime;
    for (auto& fav : local.favorites) times[favoriteKey(fav)] = settingsTime;
    for (auto& [name, target] : local.quicklinks) times[quicklinkKey(name)] = settingsTime;
    for (auto& snippet : local.snippets) times[snippetKey(snippet.name)] = snippetsTime;
    for (auto& note : local.notes)
        times[noteKey(note.name)] = note.mtime > 0 ? (double)note.mtime : settingsTime;
    for (auto& entry : local.clips.entries)
        if (entry.isPinned())
            if (std::wstring key = clipKey(local.clips, entry); !key.empty()) times[key] = entry.pinnedAt;
    return times;
}

inline void pruneTombstones(std::map<std::wstring, Tombstone>& tombstones, double now) {
    for (auto it = tombstones.begin(); it != tombstones.end();) {
        if (now - it->second.at > kTombstoneSeconds) it = tombstones.erase(it);
        else ++it;
    }
}

inline void setKnown(State& state, const std::map<std::wstring, double>& times) {
    state.known.clear();
    for (auto& [key, time] : times) state.known.insert(key);
}

inline bool isClipKey(const std::wstring& key) { return key.rfind(L"clip:", 0) == 0; }

// A pinned text whose blob cannot be read has no key, so nobody can say which known clip it is.
inline bool hasUnreadablePin(const clip::History& h) {
    for (auto& entry : h.entries)
        if (entry.isPinned() && clipKey(h, entry).empty()) return true;
    return false;
}

// Called when the clipboard history was lost instead of cleared by the user: its pins must not count as deleted. The
// other PCs' files are read again, which brings back the pins they have.
inline void forgetClips(State& state) {
    std::erase_if(state.known, isClipKey);
    for (auto& [id, peer] : state.peers) peer.hash.clear();
}

// A key present at the last sync and gone now was deleted locally: record a tombstone, expired after 90 days.
inline void detectLocalDeletions(const backup::Model& local, const std::wstring& dataDir, double now,
                                 const Identity& identity, State& state) {
    pruneTombstones(state.tombstones, now);
    auto times = itemTimes(local, dataDir);
    bool unreadablePin = hasUnreadablePin(local.clips);
    std::vector<std::wstring> unsure;
    for (auto& key : state.known) {
        if (times.count(key)) continue;
        if (unreadablePin && isClipKey(key)) {
            unsure.push_back(key);
            continue;
        }
        Tombstone t{now, identity.id};
        auto it = state.tombstones.find(key);
        if (it == state.tombstones.end() || tombstoneNewer(t, it->second)) state.tombstones[key] = t;
    }
    for (auto& [key, time] : times) {
        auto it = state.tombstones.find(key);
        if (it != state.tombstones.end() && !tombstoneBeats(it->second, time, identity.id))
            state.tombstones.erase(it);
    }
    setKnown(state, times);
    state.known.insert(unsure.begin(), unsure.end());
}

inline std::wstring manifestDevice(const backup::Bundle& bundle) {
    auto it = bundle.find("manifest.json");
    if (it == bundle.end()) return L"";
    auto json = backup::parseJson(it->second.data);
    if (!json || json->kind != backup::Json::Kind::Object) return L"";
    auto device = backup::jsonWide(&*json, "device");
    return device ? *device : L"";
}

struct PushResult {
    bool ok = false, written = false;
    std::wstring hash, error;
};

inline bool push(const std::wstring& dataDir, const std::wstring& folder, const std::string& version, double now,
                 const Identity& identity, State& state, PushResult& out) {
    out = PushResult{};
    if (folder.empty() || !validMachineId(identity.id)) {
        out.error = L"Sync folder isn't set.";
        return false;
    }
    backup::Model model;
    std::wstring error;
    if (!backup::gatherFromDisk(dataDir, now, false, model, error, true)) {
        out.error = error;
        return false;
    }
    // Excluded: custom commands (they run code), ranking, and clipboard history; only pinned clips travel.
    std::erase_if(model.clips.entries, [](const clip::Entry& e) { return !e.isPinned(); });
    model.images.clear();
    for (auto& entry : model.clips.entries)
        if (entry.kind == clip::Kind::Image) {
            std::vector<BYTE> png;
            if (clip::readImage(dataDir + L"\\clips", entry.hash, png)) model.images[entry.hash] = std::move(png);
        }
    model.commands.clear();
    model.ranking.clear();
    model.clipboardHistory = true;
    detectLocalDeletions(model, dataDir, now, identity, state);
    backup::Bundle bundle;
    backup::ExportSummary summary;
    if (!backup::buildBundle(model, version, now, bundle, summary)) {
        out.error = L"Couldn't build the sync file.";
        return false;
    }
    if (auto it = bundle.find("manifest.json"); it != bundle.end()) {
        auto json = backup::parseJson(it->second.data);
        if (json && json->kind == backup::Json::Kind::Object) {
            json->object["device"] = backup::wideJson(identity.name);
            it->second.data = backup::dumpJson(*json, true) + "\n";
        }
    }
    // Older NanoCast versions ignore this extra bundle entry, so bundles without it still merge as before.
    if (!state.tombstones.empty()) {
        backup::Json j = backup::Json::objectValue();
        j.object["version"] = backup::Json::intValue(1);
        backup::Json tombs = backup::Json::objectValue();
        for (auto& [key, t] : state.tombstones) {
            backup::Json o = backup::Json::objectValue();
            o.object["at"] = backup::Json::intValue((long long)t.at);
            o.object["by"] = backup::wideJson(t.by);
            tombs.object[backup::utf8(key)] = std::move(o);
        }
        j.object["tombstones"] = std::move(tombs);
        bundle[kTombstonesEntry] = backup::BundleFile{backup::dumpJson(j, true) + "\n", 0};
    }
    std::vector<uint8_t> bytes;
    std::string packError;
    if (!backup::packArchive(bundle, bytes, packError)) {
        out.error = L"Couldn't write the sync file.";
        return false;
    }
    std::wstring hash = clip::hashBytes(bytes.data(), bytes.size());
    out.hash = hash;
    std::wstring dir = folder + L"\\" + kSubfolder;
    if (!backup::ensureDirectory(dir)) {
        out.error = L"Couldn't create the sync folder.";
        return false;
    }
    std::wstring path = ownFilePath(folder, identity.id);
    std::string hashUtf8 = backup::utf8(hash);
    if (state.lastPushHash == hashUtf8 && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        state.lastPushAt = now;
    } else if (!backup::writeFileBytesAtomic(path, bytes.data(), bytes.size())) {
        out.error = L"Couldn't write the sync file.";
        return false;
    } else {
        out.written = true;
        state.lastPushHash = hashUtf8;
        state.lastPushAt = now;
    }
    out.ok = true;
    state.lastError.clear();
    saveState(dataDir, state);
    return true;
}

struct MergePlan {
    backup::ModelPatch patch;
    std::vector<snippets::Snippet> replaceSnippets;
    std::vector<backup::NoteFile> updateNotes;
    std::vector<std::wstring> deleteNotes, deleteSnippets, removeHotkeyTargets, deleteClipKeys;
    std::vector<backup::ClipImport> upsertClips;
    int changes = 0;
};

// Last-writer-wins: timestamp first, then the writer's PC id so every PC picks the same winner on ties.
inline bool peerWins(double peerTime, const std::wstring& peerId, double localTime, const std::wstring& localId) {
    if (peerTime != localTime) return peerTime > localTime;
    return peerId > localId;
}

// Upstream syncs per-item last-writer-wins for settings, quicklinks, snippets and notes, and the whole
// favorites list as one record; only synced slices are merged here. Tombstones delete items unless a newer
// edit (or equal timestamp with a larger PC id) resurrects them.
inline void planMerge(const backup::Model& local, const backup::PreparedRestore& peer, const std::wstring& dataDir,
                      double peerTime, const std::wstring& localId, const std::wstring& peerId,
                      std::map<std::wstring, Tombstone>& tombstones, MergePlan& plan) {
    const backup::ModelPatch& incoming = peer.patch;
    double localSettingsTime = (double)fileMtimeSeconds(dataDir + L"\\settings.ini");
    double localSnippetsTime = (double)fileMtimeSeconds(dataDir + L"\\snippets.ini");

    // Peer items and local items are checked against the merged tombstone map; a winning item clears the tombstone.
    auto incomingAllowed = [&](const std::wstring& key, double time) {
        auto it = tombstones.find(key);
        if (it == tombstones.end()) return true;
        if (tombstoneBeats(it->second, time, peerId)) return false;
        tombstones.erase(it);
        return true;
    };
    auto localDeleted = [&](const std::wstring& key, double time) {
        auto it = tombstones.find(key);
        if (it == tombstones.end()) return false;
        if (tombstoneBeats(it->second, time, localId)) return true;
        tombstones.erase(it);
        return false;
    };

    std::wstring effectiveHotkey = local.hotkey, effectiveClipHotkey = local.clipboardHotkey;
    bool hotkeyChanged = false, clipHotkeyChanged = false;
    auto applyGeneralDeletion = [&](const wchar_t* name, std::wstring& effective, bool& changed) {
        if (effective.empty()) return;
        if (localDeleted(generalKey(name), localSettingsTime)) {
            effective.clear();
            changed = true;
            ++plan.changes;
        }
    };
    applyGeneralDeletion(L"hotkey", effectiveHotkey, hotkeyChanged);
    applyGeneralDeletion(L"clipboardHotkey", effectiveClipHotkey, clipHotkeyChanged);
    auto mergeGeneral = [&](const std::optional<std::wstring>& value, const wchar_t* name, std::wstring& effective,
                            bool& changed) {
        if (!value || *value == effective) return;
        if (!incomingAllowed(generalKey(name), peerTime)) return;
        if (effective.empty() || peerWins(peerTime, peerId, localSettingsTime, localId)) {
            effective = *value;
            changed = true;
            ++plan.changes;
        }
    };
    mergeGeneral(incoming.hotkey, L"hotkey", effectiveHotkey, hotkeyChanged);
    mergeGeneral(incoming.clipboardHotkey, L"clipboardHotkey", effectiveClipHotkey, clipHotkeyChanged);
    if (hotkeyChanged) plan.patch.hotkey = effectiveHotkey;
    if (clipHotkeyChanged) plan.patch.clipboardHotkey = effectiveClipHotkey;

    {
        std::map<std::wstring, std::pair<std::wstring, std::wstring>> byTarget;  // folded target -> binding, target
        std::set<std::wstring> removedTargets;
        for (auto& [binding, target] : local.hotkeys) {
            std::wstring tf = fold(target);
            if (localDeleted(hotkeyKey(target), localSettingsTime)) {
                removedTargets.insert(tf);
                ++plan.changes;
            } else {
                byTarget[tf] = {binding, target};
            }
        }
        std::vector<std::pair<std::wstring, std::wstring>> apply;
        if (incoming.hotkeyLines) {
            for (auto& [binding, target] : *incoming.hotkeyLines) {
                std::wstring tf = fold(target);
                auto it = byTarget.find(tf);
                if (!incomingAllowed(hotkeyKey(target), peerTime)) continue;
                if (it == byTarget.end()) {
                    apply.push_back({binding, target});
                    byTarget[tf] = {binding, target};
                    removedTargets.erase(tf);
                    ++plan.changes;
                } else if (it->second.first != binding &&
                           peerWins(peerTime, peerId, localSettingsTime, localId)) {
                    apply.push_back({binding, target});
                    it->second = {binding, target};
                    removedTargets.erase(tf);
                    ++plan.changes;
                }
            }
        }
        if (!apply.empty()) plan.patch.hotkeyLines = std::move(apply);
        for (auto& tf : removedTargets) plan.removeHotkeyTargets.push_back(tf);
    }

    {
        std::vector<userlists::Alias> merged;
        bool changed = false;
        for (auto& a : local.aliases) {
            if (localDeleted(aliasKey(a.name), localSettingsTime)) {
                changed = true;
                ++plan.changes;
                continue;
            }
            merged.push_back(a);
        }
        std::map<std::wstring, size_t> byName;
        for (size_t i = 0; i < merged.size(); ++i) byName[fold(merged[i].name)] = i;
        if (incoming.aliases) {
            for (auto& a : *incoming.aliases) {
                std::wstring nameKey = fold(a.name);
                auto it = byName.find(nameKey);
                if (it == byName.end()) {
                    if (!incomingAllowed(aliasKey(a.name), peerTime)) continue;
                    byName[nameKey] = merged.size();
                    merged.push_back(a);
                    changed = true;
                    ++plan.changes;
                } else if (merged[it->second].target != a.target) {
                    if (incomingAllowed(aliasKey(a.name), peerTime) &&
                        peerWins(peerTime, peerId, localSettingsTime, localId)) {
                        merged[it->second].target = a.target;
                        changed = true;
                        ++plan.changes;
                    }
                }
            }
        }
        if (changed) plan.patch.aliases = std::move(merged);
    }

    {
        std::vector<std::wstring> merged;
        bool changed = false;
        for (auto& fav : local.favorites) {
            if (localDeleted(favoriteKey(fav), localSettingsTime)) {
                changed = true;
                ++plan.changes;
                continue;
            }
            merged.push_back(fav);
        }
        if (incoming.favorites) {
            std::vector<std::wstring> candidate;
            for (auto& fav : *incoming.favorites) {
                if (!incomingAllowed(favoriteKey(fav), peerTime)) continue;
                if (std::find(candidate.begin(), candidate.end(), fav) == candidate.end()) candidate.push_back(fav);
            }
            if (candidate != merged &&
                (merged.empty() || peerWins(peerTime, peerId, localSettingsTime, localId))) {
                merged = std::move(candidate);
                changed = true;
                ++plan.changes;
            }
        }
        if (changed) plan.patch.favorites = std::move(merged);
    }

    {
        std::vector<std::pair<std::wstring, std::wstring>> merged;
        bool changed = false;
        for (auto& [name, target] : local.quicklinks) {
            if (localDeleted(quicklinkKey(name), localSettingsTime)) {
                changed = true;
                ++plan.changes;
                continue;
            }
            merged.push_back({name, target});
        }
        std::map<std::wstring, size_t> byName;
        for (size_t i = 0; i < merged.size(); ++i) byName[fold(merged[i].first)] = i;
        if (incoming.quicklinks) {
            for (auto& [name, target] : *incoming.quicklinks) {
                std::wstring nameKey = fold(name);
                auto it = byName.find(nameKey);
                if (it == byName.end()) {
                    if (!incomingAllowed(quicklinkKey(name), peerTime)) continue;
                    byName[nameKey] = merged.size();
                    merged.push_back({name, target});
                    changed = true;
                    ++plan.changes;
                } else if (merged[it->second].second != target) {
                    if (incomingAllowed(quicklinkKey(name), peerTime) &&
                        peerWins(peerTime, peerId, localSettingsTime, localId)) {
                        merged[it->second].second = target;
                        changed = true;
                        ++plan.changes;
                    }
                }
            }
        }
        if (changed) plan.patch.quicklinks = std::move(merged);
    }

    {
        std::vector<snippets::Snippet> effective;
        for (auto& snippet : local.snippets) {
            if (localDeleted(snippetKey(snippet.name), localSnippetsTime)) {
                plan.deleteSnippets.push_back(snippet.name);
                ++plan.changes;
                continue;
            }
            effective.push_back(snippet);
        }
        std::map<std::wstring, size_t> localByName;
        for (size_t i = 0; i < effective.size(); ++i) localByName[fold(effective[i].name)] = i;
        std::map<std::wstring, size_t> placed;
        for (auto& snippet : incoming.snippets) {
            std::wstring key = fold(snippet.name);
            if (placed.count(key)) continue;  // duplicate in the peer file: first one wins
            auto it = localByName.find(key);
            if (it == localByName.end()) {
                if (!incomingAllowed(snippetKey(snippet.name), peerTime)) continue;
                std::erase_if(plan.deleteSnippets, [&](const std::wstring& name) { return fold(name) == key; });
                plan.patch.snippets.push_back(snippet);
                placed[key] = 0;
                ++plan.changes;
                continue;
            }
            const auto& current = effective[it->second];
            if (current.keyword == snippet.keyword && current.text == snippet.text) continue;
            if (!incomingAllowed(snippetKey(snippet.name), peerTime)) continue;
            if (peerWins(peerTime, peerId, localSnippetsTime, localId)) {
                plan.replaceSnippets.push_back(snippet);
                placed[key] = 0;
                ++plan.changes;
            }
        }
    }

    {
        std::vector<backup::NoteFile> effective;
        for (auto& note : local.notes) {
            double noteTime = note.mtime > 0 ? (double)note.mtime : localSettingsTime;
            if (localDeleted(noteKey(note.name), noteTime)) {
                plan.deleteNotes.push_back(note.name);
                ++plan.changes;
                continue;
            }
            effective.push_back(note);
        }
        std::map<std::wstring, size_t> localByName;
        for (size_t i = 0; i < effective.size(); ++i) localByName[fold(effective[i].name)] = i;
        for (auto& note : incoming.notes) {
            std::wstring key = fold(note.name);
            auto it = localByName.find(key);
            double peerNoteTime = note.mtime > 0 ? (double)note.mtime : peerTime;
            if (it == localByName.end()) {
                if (!incomingAllowed(noteKey(note.name), peerNoteTime)) continue;
                std::erase_if(plan.deleteNotes, [&](const std::wstring& name) { return fold(name) == key; });
                plan.patch.notes.push_back(note);
                ++plan.changes;
                continue;
            }
            const auto& current = effective[it->second];
            if (current.data == note.data) continue;
            double localNoteTime = current.mtime > 0 ? (double)current.mtime : localSettingsTime;
            if (!incomingAllowed(noteKey(note.name), peerNoteTime)) continue;
            if (peerWins(peerNoteTime, peerId, localNoteTime, localId)) {
                plan.updateNotes.push_back(note);
                ++plan.changes;
            }
        }
    }

    {
        for (auto& entry : local.clips.entries) {
            if (!entry.isPinned()) continue;
            std::wstring key = clipKey(local.clips, entry);
            if (localDeleted(key, entry.pinnedAt)) {
                plan.deleteClipKeys.push_back(key);
                ++plan.changes;
            }
        }
        std::set<std::wstring> placed;
        for (auto& imp : incoming.clips) {
            if (imp.entry.pinnedAt <= 0) continue;
            std::wstring key = clipKey(imp.entry);
            if (placed.count(key)) continue;
            if (!incomingAllowed(key, imp.entry.pinnedAt)) continue;
            bool localNewer = false;
            for (auto& e : local.clips.entries) {
                if (!e.isPinned() || clipKey(local.clips, e) != key) continue;
                if (!peerWins(imp.entry.pinnedAt, peerId, e.pinnedAt, localId)) localNewer = true;
                break;
            }
            if (localNewer) continue;
            std::erase(plan.deleteClipKeys, key);
            plan.upsertClips.push_back(imp);
            placed.insert(key);
            ++plan.changes;
        }
    }
}

inline std::vector<std::wstring> splitBodyLines(const std::wstring& text) {
    std::vector<std::wstring> lines;
    size_t start = 0, i = 0;
    while (i < text.size()) {
        if (text[i] == L'\r' || text[i] == L'\n') {
            lines.push_back(text.substr(start, i - start));
            if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            ++i;
            start = i;
        } else {
            ++i;
        }
    }
    lines.push_back(text.substr(start));
    if (!lines.empty() && lines.back().empty()) lines.pop_back();
    return lines;
}

inline bool replaceSnippetSection(const std::wstring& snippetsPath, const snippets::Snippet& snippet) {
    std::vector<BYTE> bytes;
    std::wstring text;
    if (GetFileAttributesW(snippetsPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!backup::readFileAll(snippetsPath, bytes, 4u << 20)) return false;
        text = backup::decodeText(bytes);
    }
    std::vector<std::wstring> lines = backup::splitIniLines(text);
    std::wstring header = L"[" + snippet.name + L"]";
    std::vector<std::wstring> replacement;
    replacement.push_back(header);
    if (!snippet.keyword.empty()) replacement.push_back(L"keyword=" + snippet.keyword);
    replacement.push_back(L"---");
    for (auto& line : splitBodyLines(snippet.text)) replacement.push_back(line);
    replacement.push_back(L"===");
    size_t start = (size_t)-1;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (_wcsicmp(userlists::trim(lines[i]).c_str(), header.c_str()) == 0) {
            start = i;
            break;
        }
    }
    if (start == (size_t)-1) {
        if (!lines.empty() && !userlists::trim(lines.back()).empty()) lines.push_back(L"");
        lines.insert(lines.end(), replacement.begin(), replacement.end());
    } else {
        size_t end = start + 1;
        bool closed = false;
        for (; end < lines.size(); ++end) {
            std::wstring t = userlists::trim(lines[end]);
            if (t == L"===") {
                ++end;
                closed = true;
                break;
            }
            if (!t.empty() && t.front() == L'[' && t.back() == L']') break;
        }
        if (!closed) end = (std::min)(end, lines.size());
        lines.erase(lines.begin() + (ptrdiff_t)start, lines.begin() + (ptrdiff_t)end);
        lines.insert(lines.begin() + (ptrdiff_t)start, replacement.begin(), replacement.end());
    }
    return backup::writeFileTextAtomic(snippetsPath, backup::joinIniLines(lines), false);
}

inline bool removeSnippetSection(const std::wstring& snippetsPath, const std::wstring& name) {
    if (GetFileAttributesW(snippetsPath.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(snippetsPath, bytes, 4u << 20)) return false;
    std::wstring text = backup::decodeText(bytes);
    std::vector<std::wstring> lines = backup::splitIniLines(text);
    std::wstring header = L"[" + name + L"]";
    size_t start = (size_t)-1;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (_wcsicmp(userlists::trim(lines[i]).c_str(), header.c_str()) == 0) {
            start = i;
            break;
        }
    }
    if (start == (size_t)-1) return true;
    size_t end = start + 1;
    for (; end < lines.size(); ++end) {
        std::wstring t = userlists::trim(lines[end]);
        if (t == L"===") {
            ++end;
            break;
        }
        if (!t.empty() && t.front() == L'[' && t.back() == L']') break;
    }
    lines.erase(lines.begin() + (ptrdiff_t)start, lines.begin() + (ptrdiff_t)end);
    return backup::writeFileTextAtomic(snippetsPath, backup::joinIniLines(lines), false);
}

inline bool removeHotkeyTargets(const std::wstring& settingsPath, const std::vector<std::wstring>& targets) {
    if (targets.empty() || GetFileAttributesW(settingsPath.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(settingsPath, bytes, 16u << 20)) return false;
    std::vector<std::wstring> lines = backup::splitIniLines(backup::decodeText(bytes));
    std::set<std::wstring> drop(targets.begin(), targets.end());
    std::vector<std::wstring> kept;
    bool inHotkeys = false;
    for (auto& line : lines) {
        std::wstring section;
        if (backup::iniSectionHeader(line, section)) {
            inHotkeys = _wcsicmp(section.c_str(), L"Hotkeys") == 0;
            kept.push_back(line);
            continue;
        }
        std::wstring key, value;
        if (inHotkeys && backup::iniKeyValue(line, key, value) && drop.count(fold(value))) continue;
        kept.push_back(line);
    }
    return backup::writeFileTextAtomic(settingsPath, backup::joinIniLines(kept), true);
}

inline bool applyClipChanges(const std::wstring& dataDir, const MergePlan& plan, std::wstring& error) {
    if (plan.deleteClipKeys.empty() && plan.upsertClips.empty()) return true;
    std::wstring clipsPath = dataDir + L"\\clipboard.bin";
    std::wstring clipsDir = dataDir + L"\\clips";
    clip::History history;
    clip::Loaded loaded;
    history = clip::load(clipsPath, clipsDir, &loaded);
    if (loaded == clip::Loaded::Busy || loaded == clip::Loaded::Damaged) {  // saving now would drop the whole history
        error = L"Couldn't read clipboard.bin.";
        return false;
    }
    history.dir = clipsDir;
    if (!plan.deleteClipKeys.empty()) {
        std::set<std::wstring> drop(plan.deleteClipKeys.begin(), plan.deleteClipKeys.end());
        for (size_t i = history.entries.size(); i-- > 0;)
            if (drop.count(clipKey(history, history.entries[i]))) history.eraseAt(i);
    }
    for (auto& imp : plan.upsertClips) {
        if (imp.entry.kind == clip::Kind::Image && !imp.png.empty())
            if (!clip::writeImage(clipsDir, imp.entry.hash, imp.png)) {
                error = L"Couldn't write synced clipboard images.";
                return false;
            }
        std::wstring key = clipKey(imp.entry);
        bool found = false;
        for (auto& e : history.entries) {
            if (clipKey(history, e) != key) continue;
            e.pinnedAt = imp.entry.pinnedAt;
            if (e.kind == clip::Kind::Image) {
                e.width = imp.entry.width;
                e.height = imp.entry.height;
                e.bytes = imp.entry.bytes;
            }
            found = true;
            break;
        }
        if (!found) {
            clip::Entry entry = imp.entry;
            if (!history.externalizeText(entry)) {
                error = L"Couldn't write synced clipboard text.";
                return false;
            }
            history.entries.insert(history.entries.begin(), std::move(entry));
        }
    }
    if (!clip::save(history, clipsPath)) {
        error = L"Couldn't save synced clipboard pins.";
        return false;
    }
    return true;
}

inline bool writeNoteUpdate(const std::wstring& dataDir, const backup::NoteFile& note, std::wstring& error) {
    if (!backup::safeWindowsFileName(note.name)) return true;
    std::wstring notesDir = dataDir + L"\\notes";
    backup::ensureDirectory(notesDir);
    std::wstring path = notesDir + L"\\" + note.name;
    if (!backup::writeFileBytesAtomic(path, note.data.data(), note.data.size())) {
        error = L"Couldn't write synced notes.";
        return false;
    }
    if (note.mtime > 0) {
        HANDLE f = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            ULARGE_INTEGER u{};
            u.QuadPart = (uint64_t)note.mtime * 10000000ULL + 116444736000000000ULL;
            FILETIME ft{u.LowPart, u.HighPart};
            SetFileTime(f, nullptr, nullptr, &ft);
            CloseHandle(f);
        }
    }
    return true;
}

inline bool applyPlan(const std::wstring& dataDir, const MergePlan& plan, double now,
                      backup::ImportSummary& summary, std::wstring& backupDir, std::wstring& error) {
    backup::PreparedRestore apply;
    apply.patch = plan.patch;
    if (!backup::applyRestoreDisk(dataDir, apply, summary, now, backupDir, error)) return false;
    for (auto& note : plan.updateNotes)
        if (!writeNoteUpdate(dataDir, note, error)) return false;
    std::wstring notesDir = dataDir + L"\\notes";
    for (auto& name : plan.deleteNotes) {
        if (!backup::safeWindowsFileName(name)) continue;
        std::wstring path = notesDir + L"\\" + name;
        if (!DeleteFileW(path.c_str())) {
            DWORD err = GetLastError();
            if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
                error = L"Couldn't delete synced notes.";
                return false;
            }
        }
    }
    std::wstring snippetsPath = dataDir + L"\\snippets.ini";
    for (auto& name : plan.deleteSnippets)
        if (!removeSnippetSection(snippetsPath, name)) {
            error = L"Couldn't write synced snippets.";
            return false;
        }
    for (auto& snippet : plan.replaceSnippets)
        if (!replaceSnippetSection(snippetsPath, snippet)) {
            error = L"Couldn't write synced snippets.";
            return false;
        }
    if (!removeHotkeyTargets(dataDir + L"\\settings.ini", plan.removeHotkeyTargets)) {
        error = L"Couldn't write synced hotkeys.";
        return false;
    }
    return applyClipChanges(dataDir, plan, error);
}

inline void parseTombstones(const std::string& text, const std::wstring& peerId,
                            std::map<std::wstring, Tombstone>& tombstones) {
    auto json = backup::parseJson(text);
    if (!json || json->kind != backup::Json::Kind::Object) return;
    const backup::Json* tombs = json->get("tombstones");
    if (!tombs || tombs->kind != backup::Json::Kind::Object) return;
    for (auto& [key, value] : tombs->object) {
        if (value.kind != backup::Json::Kind::Object) continue;
        std::wstring wideKey = backup::wide(key);
        if (wideKey.empty() || wideKey.size() > 512) continue;
        Tombstone t;
        if (const backup::Json* at = value.get("at"); at && at->kind == backup::Json::Kind::Number)
            t.at = at->isInteger ? (double)at->integer : at->number;
        if (t.at <= 0) continue;
        if (auto by = backup::jsonWide(&value, "by"); by && !by->empty()) t.by = *by;
        else t.by = peerId;
        auto it = tombstones.find(wideKey);
        if (it == tombstones.end() || tombstoneNewer(t, it->second)) tombstones[wideKey] = std::move(t);
    }
}

struct PullResult {
    bool changed = false, clipsChanged = false;
    int peersApplied = 0, peersSkipped = 0;
    int mergedItems = 0;
    std::wstring backupDir, error;
};

inline bool pull(const std::wstring& dataDir, const std::wstring& folder, double now, const Identity& identity,
                 State& state, PullResult& out) {
    out = PullResult{};
    if (folder.empty() || !validMachineId(identity.id)) {
        out.error = L"Sync folder isn't set.";
        return false;
    }
    backup::Model startLocal;
    std::wstring error;
    if (!backup::gatherFromDisk(dataDir, now, false, startLocal, error, true)) {
        out.error = state.lastError = error;
        return false;
    }
    detectLocalDeletions(startLocal, dataDir, now, identity, state);
    std::wstring dir = folder + L"\\" + kSubfolder;
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) {
        state.lastPullAt = now;
        state.lastError.clear();
        saveState(dataDir, state);
        return true;
    }
    auto names = backup::listDirectoryFiles(dir, L"*.tinycast");
    for (auto& name : names) {
        if (name.size() <= 9 || _wcsicmp(name.c_str() + name.size() - 9, L".tinycast") != 0) continue;
        std::wstring peerId = name.substr(0, name.size() - 9);
        if (!validMachineId(peerId) || _wcsicmp(peerId.c_str(), identity.id.c_str()) == 0) continue;
        std::wstring path = dir + L"\\" + name;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
            ++out.peersSkipped;
            continue;
        }
        int64_t mtime = backup::fileTimeToUnix(fad.ftLastWriteTime);
        std::vector<BYTE> bytes;
        if (!backup::readFileAll(path, bytes, 256u << 20) || bytes.empty()) {
            ++out.peersSkipped;  // locked or still being written: retried next pass
            continue;
        }
        std::string hash = backup::utf8(clip::hashBytes(bytes.data(), bytes.size()));
        auto seen = state.peers.find(peerId);
        if (seen != state.peers.end() && seen->second.hash == hash) {
            if (seen->second.mtime != mtime || seen->second.lastSeen != now) {
                seen->second.mtime = mtime;
                seen->second.lastSeen = now;
            }
            continue;
        }
        backup::PreparedRestore prepared;
        if (!backup::prepareRestoreFile(path, prepared, error)) {
            ++out.peersSkipped;  // partial or damaged: don't record the hash, so it is retried
            continue;
        }
        if (auto it = prepared.bundle.find(kTombstonesEntry); it != prepared.bundle.end())
            parseTombstones(it->second.data, peerId, state.tombstones);
        pruneTombstones(state.tombstones, now);
        double peerTime = prepared.manifest.createdAt > 0 ? prepared.manifest.createdAt : (double)mtime;
        backup::Model local;
        if (!backup::gatherFromDisk(dataDir, now, false, local, error, true)) {
            out.error = state.lastError = error;
            return false;
        }
        MergePlan plan;
        planMerge(local, prepared, dataDir, peerTime, identity.id, peerId, state.tombstones, plan);
        if (plan.changes > 0) {
            backup::ImportSummary summary;
            std::wstring backupDir;
            bool clips = !plan.upsertClips.empty() || !plan.deleteClipKeys.empty();
            if (!applyPlan(dataDir, plan, now, summary, backupDir, error)) {
                out.error = error;
                return false;
            }
            out.changed = true;
            out.clipsChanged = out.clipsChanged || clips;
            out.mergedItems += plan.changes;
            if (!backupDir.empty()) out.backupDir = backupDir;
            backup::Model after;
            if (backup::gatherFromDisk(dataDir, now, false, after, error, true)) setKnown(state, itemTimes(after, dataDir));
        }
        PeerState entry;
        entry.hash = hash;
        entry.mtime = mtime;
        entry.name = manifestDevice(prepared.bundle);
        if (entry.name.empty()) entry.name = peerId;
        entry.lastSeen = now;
        state.peers[peerId] = std::move(entry);
        ++out.peersApplied;
    }
    state.lastPullAt = now;
    state.lastError = out.error;
    saveState(dataDir, state);
    return out.error.empty();
}

struct StatusRow {
    std::wstring title, detail;
};

inline std::wstring formatTime(double epoch) {
    if (!(epoch > 0)) return L"Never";
    return backup::wide(backup::isoTime(epoch));
}

inline std::vector<StatusRow> statusRows(const State& state, const Identity& identity, const std::wstring& folder,
                                         bool enabled) {
    std::vector<StatusRow> rows;
    rows.push_back({L"Sync", enabled && !folder.empty() ? L"On" : L"Off"});
    rows.push_back({L"This PC", identity.name + L" (" + identity.id + L")"});
    rows.push_back({L"Folder", folder.empty() ? L"Not set" : folder});
    rows.push_back({L"Last push", formatTime(state.lastPushAt)});
    rows.push_back({L"Last pull", formatTime(state.lastPullAt)});
    for (auto& [id, peer] : state.peers)
        rows.push_back({L"Peer: " + (peer.name.empty() ? id : peer.name),
                        id + L", last seen " + formatTime(peer.lastSeen)});
    if (state.peers.size() == 0) rows.push_back({L"Peers", L"None yet"});
    if (!state.lastError.empty()) rows.push_back({L"Last error", state.lastError});
    return rows;
}

inline std::wstring statusText(const State& state, const Identity& identity, const std::wstring& folder, bool enabled) {
    std::wstring out;
    for (auto& row : statusRows(state, identity, folder, enabled)) {
        if (!out.empty()) out += L"\n";
        out += row.title + L": " + row.detail;
    }
    return out;
}

constexpr UINT kFallbackPollMs = 10 * 60 * 1000;

// One lightweight wait thread for the sync folder and the local data folder; posts `message` to `notify`
// with wParam 0 for a sync-folder change and 1 for a local-file change. Cloud clients sometimes write
// without notifications, so main.cpp keeps a slow fallback poll.
class FolderWatcher {
public:
    ~FolderWatcher() { stop(); }

    void stop() {
        if (stop_) SetEvent(stop_);
        if (thread_.joinable()) thread_.join();
        if (changeSync_ != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(changeSync_);
            changeSync_ = INVALID_HANDLE_VALUE;
        }
        if (changeLocal_ != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(changeLocal_);
            changeLocal_ = INVALID_HANDLE_VALUE;
        }
        if (stop_) {
            CloseHandle(stop_);
            stop_ = nullptr;
        }
    }

    bool start(const std::wstring& syncDir, const std::wstring& localDir, HWND notify, UINT message) {
        stop();
        if (!notify) return false;
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stop_) return false;
        const DWORD flags = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
                            FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_CREATION;
        if (!syncDir.empty()) changeSync_ = FindFirstChangeNotificationW(syncDir.c_str(), FALSE, flags);
        if (!localDir.empty()) changeLocal_ = FindFirstChangeNotificationW(localDir.c_str(), TRUE, flags);
        if (changeSync_ == INVALID_HANDLE_VALUE && changeLocal_ == INVALID_HANDLE_VALUE) {
            stop();
            return false;
        }
        HANDLE stopEvent = stop_, syncH = changeSync_, localH = changeLocal_;
        try {
            thread_ = std::thread([stopEvent, syncH, localH, notify, message] {
                HANDLE handles[3];
                int sources[3];
                while (true) {
                    DWORD n = 0;
                    handles[n] = stopEvent;
                    sources[n++] = -1;
                    if (syncH != INVALID_HANDLE_VALUE) {
                        handles[n] = syncH;
                        sources[n++] = 0;
                    }
                    if (localH != INVALID_HANDLE_VALUE) {
                        handles[n] = localH;
                        sources[n++] = 1;
                    }
                    DWORD r = WaitForMultipleObjects(n, handles, FALSE, INFINITE);
                    if (r == WAIT_OBJECT_0 || r >= WAIT_OBJECT_0 + n) break;
                    DWORD idx = r - WAIT_OBJECT_0;
                    int source = sources[idx];
                    if (source == 0) {
                        if (!FindNextChangeNotification(syncH)) break;
                    } else if (source == 1) {
                        if (!FindNextChangeNotification(localH)) break;
                    }
                    if (!PostMessageW(notify, message, (WPARAM)source, 0)) break;
                }
            });
        } catch (...) {
            stop();
            return false;
        }
        return true;
    }

private:
    HANDLE stop_ = nullptr, changeSync_ = INVALID_HANDLE_VALUE, changeLocal_ = INVALID_HANDLE_VALUE;
    std::thread thread_;
};

}  // namespace sync
