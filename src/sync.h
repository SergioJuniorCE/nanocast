// Sync through a synced folder (OneDrive, Dropbox, ...), a Windows stand-in for upstream iCloud sync.
// Each machine writes its own `<folder>\Tinycast\<machine-id>.tinycast` (upstream's backup format, built
// with backup.h) and pulls the other machines' files, merging the slices upstream syncs.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "backup.h"

namespace sync {

constexpr double kDebounceSeconds = 60;
constexpr wchar_t kSubfolder[] = L"Tinycast";
constexpr wchar_t kIdentityFile[] = L"sync-device.json";
constexpr wchar_t kStateFile[] = L"sync-state.json";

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

struct State {
    std::string lastPushHash;
    double lastPushAt = 0, lastPullAt = 0;
    std::wstring lastError;
    std::map<std::wstring, PeerState> peers;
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

// Only the slices upstream syncs; ranking and custom commands stay local, clipboard sync is opt-in upstream (off).
inline LocalState scanLocal(const std::wstring& dataDir) {
    LocalState state;
    for (auto* name : {L"settings.ini", L"snippets.ini"})
        state.files[name] = fileSig(dataDir + L"\\" + name);
    std::wstring notesDir = dataDir + L"\\notes";
    for (auto& name : backup::listDirectoryFiles(notesDir, L"*.md"))
        state.files[L"notes\\" + name] = fileSig(notesDir + L"\\" + name);
    return state;
}

inline std::wstring ownFilePath(const std::wstring& folder, const std::wstring& machineId) {
    return folder + L"\\" + kSubfolder + L"\\" + machineId + L".tinycast";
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
    if (!backup::gatherFromDisk(dataDir, now, false, model, error)) {
        out.error = error;
        return false;
    }
    // Excluded upstream: custom commands (they run code), ranking, copied files, and clipboard by default.
    model.clips = clip::History{};
    model.images.clear();
    model.commands.clear();
    model.ranking.clear();
    model.clipboardHistory = true;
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
    int changes = 0;
};

inline bool peerWins(double peerTime, const std::wstring& peerValue, double localTime, const std::wstring& localValue) {
    if (peerTime != localTime) return peerTime > localTime;
    return peerValue > localValue;
}

inline std::wstring joinList(const std::vector<std::wstring>& items) {
    std::wstring out;
    for (auto& item : items) {
        out += item;
        out += L'\n';
    }
    return out;
}

// Upstream syncs per-item last-writer-wins for settings, quicklinks, snippets and notes, and the whole
// favorites list as one record; only synced slices are merged here.
// shortcut: .tinycast snapshot files carry no tombstones, so deletions/clears on a peer are not propagated;
// move to per-item sync records if deletion sync matters.
inline void planMerge(const backup::Model& local, const backup::PreparedRestore& peer, const std::wstring& dataDir,
                      double peerTime, MergePlan& plan) {
    const backup::ModelPatch& incoming = peer.patch;
    double localSettingsTime = (double)fileMtimeSeconds(dataDir + L"\\settings.ini");
    double localSnippetsTime = (double)fileMtimeSeconds(dataDir + L"\\snippets.ini");

    auto addHotkey = [&](const std::optional<std::wstring>& value, const std::wstring& localValue,
                         std::optional<std::wstring>& patchValue) {
        if (!value || *value == localValue) return;
        if (localValue.empty() || peerWins(peerTime, *value, localSettingsTime, localValue)) {
            patchValue = *value;
            ++plan.changes;
        }
    };
    addHotkey(incoming.hotkey, local.hotkey, plan.patch.hotkey);
    addHotkey(incoming.clipboardHotkey, local.clipboardHotkey, plan.patch.clipboardHotkey);

    if (incoming.hotkeyLines && !incoming.hotkeyLines->empty()) {
        std::map<std::wstring, std::pair<std::wstring, std::wstring>> byTarget;
        for (auto& [key, target] : local.hotkeys) byTarget[fold(target)] = {key, target};
        std::vector<std::pair<std::wstring, std::wstring>> apply;
        for (auto& [key, target] : *incoming.hotkeyLines) {
            auto it = byTarget.find(fold(target));
            if (it == byTarget.end()) {
                apply.push_back({key, target});
                byTarget[fold(target)] = {key, target};
            } else if (it->second.first != key &&
                       peerWins(peerTime, key, localSettingsTime, it->second.first)) {
                apply.push_back({key, target});
                it->second = {key, target};
            }
        }
        if (!apply.empty()) {
            plan.patch.hotkeyLines = std::move(apply);
            ++plan.changes;
        }
    }

    if (incoming.aliases && !incoming.aliases->empty()) {
        auto merged = local.aliases;
        std::map<std::wstring, size_t> byName;
        for (size_t i = 0; i < merged.size(); ++i) byName[fold(merged[i].name)] = i;
        bool changed = false;
        for (auto& a : *incoming.aliases) {
            auto it = byName.find(fold(a.name));
            if (it == byName.end()) {
                byName[fold(a.name)] = merged.size();
                merged.push_back(a);
                changed = true;
            } else if (merged[it->second].target != a.target &&
                       peerWins(peerTime, a.target, localSettingsTime, merged[it->second].target)) {
                merged[it->second].target = a.target;
                changed = true;
            }
        }
        if (changed) {
            plan.patch.aliases = std::move(merged);
            ++plan.changes;
        }
    }

    if (incoming.favorites && !incoming.favorites->empty() && *incoming.favorites != local.favorites) {
        if (local.favorites.empty() || peerWins(peerTime, joinList(*incoming.favorites), localSettingsTime,
                                                joinList(local.favorites))) {
            plan.patch.favorites = *incoming.favorites;
            ++plan.changes;
        }
    }

    if (incoming.quicklinks && !incoming.quicklinks->empty()) {
        auto merged = local.quicklinks;
        std::map<std::wstring, size_t> byName;
        for (size_t i = 0; i < merged.size(); ++i) byName[fold(merged[i].first)] = i;
        bool changed = false;
        for (auto& [name, target] : *incoming.quicklinks) {
            auto it = byName.find(fold(name));
            if (it == byName.end()) {
                byName[fold(name)] = merged.size();
                merged.push_back({name, target});
                changed = true;
            } else if (merged[it->second].second != target &&
                       peerWins(peerTime, target, localSettingsTime, merged[it->second].second)) {
                merged[it->second].second = target;
                changed = true;
            }
        }
        if (changed) {
            plan.patch.quicklinks = std::move(merged);
            ++plan.changes;
        }
    }

    if (!incoming.snippets.empty()) {
        std::map<std::wstring, size_t> localByName;
        for (size_t i = 0; i < local.snippets.size(); ++i) localByName[fold(local.snippets[i].name)] = i;
        std::map<std::wstring, size_t> placed;
        for (auto& snippet : incoming.snippets) {
            std::wstring key = fold(snippet.name);
            if (placed.count(key)) continue;  // duplicate in the peer file: first one wins
            auto it = localByName.find(key);
            if (it == localByName.end()) {
                plan.patch.snippets.push_back(snippet);
                placed[key] = 0;
                ++plan.changes;
                continue;
            }
            const auto& current = local.snippets[it->second];
            if (current.keyword == snippet.keyword && current.text == snippet.text) continue;
            std::wstring peerValue = snippet.keyword + L"\n" + snippet.text;
            std::wstring localValue = current.keyword + L"\n" + current.text;
            if (peerWins(peerTime, peerValue, localSnippetsTime, localValue)) {
                plan.replaceSnippets.push_back(snippet);
                placed[key] = 0;
                ++plan.changes;
            }
        }
    }

    if (!incoming.notes.empty()) {
        std::map<std::wstring, size_t> localByName;
        for (size_t i = 0; i < local.notes.size(); ++i) localByName[fold(local.notes[i].name)] = i;
        for (auto& note : incoming.notes) {
            auto it = localByName.find(fold(note.name));
            if (it == localByName.end()) {
                plan.patch.notes.push_back(note);
                ++plan.changes;
                continue;
            }
            const auto& current = local.notes[it->second];
            if (current.data == note.data) continue;
            double peerNoteTime = note.mtime > 0 ? (double)note.mtime : peerTime;
            double localNoteTime = current.mtime > 0 ? (double)current.mtime : localSettingsTime;
            if (peerWins(peerNoteTime, backup::wide(note.data), localNoteTime, backup::wide(current.data))) {
                plan.updateNotes.push_back(note);
                ++plan.changes;
            }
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
    std::wstring snippetsPath = dataDir + L"\\snippets.ini";
    for (auto& snippet : plan.replaceSnippets)
        if (!replaceSnippetSection(snippetsPath, snippet)) {
            error = L"Couldn't write synced snippets.";
            return false;
        }
    return true;
}

struct PullResult {
    bool changed = false;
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
    std::wstring dir = folder + L"\\" + kSubfolder;
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) {
        state.lastPullAt = now;
        state.lastError.clear();
        saveState(dataDir, state);
        return true;
    }
    auto names = backup::listDirectoryFiles(dir, L"*.tinycast");
    bool stateDirty = false;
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
                stateDirty = true;
            }
            continue;
        }
        backup::PreparedRestore prepared;
        std::wstring error;
        if (!backup::prepareRestoreFile(path, prepared, error)) {
            ++out.peersSkipped;  // partial or damaged: don't record the hash, so it is retried
            continue;
        }
        double peerTime = prepared.manifest.createdAt > 0 ? prepared.manifest.createdAt : (double)mtime;
        backup::Model local;
        if (!backup::gatherFromDisk(dataDir, now, false, local, error)) {
            out.error = error;
            return false;
        }
        MergePlan plan;
        planMerge(local, prepared, dataDir, peerTime, plan);
        if (plan.changes > 0) {
            backup::ImportSummary summary;
            std::wstring backupDir;
            if (!applyPlan(dataDir, plan, now, summary, backupDir, error)) {
                out.error = error;
                return false;
            }
            out.changed = true;
            out.mergedItems += plan.changes;
            if (!backupDir.empty()) out.backupDir = backupDir;
        }
        PeerState entry;
        entry.hash = hash;
        entry.mtime = mtime;
        entry.name = manifestDevice(prepared.bundle);
        if (entry.name.empty()) entry.name = peerId;
        entry.lastSeen = now;
        state.peers[peerId] = std::move(entry);
        ++out.peersApplied;
        stateDirty = true;
    }
    state.lastPullAt = now;
    state.lastError = out.error;
    stateDirty = true;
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

}  // namespace sync
