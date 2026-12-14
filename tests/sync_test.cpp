#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/sync.h"

static std::wstring root;

static void ensureDir(const std::wstring& dir) { CreateDirectoryW(dir.c_str(), nullptr); }

static bool writeText(const std::wstring& path, const std::wstring& text) {
    return backup::writeFileTextAtomic(path, text, false);
}

static void setMtime(const std::wstring& path, long long epochSeconds) {
    HANDLE f = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(f != INVALID_HANDLE_VALUE);
    ULARGE_INTEGER u{};
    u.QuadPart = (uint64_t)epochSeconds * 10000000ULL + 116444736000000000ULL;
    FILETIME ft{u.LowPart, u.HighPart};
    assert(SetFileTime(f, nullptr, nullptr, &ft));
    CloseHandle(f);
}

static std::wstring readText(const std::wstring& path) {
    std::vector<BYTE> bytes;
    if (!backup::readFileAll(path, bytes, 16u << 20)) return L"";
    return backup::decodeText(bytes);
}

static bool contains(const std::wstring& hay, const std::wstring& needle) {
    return hay.find(needle) != std::wstring::npos;
}

static std::vector<std::wstring> listDirs(const std::wstring& dir) {
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return out;
    do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(data.cFileName, L".") != 0 &&
            wcscmp(data.cFileName, L"..") != 0)
            out.push_back(data.cFileName);
    } while (FindNextFileW(find, &data));
    FindClose(find);
    return out;
}

static void removeTree(const std::wstring& dir) {
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
            std::wstring path = dir + L"\\" + data.cFileName;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) removeTree(path);
            else DeleteFileW(path.c_str());
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    RemoveDirectoryW(dir.c_str());
}

static std::wstring machine(const std::wstring& name, const std::wstring& quicklink, const std::wstring& snippet) {
    std::wstring dir = root + L"\\" + name;
    ensureDir(dir);
    ensureDir(dir + L"\\notes");
    assert(writeText(dir + L"\\settings.ini", L"[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\n" + quicklink +
                                                  L"\r\n"));
    assert(writeText(dir + L"\\snippets.ini", snippet));
    assert(writeText(dir + L"\\notes\\" + name + L".md", L"note from " + name));
    return dir;
}

int main() {
    wchar_t temp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    assert(n > 0 && n < MAX_PATH);
    root = std::wstring(temp) + L"tinycast_sync_test_" + std::to_wstring(GetCurrentProcessId());
    removeTree(root);
    ensureDir(root);
    std::wstring folder = root + L"\\shared";
    ensureDir(folder);

    // Identity file may fail to save into a missing folder, so make its folder first.
    std::wstring idDir = root + L"\\identity";
    ensureDir(idDir);
    sync::Identity a = sync::loadOrCreateIdentity(idDir);
    assert(sync::validMachineId(a.id));
    assert(!a.name.empty());
    assert(GetFileAttributesW((idDir + L"\\" + sync::kIdentityFile).c_str()) != INVALID_FILE_ATTRIBUTES);
    sync::Identity again = sync::loadOrCreateIdentity(idDir);
    assert(again.id == a.id && again.name == a.name);

    // Debounce logic with a fake clock.
    {
        sync::Debouncer d;
        assert(!d.due(100));
        d.note(100);
        assert(!d.due(159.9));
        assert(d.due(160));
        d.note(170);
        assert(!d.due(200));
        assert(d.due(230));
        d.clear();
        assert(!d.due(1000));
    }

    // State file round-trip, and malformed state is rejected.
    {
        std::wstring dir = root + L"\\state";
        ensureDir(dir);
        sync::State s;
        s.lastPushHash = "abc123";
        s.lastPushAt = 111;
        s.lastPullAt = 222;
        s.lastError = L"none";
        s.peers[L"peer-one"] = {"hash1", 123456789, L"Laptop", 333};
        assert(sync::saveState(dir, s));
        sync::State loaded;
        assert(sync::loadState(dir, loaded));
        assert(loaded.lastPushHash == s.lastPushHash);
        assert(loaded.lastPushAt == s.lastPushAt && loaded.lastPullAt == s.lastPullAt);
        assert(loaded.lastError == s.lastError);
        assert(loaded.peers.size() == 1);
        assert(loaded.peers[L"peer-one"].hash == "hash1");
        assert(loaded.peers[L"peer-one"].mtime == 123456789);
        assert(loaded.peers[L"peer-one"].name == L"Laptop");
        assert(!sync::parseState("{not json"));
        assert(writeText(sync::statePath(dir), L"{broken"));
        assert(!sync::loadState(dir, loaded));
    }

    // Two machines push and pull and converge, keeping local-only items.
    std::wstring dataA = machine(L"a", L"Alpha=https://alpha.example", L"[SigA]\r\n---\r\nhello A\r\n===\r\n");
    std::wstring dataB = machine(L"b", L"Beta=https://beta.example", L"[SigB]\r\n---\r\nhello B\r\n===\r\n");
    ensureDir(dataA + L"\\notes");
    ensureDir(dataB + L"\\notes");
    assert(writeText(dataA + L"\\notes\\a.md", L"note from a"));
    assert(writeText(dataB + L"\\notes\\b.md", L"note from b"));
    ensureDir(dataA + L"\\backups");
    ensureDir(dataB + L"\\backups");

    sync::Identity ia = sync::loadOrCreateIdentity(dataA);
    sync::Identity ib = sync::loadOrCreateIdentity(dataB);
    assert(ia.id != ib.id);

    sync::State sa, sb;
    sync::PushResult pushA;
    assert(sync::push(dataA, folder, "test", 1000, ia, sa, pushA));
    assert(pushA.ok && pushA.written);
    assert(GetFileAttributesW(sync::ownFilePath(folder, ia.id).c_str()) != INVALID_FILE_ATTRIBUTES);

    // Own file is ignored: A pulling from a folder that only has A's file changes nothing and makes no backup.
    sync::PullResult pull;
    assert(sync::pull(dataA, folder, 1050, ia, sa, pull));
    assert(!pull.changed && pull.peersApplied == 0);
    assert(sa.peers.empty());
    assert(listDirs(dataA + L"\\backups").empty());

    // B pulls A: gets A's quicklink, snippet and note alongside its own; copies current files to backups first.
    assert(sync::pull(dataB, folder, 1100, ib, sb, pull));
    assert(pull.changed && pull.peersApplied == 1 && !pull.backupDir.empty());
    std::wstring settingsB = readText(dataB + L"\\settings.ini");
    assert(contains(settingsB, L"Alpha=https://alpha.example"));
    assert(contains(settingsB, L"Beta=https://beta.example"));
    auto snippetsB = snippets::load(dataB + L"\\snippets.ini");
    bool gotA = false, gotB = false;
    for (auto& s : snippetsB) {
        if (s.name == L"SigA" && s.text == L"hello A") gotA = true;
        if (s.name == L"SigB" && s.text == L"hello B") gotB = true;
    }
    assert(gotA && gotB);
    assert(contains(readText(dataB + L"\\notes\\a.md"), L"note from a"));
    assert(contains(readText(dataB + L"\\notes\\b.md"), L"note from b"));
    assert(!listDirs(dataB + L"\\backups").empty());
    assert(sb.peers.count(ia.id) == 1);
    assert(sb.peers[ia.id].name == ia.name);

    // Same peer file is not applied twice (no new backup folder).
    size_t backupsBefore = listDirs(dataB + L"\\backups").size();
    assert(sync::pull(dataB, folder, 1110, ib, sb, pull));
    assert(!pull.changed && pull.peersApplied == 0);
    assert(listDirs(dataB + L"\\backups").size() == backupsBefore);

    // B pushes, A pulls: both hold the union.
    sync::PushResult pushB;
    assert(sync::push(dataB, folder, "test", 1200, ib, sb, pushB));
    assert(pushB.ok && pushB.written);
    assert(sync::pull(dataA, folder, 1300, ia, sa, pull));
    assert(pull.changed);
    std::wstring settingsA = readText(dataA + L"\\settings.ini");
    assert(contains(settingsA, L"Alpha=https://alpha.example"));
    assert(contains(settingsA, L"Beta=https://beta.example"));
    auto snippetsA = snippets::load(dataA + L"\\snippets.ini");
    assert(snippetsA.size() == 2);
    assert(contains(readText(dataA + L"\\notes\\b.md"), L"note from b"));
    assert(sa.peers.count(ib.id) == 1);

    // Excluded slices: custom commands and ranking never leave the machine in a sync push.
    {
        std::wstring dataC = machine(L"c", L"Gamma=https://gamma.example", L"");
        assert(writeText(dataC + L"\\settings.ini",
                         L"[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\nGamma=https://gamma.example\r\n\r\n"
                         L"[Commands]\r\nEvil=calc.exe\r\n"));
        assert(writeText(dataC + L"\\launcher-ranking.tsv", L"9999999999\t9999999999\tapp.id\r\n"));
        ensureDir(dataC + L"\\notes");
        sync::Identity ic = sync::loadOrCreateIdentity(dataC);
        sync::State sc;
        sync::PushResult pc;
        ensureDir(root + L"\\shared_c");
        assert(sync::push(dataC, root + L"\\shared_c", "test", 1000, ic, sc, pc));
        std::vector<BYTE> bytes;
        assert(backup::readFileAll(sync::ownFilePath(root + L"\\shared_c", ic.id), bytes));
        backup::Bundle bundle;
        std::string err;
        assert(backup::unpackArchive(bytes, bundle, err));
        auto manifest = backup::parseJson(bundle["manifest.json"].data);
        assert(manifest);
        assert(manifest->get("counts")->get("customCommands")->i() == 0);
        assert(manifest->get("counts")->get("learning")->i() == 0);
        assert(manifest->get("counts")->get("clipboard")->i() == 0);
        assert(backup::jsonWide(&*manifest, "device").value_or(L"") == ic.name);
        // Even a peer file carrying commands must not import them.
        std::wstring dataD = machine(L"d", L"Delta=https://delta.example", L"");
        ensureDir(dataD + L"\\notes");
        sync::Identity idD = sync::loadOrCreateIdentity(dataD);
        sync::State sd;
        std::wstring peerFolder = root + L"\\shared_evil";
        ensureDir(peerFolder);
        std::wstring error;
        backup::ExportSummary exportSummary;
        assert(backup::exportToFile(dataC, root + L"\\evil_source.tinycast", 1000, exportSummary, error));
        ensureDir(peerFolder + L"\\Tinycast");
        std::vector<BYTE> evilBytes;
        assert(backup::readFileAll(root + L"\\evil_source.tinycast", evilBytes));
        assert(backup::writeFileBytesAtomic(peerFolder + L"\\Tinycast\\peerX.tinycast", evilBytes.data(),
                                            evilBytes.size()));
        assert(sync::pull(dataD, peerFolder, 1500, idD, sd, pull));
        assert(!contains(readText(dataD + L"\\settings.ini"), L"Evil"));
    }

    // Snippet same name, different body: newer peer replaces in place without duplicating.
    {
        std::wstring dataE = machine(L"e", L"E=https://e.example", L"[Shared]\r\n---\r\nnew body\r\n===\r\n");
        std::wstring dataF = machine(L"f", L"F=https://f.example", L"[Shared]\r\n---\r\nold body\r\n===\r\n");
        ensureDir(dataE + L"\\notes");
        ensureDir(dataF + L"\\notes");
        setMtime(dataE + L"\\snippets.ini", 500);
        setMtime(dataF + L"\\snippets.ini", 400);
        sync::Identity ie = sync::loadOrCreateIdentity(dataE);
        sync::Identity if_ = sync::loadOrCreateIdentity(dataF);
        sync::State se, sf;
        sync::PushResult pe;
        ensureDir(root + L"\\shared_ef");
        assert(sync::push(dataE, root + L"\\shared_ef", "test", 1000, ie, se, pe));
        assert(sync::pull(dataF, root + L"\\shared_ef", 1100, if_, sf, pull));
        auto list = snippets::load(dataF + L"\\snippets.ini");
        int shared = 0;
        for (auto& s : list)
            if (s.name == L"Shared") {
                ++shared;
                assert(s.text == L"new body");
            }
        assert(shared == 1);

        // Now F has a newer local snippet than another peer's file: that older file must not overwrite it.
        assert(writeText(dataF + L"\\snippets.ini", L"[Shared]\r\n---\r\nlocal newer\r\n===\r\n"));
        setMtime(dataF + L"\\snippets.ini", 3000);
        std::wstring dataG0 = machine(L"g0", L"G0=https://g0.example", L"[Shared]\r\n---\r\nold peer\r\n===\r\n");
        ensureDir(dataG0 + L"\\notes");
        sync::Identity ig0 = sync::loadOrCreateIdentity(dataG0);
        sync::State sg0;
        sync::PushResult pg0;
        assert(sync::push(dataG0, root + L"\\shared_ef", "test", 2500, ig0, sg0, pg0));
        assert(sync::pull(dataF, root + L"\\shared_ef", 2600, if_, sf, pull));
        list = snippets::load(dataF + L"\\snippets.ini");
        for (auto& s : list)
            if (s.name == L"Shared") assert(s.text == L"local newer");
    }

    // Notes last-writer-wins by the note's own mtime.
    {
        std::wstring dataG = machine(L"g", L"G=https://g.example", L"");
        std::wstring dataH = machine(L"h", L"H=https://h.example", L"");
        ensureDir(dataG + L"\\notes");
        ensureDir(dataH + L"\\notes");
        assert(writeText(dataG + L"\\notes\\same.md", L"from G newer"));
        assert(writeText(dataH + L"\\notes\\same.md", L"from H older"));
        setMtime(dataG + L"\\notes\\same.md", 500);
        setMtime(dataH + L"\\notes\\same.md", 400);
        sync::Identity ig = sync::loadOrCreateIdentity(dataG);
        sync::Identity ih = sync::loadOrCreateIdentity(dataH);
        sync::State sg, sh;
        sync::PushResult pg;
        ensureDir(root + L"\\shared_gh");
        assert(sync::push(dataG, root + L"\\shared_gh", "test", 1000, ig, sg, pg));
        assert(sync::pull(dataH, root + L"\\shared_gh", 1100, ih, sh, pull));
        assert(pull.changed);
        assert(contains(readText(dataH + L"\\notes\\same.md"), L"from G newer"));

        // Local note newer than the peer's: keep local.
        std::wstring dataI = machine(L"i", L"I=https://i.example", L"");
        ensureDir(dataI + L"\\notes");
        assert(writeText(dataI + L"\\notes\\same.md", L"from I even newer"));
        setMtime(dataI + L"\\notes\\same.md", 900);
        sync::Identity ii = sync::loadOrCreateIdentity(dataI);
        sync::State si;
        assert(sync::pull(dataI, root + L"\\shared_gh", 1200, ii, si, pull));
        assert(contains(readText(dataI + L"\\notes\\same.md"), L"from I even newer"));
    }

    // Partial and locked peer files are skipped and retried.
    {
        std::wstring dataJ = machine(L"j", L"J=https://j.example", L"[J]\r\n---\r\nj\r\n===\r\n");
        ensureDir(dataJ + L"\\notes");
        sync::Identity ij = sync::loadOrCreateIdentity(dataJ);
        sync::State sj;
        std::wstring shared = root + L"\\shared_partial";
        ensureDir(shared);
        ensureDir(shared + L"\\Tinycast");
        std::vector<BYTE> valid;
        assert(backup::readFileAll(sync::ownFilePath(folder, ia.id), valid));
        std::vector<BYTE> partial(valid.begin(), valid.begin() + valid.size() / 2);
        std::wstring peer1 = shared + L"\\Tinycast\\peer1.tinycast";
        assert(backup::writeFileBytesAtomic(peer1, partial.data(), partial.size()));
        assert(sync::pull(dataJ, shared, 1000, ij, sj, pull));
        assert(!pull.changed && pull.peersSkipped == 1);
        assert(sj.peers.count(L"peer1") == 0);
        // Complete file arrives: retried and applied.
        assert(backup::writeFileBytesAtomic(peer1, valid.data(), valid.size()));
        assert(sync::pull(dataJ, shared, 1100, ij, sj, pull));
        assert(pull.changed && pull.peersApplied == 1);
        assert(sj.peers.count(L"peer1") == 1);
        assert(contains(readText(dataJ + L"\\settings.ini"), L"Alpha=https://alpha.example"));

        // Locked file (another process holds it with no sharing): skipped, then applied once unlocked.
        std::wstring peer2 = shared + L"\\Tinycast\\peer2.tinycast";
        assert(backup::writeFileBytesAtomic(peer2, valid.data(), valid.size()));
        HANDLE lock = CreateFileW(peer2.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        assert(lock != INVALID_HANDLE_VALUE);
        assert(sync::pull(dataJ, shared, 1200, ij, sj, pull));
        assert(pull.peersSkipped == 1 && sj.peers.count(L"peer2") == 0);
        CloseHandle(lock);
        assert(sync::pull(dataJ, shared, 1300, ij, sj, pull));
        assert(pull.peersApplied == 1 && sj.peers.count(L"peer2") == 1);
    }

    // Local change detection sees settings, snippets and notes, and ignores other files.
    {
        std::wstring dataK = machine(L"k", L"K=https://k.example", L"");
        ensureDir(dataK + L"\\notes");
        auto s1 = sync::scanLocal(dataK);
        assert(sync::scanLocal(dataK) == s1);
        assert(writeText(dataK + L"\\notes\\n.md", L"x"));
        auto s2 = sync::scanLocal(dataK);
        assert(!(s1 == s2));
        assert(writeText(dataK + L"launcher-ranking.tsv", L"1\t2\tid\r\n"));
        assert(sync::scanLocal(dataK) == s2);
    }

    removeTree(root);
    printf("sync_test passed\n");
    return 0;
}
