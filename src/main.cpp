// NanoCast for Windows: a launcher palette in plain Win32 + GDI, for the smallest footprint.
// AGPL-3.0, as a port of NanoCast.
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winver.h>
#include <wincodec.h>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdint>
#include <ctime>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include "actions.h"
#include "ai.h"
#include "aiui.h"
#include "backup.h"
#include "sync.h"
#include "bindings.h"
#include "calc.h"
#include "currency.h"
#include "weather.h"
#include "calendar.h"
#include "calendarsource.h"
#include "camera.h"
#include "cameraui.h"
#include "clipboard.h"
#include "filesearch.h"
#include "customcommands.h"
#include "clipimage.h"
#include "deeplink.h"
#include "emoji.h"
#include "extensions.h"
#include "dates.h"
#include "dictionary.h"
#include "dictation.h"
#include "dictationsource.h"
#include "dictationworker.h"
#include "dictationui.h"
#include "hotkey.h"
#include "iconsource.h"
#include "iconworker.h"
#include "fallbacks.h"
#include "gridview.h"
#include "gridtile.h"
#include "idletrim.h"
#include "listview.h"
#include "listeditorsui.h"
#include "match.h"
#include "mcp.h"
#include "menuautomation.h"
#include "menusearch.h"
#include "notes.h"
#include "notesui.h"
#include "onboarding.h"
#include "onboardingui.h"
#include "quickactions.h"
#include "quickactionsui.h"
#include "quickai.h"
#include "quicklinks.h"
#include "ranking.h"
#include "raycastui.h"
#include "settingsui.h"
#include "snippets.h"
#include "system.h"
#include "userlists.h"
#include "windowlayout.h"
#include "windowlist.h"
#include "windowsizes.h"
#include "updates.h"
#include "../res/version.h"
#include "layouts.h"
#include "rooms.h"
#include "selection.h"
#include "theme.h"
#include "shot.h"

#pragma comment(lib, "user32")
#pragma comment(lib, "gdi32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "comctl32")
#pragma comment(lib, "dwmapi")
#pragma comment(lib, "msimg32")
#pragma comment(lib, "shcore")
#pragma comment(lib, "uuid")
#pragma comment(lib, "advapi32")
#pragma comment(lib, "version")
#pragma comment(lib, "windowscodecs")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

struct App {
    std::wstring name, id;
    match::SearchText text;
};

struct Row {
    enum class Kind { App, Command, Answer, Clip, Quicklink, Window, Custom, Emoji, File, Snippet, Layout, Room, RoomPick, Menu, Calendar, Note, Dictionary, ExtensionCommand, Extension, QuickAI, Mcp, Sync, WindowSize, ScriptOutput } kind;
    int index;
    std::wstring argument;  // quicklink argument typed after its name
    const wchar_t* section = nullptr;  // overrides the kind's section header, as the home view's Recent does
};

struct RowView {
    std::wstring title, detail, sub;
    HBITMAP icon = nullptr;
    const wchar_t* lead = nullptr;  // glyph in the icon gutter, such as "=" for an answer
    const std::vector<extensions::TextRun>* runs = nullptr;
    extensions::MarkdownLine::Style mdStyle = extensions::MarkdownLine::Style::Paragraph;
};

struct Screen {
    const wchar_t* cue;
    void (*compute)(const std::wstring& trimmed, const match::SearchText& query, std::vector<Row>& out);
    void (*describe)(const Row& row, RowView& view);
    void (*activate)(const Row& row, bool alternate);
};

struct Command {
    std::wstring name, id;
    match::SearchText text;
    // Either a screen it opens (pushed from the launcher, or opened directly by a hotkey), or an action it runs.
    const Screen* screen;
    void (*run)();  // when screen is null; the palette hides first, so the action sees the app the user was in
    bool (*enabled)();
};

[[maybe_unused]] static bool always() { return true; }  // for commands with no switch

constexpr UINT WM_APPS_INDEXED = WM_APP + 1, WM_TRAY = WM_APP + 2, WM_FILES_DONE = WM_APP + 3,
               WM_UPDATE_CHECKED = WM_APP + 4, WM_UPDATE_INSTALLED = WM_APP + 5,
               WM_MENU_DONE = WM_APP + 6, WM_CALENDAR_DONE = WM_APP + 7, WM_EXT_EVENT = WM_APP + 8,
               WM_QUICK_DONE = WM_APP + 9, WM_AI_DELTA = WM_APP + 10, WM_AI_DONE = WM_APP + 11,
               WM_MCP_DONE = WM_APP + 12, WM_DICTATION_UPDATE = WM_APP + 13, WM_DICTATION_DONE = WM_APP + 14,
               WM_SYNC_DONE = WM_APP + 15, WM_ICON_READY = WM_APP + 16, WM_CURRENCY_DONE = WM_APP + 17,
               WM_SYNC_WAKE = WM_APP + 18, WM_SCRIPT_DONE = WM_APP + 19, WM_WEATHER_DONE = WM_APP + 20;
constexpr ULONG_PTR kLinkCopyData = 0x544C4E4B;  // "TLNK"
constexpr int kWidth = 750, kBar = 66, kRow = 38, kPad = 8, kMaxRows = 9, kIcon = 20, kHeader = 26, kFooter = 42,
              kEmpty = 112, kMaxAppRows = 50, kAnswer = 148;  // kEmpty: the "No results" panel's height; kAnswer: the calculator card's slot
constexpr int kScrollRows = 3, kHomeRecent = 5, kHomeSuggestions = 4, kGridPage = 3;
constexpr COLORREF kBg = theme::kBg, kSel = theme::kSel, kText = theme::kText, kSub = theme::kSub;

static void appsCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void appsDescribe(const Row&, RowView&);
static void appsActivate(const Row&, bool);
static void clipboardCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void clipboardDescribe(const Row&, RowView&);
static void clipboardActivate(const Row&, bool);
static void windowCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void windowDescribe(const Row&, RowView&);
static void windowActivate(const Row&, bool);
static void runWindowSize(int index);
static void clearWindowSnapshot();
static void emojiCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void emojiDescribe(const Row&, RowView&);
static void emojiActivate(const Row&, bool);
static void filesCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void filesDescribe(const Row&, RowView&);
static void filesActivate(const Row&, bool);
static void saveLayoutCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void saveLayoutDescribe(const Row&, RowView&);
static void saveLayoutActivate(const Row&, bool);
static void layoutsCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void layoutsDescribe(const Row&, RowView&);
static void layoutsActivate(const Row&, bool);
static void saveWindowLayout();
static void roomsCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void roomsDescribe(const Row&, RowView&);
static void roomsActivate(const Row&, bool);
static void roomPickCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void roomPickDescribe(const Row&, RowView&);
static void roomPickActivate(const Row&, bool);
static void enterPreviousRoom();
static void tidyCurrentRoom();
static void enterRoomAt(int index);
static void openRoomPicker(const std::wstring& editing, const std::wstring& name);
static void cycleRoomLayout(int index, bool backwards);
static void rememberRoomArrangement(int index);
static void deleteRoomAt(int index);
static void trayBalloon(const std::wstring& title, const std::wstring& text);
static void importRaycast();
static void menuCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void menuDescribe(const Row&, RowView&);
static void menuActivate(const Row&, bool);
static void clearMenuSnapshot();
static void calendarCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void calendarDescribe(const Row&, RowView&);
static void calendarActivate(const Row&, bool);
static void joinNextMeeting();
static void toggleDictation();
static void notesCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void notesDescribe(const Row&, RowView&);
static void notesActivate(const Row&, bool);
static void extensionCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void extensionDescribe(const Row&, RowView&);
static void extensionActivate(const Row&, bool);
static void launchExtension(int index);
static void quickAICompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void quickAIDescribe(const Row&, RowView&);
static void quickAIActivate(const Row&, bool);
static void startQuickAI(const std::wstring& question);

static const Screen kAppsScreen{L"Search for apps or commands\u2026", appsCompute, appsDescribe, appsActivate};
static const Screen kClipboardScreen{L"Search clipboard\u2026", clipboardCompute, clipboardDescribe, clipboardActivate};
static const Screen kFilesScreen{L"Search files\u2026", filesCompute, filesDescribe, filesActivate};
static const Screen kMenuScreen{L"Search menu items\u2026", menuCompute, menuDescribe, menuActivate};
static const Screen kCalendarScreen{L"Search calendar\u2026", calendarCompute, calendarDescribe, calendarActivate};
static const Screen kWindowScreen{L"Search windows\u2026", windowCompute, windowDescribe, windowActivate};
static const Screen kSaveLayoutScreen{L"Name this layout\u2026", saveLayoutCompute, saveLayoutDescribe, saveLayoutActivate};
static const Screen kLayoutsScreen{L"Search layouts\u2026", layoutsCompute, layoutsDescribe, layoutsActivate};
static const Screen kRoomsScreen{L"Search rooms\u2026", roomsCompute, roomsDescribe, roomsActivate};
static const Screen kRoomPickerScreen{L"Choose windows for room\u2026", roomPickCompute, roomPickDescribe, roomPickActivate};
static void snippetsCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void snippetsDescribe(const Row&, RowView&);
static void snippetsActivate(const Row&, bool);
static void exportBackup();
static void restoreBackup();
static void setSyncFolder();
static void syncNow();
static void syncCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void syncDescribe(const Row&, RowView&);
static void syncActivate(const Row&, bool);
static void startSyncPass(bool push, bool manual);
static void scriptCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void scriptDescribe(const Row&, RowView&);
static void scriptActivate(const Row&, bool);
static const Screen kEmojiScreen{L"Search emoji…", emojiCompute, emojiDescribe, emojiActivate};
static const Screen kSnippetsScreen{L"Search snippets…", snippetsCompute, snippetsDescribe, snippetsActivate};
static const Screen kNotesScreen{L"Search notes…", notesCompute, notesDescribe, notesActivate};
static const Screen kQuickAIScreen{L"Ask AI…", quickAICompute, quickAIDescribe, quickAIActivate};
static void dictionaryCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void dictionaryDescribe(const Row&, RowView&);
static void dictionaryActivate(const Row&, bool);
static const Screen kDictionaryScreen{L"Define a word\u2026", dictionaryCompute, dictionaryDescribe, dictionaryActivate};
static const Screen kExtensionScreen{L"Search\u2026", extensionCompute, extensionDescribe, extensionActivate};
static void stopFormEdit();
static LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
static void runQuickAction(quickactions::Id id);
static void mcpCompute(const std::wstring&, const match::SearchText&, std::vector<Row>&);
static void mcpDescribe(const Row&, RowView&);
static void mcpActivate(const Row&, bool);
static void clearMcp();
static const Screen kMcpScreen{L"Search MCP…", mcpCompute, mcpDescribe, mcpActivate};
static const Screen kSyncScreen{L"Sync status", syncCompute, syncDescribe, syncActivate};
static const Screen kScriptOutputScreen{L"Search script output…", scriptCompute, scriptDescribe, scriptActivate};

static HWND g_wnd, g_edit, g_editArea;
static std::vector<App> g_apps;
static std::vector<Row> g_rows;
static std::vector<const Screen*> g_screens;
static bool g_direct;  // opened straight into this screen by its hotkey, so Esc closes rather than goes back
static bool g_switchingScreen;
static bool g_clipsOn, g_clipsDirty, g_quickActionsOn, g_cameraOn;
static bool clipsEnabled() { return g_clipsOn; }
static bool quickEnabled() { return g_quickActionsOn; }
static bool cameraEnabled() { return g_cameraOn; }
static bool g_aiOn;
static bool aiEnabled() { return g_aiOn; }
static bool g_mcpOn;
static bool mcpEnabled() { return g_mcpOn; }
static bool g_dictationOn;
static bool dictationEnabled() { return g_dictationOn; }
static void checkForUpdates();
static const Command kCommands[] = {
    {L"Clipboard History", L"nanocast:clipboard", match::text(L"Clipboard History"), &kClipboardScreen, nullptr, clipsEnabled},
    {L"Lock Screen", L"nanocast:lock-screen", match::text(L"Lock Screen"), nullptr, sys::lockScreen, sys::always},
    {L"Sleep", L"nanocast:sleep", match::text(L"Sleep"), nullptr, sys::sleep, sys::sleepEnabled},
    {L"Hibernate", L"nanocast:hibernate", match::text(L"Hibernate"), nullptr, sys::hibernate, sys::hibernateEnabled},
    {L"Shut Down", L"nanocast:shut-down", match::text(L"Shut Down"), nullptr, sys::shutDown, sys::always},
    {L"Restart", L"nanocast:restart", match::text(L"Restart"), nullptr, sys::restart, sys::always},
    {L"Sign Out", L"nanocast:sign-out", match::text(L"Sign Out"), nullptr, sys::signOut, sys::always},
    {L"Empty Recycle Bin", L"nanocast:empty-recycle-bin", match::text(L"Empty Recycle Bin"), nullptr, sys::emptyRecycleBin, sys::always},
    {L"Show Desktop", L"nanocast:show-desktop", match::text(L"Show Desktop"), nullptr, sys::showDesktop, sys::always},
    {L"Toggle Mute", L"nanocast:toggle-mute", match::text(L"Toggle Mute"), nullptr, sys::toggleMute, sys::always},
    {L"Turn Volume Up", L"nanocast:volume-up", match::text(L"Turn Volume Up"), nullptr, sys::volumeUp, sys::always},
    {L"Turn Volume Down", L"nanocast:volume-down", match::text(L"Turn Volume Down"), nullptr, sys::volumeDown, sys::always},
    {L"Toggle Dark Mode", L"nanocast:toggle-dark-mode", match::text(L"Toggle Dark Mode"), nullptr, sys::toggleDarkMode, sys::always},
    {L"Open Windows Settings", L"nanocast:open-windows-settings", match::text(L"Open Windows Settings"), nullptr, sys::openWindowsSettings, sys::always},
    {L"Turn Off Display", L"nanocast:turn-off-display", match::text(L"Turn Off Display"), nullptr, sys::turnOffDisplay, sys::always},
    {L"Left Half", L"nanocast:window-left-half", match::text(L"Left Half"), nullptr, [] { windowlayout::perform(windowlayout::Command::LeftHalf); }, always},
    {L"Right Half", L"nanocast:window-right-half", match::text(L"Right Half"), nullptr, [] { windowlayout::perform(windowlayout::Command::RightHalf); }, always},
    {L"Top Half", L"nanocast:window-top-half", match::text(L"Top Half"), nullptr, [] { windowlayout::perform(windowlayout::Command::TopHalf); }, always},
    {L"Bottom Half", L"nanocast:window-bottom-half", match::text(L"Bottom Half"), nullptr, [] { windowlayout::perform(windowlayout::Command::BottomHalf); }, always},
    {L"Top Left Quarter", L"nanocast:window-top-left-quarter", match::text(L"Top Left Quarter"), nullptr, [] { windowlayout::perform(windowlayout::Command::TopLeftQuarter); }, always},
    {L"Top Right Quarter", L"nanocast:window-top-right-quarter", match::text(L"Top Right Quarter"), nullptr, [] { windowlayout::perform(windowlayout::Command::TopRightQuarter); }, always},
    {L"Bottom Left Quarter", L"nanocast:window-bottom-left-quarter", match::text(L"Bottom Left Quarter"), nullptr, [] { windowlayout::perform(windowlayout::Command::BottomLeftQuarter); }, always},
    {L"Bottom Right Quarter", L"nanocast:window-bottom-right-quarter", match::text(L"Bottom Right Quarter"), nullptr, [] { windowlayout::perform(windowlayout::Command::BottomRightQuarter); }, always},
    {L"First Third", L"nanocast:window-first-third", match::text(L"First Third"), nullptr, [] { windowlayout::perform(windowlayout::Command::FirstThird); }, always},
    {L"Center Third", L"nanocast:window-center-third", match::text(L"Center Third"), nullptr, [] { windowlayout::perform(windowlayout::Command::CenterThird); }, always},
    {L"Last Third", L"nanocast:window-last-third", match::text(L"Last Third"), nullptr, [] { windowlayout::perform(windowlayout::Command::LastThird); }, always},
    {L"Maximize", L"nanocast:window-maximize", match::text(L"Maximize"), nullptr, [] { windowlayout::perform(windowlayout::Command::Maximize); }, always},
    {L"Almost Maximize", L"nanocast:window-almost-maximize", match::text(L"Almost Maximize"), nullptr, [] { windowlayout::perform(windowlayout::Command::AlmostMaximize); }, always},
    {L"Center", L"nanocast:window-center", match::text(L"Center"), nullptr, [] { windowlayout::perform(windowlayout::Command::Center); }, always},
    {L"Reasonable Size", L"nanocast:window-reasonable-size", match::text(L"Reasonable Size"), nullptr, [] { windowlayout::perform(windowlayout::Command::ReasonableSize); }, always},
    {L"Move to Next Display", L"nanocast:window-next-display", match::text(L"Move to Next Display"), nullptr, [] { windowlayout::perform(windowlayout::Command::NextDisplay); }, always},
    {L"Move to Previous Display", L"nanocast:window-previous-display", match::text(L"Move to Previous Display"), nullptr, [] { windowlayout::perform(windowlayout::Command::PreviousDisplay); }, always},
    {L"Restore Window", L"nanocast:window-restore", match::text(L"Restore Window"), nullptr, [] { windowlayout::perform(windowlayout::Command::Restore); }, always},
    {L"Save Window Layout", L"nanocast:save-window-layout", match::text(L"Save Window Layout"), nullptr, saveWindowLayout, always},
    {L"Restore Layout", L"nanocast:restore-layout", match::text(L"Restore Layout"), &kLayoutsScreen, nullptr, always},
    {L"Switch Room", L"nanocast:switch-room", match::text(L"Switch Room"), &kRoomsScreen, nullptr, always},
    {L"Create Room", L"nanocast:create-room", match::text(L"Create Room"), &kRoomsScreen, nullptr, always},
    {L"Switch to Previous Room", L"nanocast:previous-room", match::text(L"Switch to Previous Room"), nullptr, enterPreviousRoom, always},
    {L"Tidy Current Room", L"nanocast:tidy-current-room", match::text(L"Tidy Current Room"), nullptr, tidyCurrentRoom, always},
    {L"Switch Windows", L"nanocast:window", match::text(L"Switch Windows"), &kWindowScreen, nullptr, always},
    {L"Search Emoji", L"nanocast:emoji", match::text(L"Search Emoji"), &kEmojiScreen, nullptr, always},
    {L"Search Files", L"nanocast:files", match::text(L"Search Files"), &kFilesScreen, nullptr, always},
    {L"Search Menu Items", L"nanocast:menu-search", match::text(L"Search Menu Items"), &kMenuScreen, nullptr, always},
    {L"Search Snippets", L"nanocast:snippets", match::text(L"Search Snippets"), &kSnippetsScreen, nullptr, always},
    {L"Check for Updates", L"nanocast:check-updates", match::text(L"Check for Updates"), nullptr, checkForUpdates, always},
    {L"Import from Raycast", L"nanocast:raycast-import", match::text(L"Import from Raycast"), nullptr, importRaycast, always},
    {L"My Schedule", L"nanocast:calendar", match::text(L"My Schedule"), &kCalendarScreen, nullptr, always},
    {L"Join Next Meeting", L"nanocast:join-next-meeting", match::text(L"Join Next Meeting"), nullptr, joinNextMeeting, always},
    {L"Open Notes", L"nanocast:notes", match::text(L"Open Notes"), nullptr, [] { notesui::openLast(); }, always},
    {L"New Note", L"nanocast:new-note", match::text(L"New Note"), nullptr, [] { notesui::newNote(); }, always},
    {L"Search Notes", L"nanocast:search-notes", match::text(L"Search Notes"), &kNotesScreen, nullptr, always},
    {L"Edit Aliases", L"nanocast:edit-aliases", match::text(L"Edit Aliases"), nullptr,
     [] { listeditors::open(g_wnd, listeditors::Tab::Aliases); }, always},
    {L"Edit Quicklinks", L"nanocast:edit-quicklinks", match::text(L"Edit Quicklinks"), nullptr,
     [] { listeditors::open(g_wnd, listeditors::Tab::Quicklinks); }, always},
    {L"NanoCast Settings", L"nanocast:settings", match::text(L"NanoCast Settings"), nullptr, [] { settingsui::open(); }, always},
    {L"Quick AI", L"nanocast:quick-ai", match::text(L"Quick AI"), &kQuickAIScreen, nullptr, aiEnabled},
    {L"AI Chat", L"nanocast:ai-chat", match::text(L"AI Chat"), nullptr, [] { aiui::open(); }, aiEnabled},
    {L"Set AI API Key", L"nanocast:set-ai-api-key", match::text(L"Set AI API Key"), nullptr, [] { aiui::promptApiKey(); }, aiEnabled},
    {L"Define Word", L"nanocast:define-word", match::text(L"Define Word"), &kDictionaryScreen, nullptr, always},
    {L"MCP Servers", L"nanocast:mcp", match::text(L"MCP Servers"), &kMcpScreen, nullptr, mcpEnabled},
    {L"Start Dictation", L"nanocast:dictation", match::text(L"Start Dictation"), nullptr, toggleDictation, dictationEnabled},
    {L"Export Backup", L"nanocast:export-backup", match::text(L"Export Backup"), nullptr, exportBackup, always},
    {L"Restore Backup", L"nanocast:restore-backup", match::text(L"Restore Backup"), nullptr, restoreBackup, always},
    {L"Fix Grammar", L"nanocast:fix-grammar", match::text(L"Fix Grammar"), nullptr, [] { runQuickAction(quickactions::Id::FixGrammar); }, quickEnabled},
    {L"Rewrite", L"nanocast:rewrite", match::text(L"Rewrite"), nullptr, [] { runQuickAction(quickactions::Id::Rewrite); }, quickEnabled},
    {L"Translate", L"nanocast:translate", match::text(L"Translate"), nullptr, [] { runQuickAction(quickactions::Id::Translate); }, quickEnabled},
    {L"Summarize", L"nanocast:summarize", match::text(L"Summarize"), nullptr, [] { runQuickAction(quickactions::Id::Summarize); }, quickEnabled},
    {L"Uppercase", L"nanocast:uppercase", match::text(L"Uppercase"), nullptr, [] { runQuickAction(quickactions::Id::Uppercase); }, quickEnabled},
    {L"Lowercase", L"nanocast:lowercase", match::text(L"Lowercase"), nullptr, [] { runQuickAction(quickactions::Id::Lowercase); }, quickEnabled},
    {L"Title Case", L"nanocast:title-case", match::text(L"Title Case"), nullptr, [] { runQuickAction(quickactions::Id::TitleCase); }, quickEnabled},
    {L"Sentence Case", L"nanocast:sentence-case", match::text(L"Sentence Case"), nullptr, [] { runQuickAction(quickactions::Id::SentenceCase); }, quickEnabled},
    {L"Camera", L"nanocast:camera", match::text(L"Camera"), nullptr, [] { cameraui::open(); }, cameraEnabled},
    {L"Set Sync Folder", L"nanocast:set-sync-folder", match::text(L"Set Sync Folder"), nullptr, setSyncFolder, always},
    {L"Sync Now", L"nanocast:sync-now", match::text(L"Sync Now"), nullptr, syncNow, always},
    {L"Sync Status", L"nanocast:sync-status", match::text(L"Sync Status"), &kSyncScreen, nullptr, always},
};
static std::optional<calc::Result> g_answer;
static std::wstring g_answerNote;
static const wchar_t* g_answerUnit;  // label for the answer card's chip
struct WindowRow : windowlist::Item {
    HWND hwnd = nullptr;
    HBITMAP icon = nullptr;
    bool iconTried = false;
};
static std::vector<WindowRow> g_windows;  // snapshot per open
static bool g_windowsLoaded;
static std::unordered_map<std::wstring, std::wstring> g_fileDescCache;
static std::vector<layouts::Layout> g_layouts;
static layouts::Layout g_layoutDraft;
static std::vector<rooms::Room> g_rooms;
static rooms::Ledger g_roomLedger;
static rooms::MinimumStore g_roomMinimums;
static std::wstring g_roomsPath, g_roomLedgerPath, g_roomMinimumsPath, g_currentRoom;
static int g_windowGap = 0;
struct RoomPickerState {
    struct Pick {
        bool isApp = false;
        rooms::LiveWindow live;
        std::wstring app, appId, appName;
    };
    std::wstring name, editing;
    std::vector<Pick> picks;
    bool loaded = false;
    std::vector<rooms::LiveWindow> windows;
};
struct RoomPickRow {
    bool isApp = false;
    rooms::LiveWindow live;
    std::wstring app, appId, appName;
    bool picked = false;
    int pickNumber = 0;
};
static RoomPickerState g_roomPicker;
static std::vector<RoomPickRow> g_roomPickRows;
struct PendingLayoutWindow {
    layouts::Entry entry;
    layouts::Rect target;
    layouts::WindowState state = layouts::WindowState::Normal;
};
static std::vector<PendingLayoutWindow> g_layoutPending;
static std::vector<HWND> g_layoutBound;
static ULONGLONG g_layoutDeadline;
static clip::History g_clips;
static std::wstring g_clipsPath, g_clipsDir;
static std::vector<snippets::Snippet> g_snippets;
static std::wstring g_snippetsPath;
static std::vector<notes::Summary> g_noteRows;
static notes::SearchCache g_noteCache;
static std::wstring g_notesDir, g_notesLastPath;
static std::wstring g_aiKeysPath, g_aiChatsDir;
static quickai::State g_quickAI;
static bool g_snippetsDirty = true;
static snippets::KeywordMatcher g_snippetKeywords;
static dictionary::MappedFile g_dictionary;
static std::wstring g_dictionaryWord;
static uint32_t g_dictionaryEntry = 0;
struct McpConnectDone {
    uint64_t generation = 0;
    std::unique_ptr<mcp::Client> client;
    std::vector<mcp::Tool> tools;
    std::wstring error;
};
static std::vector<mcp::Server> g_mcpServers;
static std::vector<mcp::Tool> g_mcpTools;
static std::unique_ptr<mcp::Client> g_mcpClient;
static int g_mcpSelected = -1;
static bool g_mcpConnecting, g_mcpToolsView;
static std::wstring g_mcpError;
static std::atomic<uint64_t> g_mcpGeneration{0};
static HHOOK g_snippetKeyHook, g_snippetMouseHook;
static HWND g_snippetTarget, g_snippetLastForeground, g_snippetLastFocus;
static int g_snippetPending = -1;
static size_t g_snippetPendingDelete = 0;
static bool g_uiaTouched;
static std::optional<std::wstring> g_clipRestoreText;
static DWORD g_clipRestoreSeq;
static bool g_clipRestorePending;
static HWND g_previous;  // what had focus before the palette opened, where a paste lands
static bool g_quickCapturing, g_quickBusy;
static quickactions::Transform g_quickTransform = nullptr;
static quickactionsui::Panel g_quickPanel;
static std::wstring g_quickResult;
// Runs a quick action prompt through the AI layer; the reply is gathered on the worker thread and handed over whole.
static void quickTransformAi(const std::wstring& system, const std::wstring& text,
                             void (*done)(void* ctx, bool ok, const std::wstring& result), void* ctx) {
    auto reply = std::make_shared<std::wstring>();
    ai::Request request;
    request.system = system;
    request.messages.push_back({L"user", text});
    ai::stream(
        request, [reply](const std::wstring& delta) { *reply += delta; },
        [reply, done, ctx](const std::wstring& error) { done(ctx, error.empty(), error.empty() ? *reply : error); });
}
constexpr UINT_PTR kSaveTimer = 1, kRetryTimer = 2, kFilesTimer = 3, kClipRestoreTimer = 4, kSnippetTimer = 5,
                   kUpdateTimer = 6, kLayoutTimer = 7, kQuickTimer = 8, kSyncTimer = 9, kSyncWatchTimer = 10,
                   kSyncPushTimer = 11;
constexpr UINT kSyncFolderDebounceMs = 1500;
static int g_sel, g_scroll, g_hover = -1;  // g_hover: the row under the mouse, -1 when none
static bool g_trackingMouse, g_filesPending;  // g_filesPending: a file query is debouncing or running
static UINT g_dpi;
static HFONT g_barFont, g_rowFont, g_subFont, g_smallFont, g_iconFont, g_keyIconFont, g_emptyIconFont, g_boldFont, g_codeFont,
    g_footerFont, g_answerFont;
static HICON g_logo;  // the app icon at the search bar's size, reloaded per DPI
static std::vector<std::wstring> g_bindingTargets;  // [Hotkeys] targets; hotkey id = kFirstBindingHotkey + index
static std::vector<std::wstring> g_bindingKeys;     // the same bindings' hotkey text, shown as keycaps on their rows
static HBRUSH g_bgBrush;
static COLORREF g_paletteBg = kBg;  // black under acrylic: DWM adds painted colour on top of the tinted blur
static HPEN g_divPen, g_borderPen;
static bool g_drawBorder;
static bool g_actionsOpen;  // the Ctrl+K menu is up
static bool g_shotMode;  // headless --shot/--snap/--tree render: no window, tray icon, hotkeys or timers
static shot::Options g_shotOpts;
static HDC g_backDc, g_iconDc;
static HBITMAP g_backBmp;
static HGDIOBJ g_backOld;
static int g_backW, g_backH, g_editHeight, g_winWidth, g_winHeight;
struct IconRequest {
    std::wstring key, parsingName;
    int size = 0;
    uint64_t generation = 0;
    bool isFile = false;
};
struct IconReady {
    std::wstring key;
    HBITMAP bmp = nullptr;
    uint64_t generation = 0;
    bool isFile = false;
};
static std::unordered_map<std::wstring, HBITMAP> g_icons, g_fileIcons, g_extIcons;
static std::unordered_set<std::wstring> g_iconsPending, g_fileIconsPending;
static std::atomic<uint64_t> g_iconGen{1}, g_fileIconGen{1};
static std::mutex g_iconMu;
static std::deque<IconRequest> g_iconQueue;
static bool g_iconWorkerRunning = false;
static iconsource::Client g_iconClient;  // guarded by g_iconMu for start/close/terminate
static std::atomic_bool g_indexing;
static ULONGLONG g_lastIndexedMs;
static std::mutex g_clipSaveMu;
static std::atomic<uint64_t> g_clipSaveGen{0};
struct FileQueryDone {
    uint64_t generation;
    std::vector<filesearch::Hit> hits;
};
struct CalendarDisplayRow {
    bool header = false;
    std::wstring label;
    int event = -1;
};
struct CalendarDone {
    uint64_t generation = 0;
    calendarsource::Result result;
};
static std::vector<calendar::Event> g_calendarEvents;
static std::vector<CalendarDisplayRow> g_calendarRows;
static std::wstring g_calendarNotice;
static bool g_calendarLoading, g_calendarLoaded, g_calendarAvailable;
static std::atomic<uint64_t> g_calendarGeneration{0};
static std::vector<filesearch::Hit> g_files;
static std::atomic<uint64_t> g_fileGeneration{0};
static std::wstring g_fileQuery, g_home;
struct MenuWalkDone {
    uint64_t generation;
    std::vector<menusearch::Item> items;
    bool hasMenuBar;
};
static std::vector<menusearch::Item> g_menuItems;
static std::atomic<uint64_t> g_menuGeneration{0};
static bool g_menuReading, g_menuDone, g_menuHasMenuBar;
static HWND g_menuTarget;
static std::wstring g_menuApp;
static std::wstring g_hotkey;  // as the user wrote it; empty when none could be registered
static std::wstring g_hotkeyNotice;  // why the effective hotkey differs from the default, shown by onboarding
static bool g_freshProfile;  // no settings.ini or marker before this launch: show onboarding once
static bool g_suppressStartupWarning;  // fresh profile: the warning lives in the shortcut page instead
static std::wstring g_deferredLink;  // deeplink from a first launch, applied when onboarding closes
static ranking::Table g_visits;
static std::vector<userlists::Alias> g_aliases;  // [Aliases]
static std::vector<std::wstring> g_favorites;     // [Favorites], listed in order when the query is empty
struct QuicklinkItem {
    std::wstring name, target, id;  // id: quicklink:<name>, for ranking, aliases and hotkeys
    match::SearchText text;
};
static std::vector<QuicklinkItem> g_quicklinks;  // [Quicklinks]
static std::vector<fallbacks::Entry> g_fallbackEntries;  // [Fallbacks] items, resolved on settings load
static std::wstring g_fallbackSection;  // current "Use ... with..." header; rows point at its buffer
static std::vector<customcommands::Entry> g_custom;  // [Commands] and %APPDATA%\NanoCast\scripts
static std::vector<match::SearchText> g_customText;
static std::vector<windowsizes::Preset> g_windowSizes;  // [WindowSizes]
static std::vector<match::SearchText> g_windowSizeText;
static std::vector<std::wstring> g_scriptLines;
static std::wstring g_scriptTitle;
static std::atomic<uint64_t> g_scriptGen{0};
struct ScriptDone {
    uint64_t generation = 0;
    std::wstring title;
    std::vector<std::wstring> lines;
};
static std::wstring g_rankingPath, g_settingsPath, g_query, g_scriptsDir, g_layoutsPath, g_dataDir;  // g_query: the current query, folded
static std::wstring g_pendingLink;  // an app deeplink waiting for the first app index
static std::vector<extensions::Command> g_extCommands;
static std::vector<match::SearchText> g_extCommandText;
static extensions::Session g_ext;
static gridview::Layout g_gridLayout;
static bool g_gridActive;
static int g_formField = -1;  // Form field currently edited in the search box, -1 when none
static std::wstring g_extensionsDir, g_extensionDataDir;
static std::wstring g_updateCheckPath, g_updateDir, g_updateNotified, g_stagedVersion;
static std::atomic_bool g_updateBusy{false}, g_updateInstalling{false};
static bool g_checkUpdates, g_restartAfterExit;
static std::wstring g_pendingMsiPath;
static std::wstring g_currencyPath, g_localCurrency;
static bool g_currencyOn = true, g_currencyLoaded, g_currencyOffline;
static currency::Rates g_currencyRates;
static std::atomic_bool g_currencyBusy{false};
struct CurrencyFetchDone {
    bool ok = false;
    long long now = 0;
    currency::Rates rates;
};
struct WeatherDone {
    std::wstring key;
    weather::Current current;
};
struct WeatherEntry {
    weather::Current current;
    ULONGLONG expires = 0;
};
static constexpr size_t kWeatherCacheLimit = 32;  // recent cities kept while the palette stays open
static constexpr ULONGLONG kWeatherSuccessTtlMs = 600000, kWeatherFailureTtlMs = 15000;
static std::unordered_map<std::wstring, WeatherEntry> g_weatherCache;
static std::atomic_bool g_weatherBusy{false};
static hotkey::Hotkey g_uninstallKey{0, VK_DELETE};  // [General] uninstallKey; vk 0 turns it off
static std::wstring g_dictationLanguage;
static std::shared_ptr<dictationsource::Session> g_dictationSession;
static HWND g_dictationTarget;
static dictationui::Panel g_dictationPanel;
static bool g_syncOn, g_syncLocalPrimed;
static std::wstring g_syncFolder;
static sync::Identity g_syncId;
static sync::State g_syncState;
static sync::Debouncer g_syncDebounce;
static sync::LocalState g_syncLocal;
static sync::FolderWatcher g_syncWatcher;
static std::wstring g_syncWatchFolder;
static std::atomic_bool g_syncBusy{false};
static std::vector<sync::StatusRow> g_syncRows;
struct SyncDone {
    bool pushRequested = false, manual = false;
    sync::State state;
    sync::PullResult pull;
    sync::PushResult push;
};

static int S(int v) { return MulDiv(v, g_dpi, 96); }

static bool gridActive() {
    return !g_screens.empty() && g_screens.back() == &kExtensionScreen && g_ext.status().empty() &&
           g_ext.view.kind == extensions::RenderView::Kind::Grid;
}

static int gridColumns() {
    int c = g_ext.view.columns;
    return c < 1 ? gridtile::kDefaultColumns : (std::min)(c, gridtile::kMaxColumns);
}

static bool gridSubtitles() {
    for (const auto& item : g_ext.view.rows)
        if (!item.header && !item.subtitle.empty()) return true;
    return false;
}

static gridtile::Fit gridFit() {
    return g_ext.view.fit == extensions::GridFit::Fill ? gridtile::Fit::Fill : gridtile::Fit::Contain;
}

static gridtile::Inset gridInset() {
    switch (g_ext.view.inset) {
    case extensions::GridInset::Small: return gridtile::Inset::Small;
    case extensions::GridInset::Medium: return gridtile::Inset::Medium;
    case extensions::GridInset::Large: return gridtile::Inset::Large;
    default: return gridtile::Inset::Zero;
    }
}

static SIZE gridTile() {
    return gridtile::tileSize(S(kWidth), gridColumns(), g_dpi, gridSubtitles(), g_ext.view.aspectRatio);
}
static int gridCellWidth() { return gridTile().cx; }
static SIZE gridContentSize() {
    SIZE tile = gridTile();
    return gridtile::contentSize(tile.cx, gridtile::cellHeight(tile.cx, g_ext.view.aspectRatio), gridInset());
}
static int gridTileHeight() { return gridTile().cy + S(gridtile::kGap); }

// Rows are centred: leftover pixels from the column division go to both edges.
static int gridTileLeft(int column) {
    int w = gridCellWidth(), gap = S(gridtile::kGap), cols = gridColumns();
    return (S(kWidth) - (cols * w + (cols - 1) * gap)) / 2 + column * (w + gap);
}

static int editAreaHeight() { return g_editHeight * 4 + S(8); }
static int barHeight() { return g_editArea ? S(kPad) * 2 + editAreaHeight() : S(kBar); }

// The root screen's "Quick AI  Tab" hint; Tab there hands the typed text to Quick AI.
static bool quickAIHint() { return g_aiOn && !g_screens.empty() && g_screens.back() == &kAppsScreen; }

// Search text starts right of the logo (16 + 20 + 12) and stops short of the Quick AI hint.
static void positionEdit() {
    if (g_editArea) {
        int height = editAreaHeight();
        int bar = barHeight();
        MoveWindow(g_editArea, S(20), (bar - height) / 2, S(kWidth) - S(40), height, TRUE);
    } else {
        int right = S(kWidth) - (quickAIHint() ? S(150) : S(20));
        MoveWindow(g_edit, S(48), (S(kBar) - g_editHeight) / 2, right - S(48), g_editHeight, TRUE);
    }
}

static double now() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

static void clearScriptOutput() {
    std::vector<std::wstring>().swap(g_scriptLines);
    g_scriptTitle.clear();
}

// Every installed app, Win32 and Store alike, the way Start lists them.
static std::vector<App>* indexApps() {
    auto apps = new std::vector<App>;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return apps;
    IShellItem* folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, IID_PPV_ARGS(&folder)))) {
        IEnumShellItems* items;
        if (SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) {
            IShellItem* item;
            while (items->Next(1, &item, nullptr) == S_OK) {
                PWSTR name = nullptr, id = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &name)) &&
                    SUCCEEDED(item->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &id)))
                    apps->push_back({name, id, match::text(name)});
                CoTaskMemFree(name);
                CoTaskMemFree(id);
                item->Release();
            }
            items->Release();
        }
        folder->Release();
    }
    CoFreeUnusedLibrariesEx(0, 0);
    CoUninitialize();
    return apps;
}

constexpr ULONGLONG kReindexIntervalMs = 30000;

static void startIndexing(bool force = false) {
    if (!force && g_lastIndexedMs && GetTickCount64() - g_lastIndexedMs < kReindexIntervalMs) return;
    if (g_indexing.exchange(true)) return;
    std::thread([] {
        auto apps = indexApps();
        if (!PostMessageW(g_wnd, WM_APPS_INDEXED, 0, (LPARAM)apps)) delete apps;
    }).detach();
}

static HBITMAP bitmapFromPixels(uint32_t width, uint32_t height, const std::string& pixels) {
    if (width == 0 || height == 0 || width > iconpipe::kMaxDim || height > iconpipe::kMaxDim) return nullptr;
    if (pixels.size() != (size_t)width * (size_t)height * 4) return nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = (LONG)width;
    info.bmiHeader.biHeight = -(LONG)height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (bmp && bits) {
        memcpy(bits, pixels.data(), pixels.size());
        return bmp;
    }
    if (bmp) DeleteObject(bmp);
    return nullptr;
}

static void stopIconHelperLocked() {  // caller holds g_iconMu
    if (g_iconClient.running()) g_iconClient.terminate();
}

// Loads shell/file icons through `nanocast.exe --icon-helper` on a short-lived worker thread (exits when idle
// for zero idle memory) so typing never blocks on shell I/O and shell DLLs stay out of the launcher process.
static void iconWorker() {
    bool helperFailed = false;
    for (;;) {
        IconRequest req;
        {
            std::lock_guard<std::mutex> lock(g_iconMu);
            if (g_iconQueue.empty()) {
                g_iconClient.close();
                g_iconWorkerRunning = false;
                break;
            }
            req = std::move(g_iconQueue.front());
            g_iconQueue.pop_front();
        }
        uint64_t curGen = req.isFile ? g_fileIconGen.load() : g_iconGen.load();
        if (req.generation != curGen) continue;
        HBITMAP bmp = nullptr;
        if (!helperFailed) {
            bool started = false, stale = false;
            {
                std::lock_guard<std::mutex> lock(g_iconMu);
                if (g_iconClient.running()) {
                    started = true;
                } else {
                    const uint64_t nowGen = req.isFile ? g_fileIconGen.load() : g_iconGen.load();
                    if (req.generation != nowGen) stale = true;
                    else if (g_iconClient.start()) started = true;
                }
            }
            if (stale) continue;
            if (!started) {
                helperFailed = true;
            } else {
                iconsource::Reply reply;
                if (!g_iconClient.request(req.parsingName, req.size, reply)) {
                    std::lock_guard<std::mutex> lock(g_iconMu);
                    g_iconClient.close();
                    helperFailed = true;
                } else if (reply.icon) {
                    bmp = bitmapFromPixels(reply.width, reply.height, reply.pixels);
                }
            }
        }
        curGen = req.isFile ? g_fileIconGen.load() : g_iconGen.load();
        if (req.generation != curGen) {
            if (bmp) DeleteObject(bmp);
            continue;
        }
        auto* ready = new IconReady{std::move(req.key), bmp, req.generation, req.isFile};
        if (!g_wnd || !PostMessageW(g_wnd, WM_ICON_READY, 0, (LPARAM)ready)) {
            if (ready->bmp) DeleteObject(ready->bmp);
            delete ready;
        }
    }
}

static void enqueueIcon(const std::wstring& key, const std::wstring& parsingName, bool isFile) {
    auto& pending = isFile ? g_fileIconsPending : g_iconsPending;
    if (!pending.insert(key).second) return;
    uint64_t gen = isFile ? g_fileIconGen.load() : g_iconGen.load();
    int size = S(kIcon);
    bool start = false;
    {
        std::lock_guard<std::mutex> lock(g_iconMu);
        if (g_iconQueue.size() >= 32) {
            const auto& dropped = g_iconQueue.front();
            (dropped.isFile ? g_fileIconsPending : g_iconsPending).erase(dropped.key);
            g_iconQueue.pop_front();
        }
        g_iconQueue.push_back({key, parsingName, size, gen, isFile});
        if (!g_iconWorkerRunning) {
            g_iconWorkerRunning = true;
            start = true;
        }
    }
    if (start) std::thread(iconWorker).detach();
}

static HBITMAP iconFor(const std::wstring& id) {
    if (auto it = g_icons.find(id); it != g_icons.end()) return it->second;
    enqueueIcon(id, L"shell:AppsFolder\\" + id, false);
    return nullptr;
}

static HBITMAP fileIconFor(const std::wstring& path) {
    if (auto it = g_fileIcons.find(path); it != g_fileIcons.end()) return it->second;
    enqueueIcon(path, path, true);
    return nullptr;
}

static void clearFileIcons() {
    g_fileIconGen.fetch_add(1);
    g_fileIconsPending.clear();
    {
        std::lock_guard<std::mutex> lock(g_iconMu);
        std::erase_if(g_iconQueue, [](const IconRequest& r) { return r.isFile; });
    }
    for (auto& [path, bmp] : g_fileIcons) if (bmp) DeleteObject(bmp);
    g_fileIcons.clear();
}

struct ClipThumb {
    std::wstring hash;
    HBITMAP bmp = nullptr;
};
static std::vector<ClipThumb> g_clipThumbs;
constexpr size_t kMaxClipThumbs = 8;

static void clearClipThumbnails() {
    for (auto& t : g_clipThumbs)
        if (t.bmp) DeleteObject(t.bmp);
    std::vector<ClipThumb>().swap(g_clipThumbs);
}

// Decodes stored PNGs only for rows paint asks about, caching a few small bitmaps and freeing them on hide.
static HBITMAP clipThumbnail(const std::wstring& hash) {
    for (auto& t : g_clipThumbs)
        if (t.hash == hash) return t.bmp;
    HBITMAP bmp = nullptr;
    std::vector<BYTE> png;
    if (clip::readImage(g_clipsDir, hash, png)) {
        int box = S(kIcon), tw = 0, th = 0;
        std::vector<BYTE> pixels;
        if (box > 0 && clipimage::pngThumbnail(png.data(), png.size(), box, tw, th, pixels)) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = box;
            bi.bmiHeader.biHeight = -box;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HDC screen = GetDC(nullptr);
            bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            ReleaseDC(nullptr, screen);
            if (bmp && bits) {
                memset(bits, 0, (size_t)box * box * 4);
                int ox = (box - tw) / 2, oy = (box - th) / 2;
                for (int y = 0; y < th; ++y)
                    memcpy((BYTE*)bits + ((size_t)(oy + y) * box + ox) * 4, pixels.data() + (size_t)y * tw * 4,
                           (size_t)tw * 4);
            } else if (bmp) {
                DeleteObject(bmp);
                bmp = nullptr;
            }
        }
        std::vector<BYTE>().swap(png);
    }
    if (g_clipThumbs.size() >= kMaxClipThumbs) {
        if (g_clipThumbs.front().bmp) DeleteObject(g_clipThumbs.front().bmp);
        g_clipThumbs.erase(g_clipThumbs.begin());
    }
    g_clipThumbs.push_back({hash, bmp});
    return bmp;
}

static void clearExtensionIcons() {
    for (auto& [path, bmp] : g_extIcons) if (bmp) DeleteObject(bmp);
    g_extIcons.clear();
}

// Decodes an extension PNG/JPEG asset into a premultiplied 32bpp bitmap for AlphaBlend. pad keeps the
// square letterboxed list icon; grid tiles decode to the content box (aspect kept, cover-scaled for
// fit=fill), capped at twice the box so extreme aspects cannot allocate a huge bitmap.
static HBITMAP decodeExtensionIcon(const std::wstring& path, int width, int height, bool cover, bool pad) {
    if (width <= 0 || height <= 0) return nullptr;
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    HBITMAP result = nullptr;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                     WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
        SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                        WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(factory->CreateBitmapScaler(&scaler))) {
        UINT sourceW = 0, sourceH = 0;
        if (SUCCEEDED(frame->GetSize(&sourceW, &sourceH)) && sourceW > 0 && sourceH > 0) {
            double scale = (std::min)((double)width / sourceW, (double)height / sourceH);
            if (cover && !pad) {
                scale = (std::max)((double)width / sourceW, (double)height / sourceH);
                double longest = (std::max)((double)sourceW, (double)sourceH) * scale;
                double limit = 2.0 * (std::max)(width, height);
                if (longest > limit && longest > 0) scale *= limit / longest;
            }
            UINT targetW = (std::max)(1u, (UINT)(sourceW * scale + 0.5));
            UINT targetH = (std::max)(1u, (UINT)(sourceH * scale + 0.5));
            if (pad || !cover) {
                targetW = (std::min)(targetW, (UINT)width);
                targetH = (std::min)(targetH, (UINT)height);
            }
            UINT outW = pad ? (UINT)width : targetW, outH = pad ? (UINT)height : targetH;
            if (SUCCEEDED(scaler->Initialize(converter, targetW, targetH, WICBitmapInterpolationModeHighQualityCubic))) {
                std::vector<BYTE> pixels((size_t)targetW * targetH * 4);
                if (SUCCEEDED(scaler->CopyPixels(nullptr, targetW * 4, (UINT)pixels.size(), pixels.data()))) {
                    BITMAPINFO info{};
                    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    info.bmiHeader.biWidth = (LONG)outW;
                    info.bmiHeader.biHeight = -(LONG)outH;
                    info.bmiHeader.biPlanes = 1;
                    info.bmiHeader.biBitCount = 32;
                    info.bmiHeader.biCompression = BI_RGB;
                    void* bits = nullptr;
                    HDC screen = GetDC(nullptr);
                    HBITMAP bmp = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
                    ReleaseDC(nullptr, screen);
                    if (bmp && bits) {
                        if (pad) {
                            memset(bits, 0, (size_t)outW * outH * 4);
                            int offsetX = ((int)outW - (int)targetW) / 2;
                            int offsetY = ((int)outH - (int)targetH) / 2;
                            for (UINT y = 0; y < targetH; ++y)
                                memcpy((BYTE*)bits + ((size_t)(offsetY + (int)y) * outW + offsetX) * 4,
                                       pixels.data() + (size_t)y * targetW * 4, (size_t)targetW * 4);
                        } else {
                            for (UINT y = 0; y < targetH; ++y)
                                memcpy((BYTE*)bits + (size_t)y * outW * 4, pixels.data() + (size_t)y * targetW * 4,
                                       (size_t)targetW * 4);
                        }
                        result = bmp;
                    } else if (bmp) {
                        DeleteObject(bmp);
                    }
                }
            }
        }
    }
    if (scaler) scaler->Release();
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return result;
}

static HBITMAP extensionIconFor(const std::wstring& path, int width, int height, bool cover, bool pad) {
    std::wstring key = path + L"|" + std::to_wstring(width) + L"x" + std::to_wstring(height) +
                       (pad ? L"p" : cover ? L"f" : L"c");
    if (auto it = g_extIcons.find(key); it != g_extIcons.end()) return it->second;
    if (g_extIcons.size() >= 64) clearExtensionIcons();
    HBITMAP bmp = decodeExtensionIcon(path, width, height, cover, pad);
    g_extIcons[key] = bmp;
    return bmp;
}

static void clearIcons() {
    clearExtensionIcons();
    g_iconGen.fetch_add(1);
    g_iconsPending.clear();
    {
        std::lock_guard<std::mutex> lock(g_iconMu);
        stopIconHelperLocked();
        std::erase_if(g_iconQueue, [](const IconRequest& r) { return !r.isFile; });
    }
    for (auto& [id, bmp] : g_icons) if (bmp) DeleteObject(bmp);
    g_icons.clear();
    clearFileIcons();
}

// Releases offscreen paint buffers when hidden so idle private memory stays flat.
static void releaseBackBuffer() {
    if (g_backDc) {
        if (g_backOld) SelectObject(g_backDc, g_backOld);
        if (g_backBmp) DeleteObject(g_backBmp);
        DeleteDC(g_backDc);
        g_backDc = nullptr;
        g_backBmp = nullptr;
        g_backOld = nullptr;
        g_backW = g_backH = 0;
    }
    if (g_iconDc) {
        DeleteDC(g_iconDc);
        g_iconDc = nullptr;
    }
}

static const wchar_t* groupLabel(const Row& row) {
    if (row.section) return row.section;
    switch (row.kind) {
    case Row::Kind::App: return L"Applications";
    case Row::Kind::Command:
    case Row::Kind::Custom:
    case Row::Kind::ExtensionCommand: return L"Commands";
    case Row::Kind::Answer: return L"Answer";
    case Row::Kind::Clip: return L"Clipboard";
    case Row::Kind::Quicklink: return L"Quicklinks";
    case Row::Kind::Window: return L"Windows";
    case Row::Kind::Emoji: return L"Emoji";
    case Row::Kind::File: return L"Files";
    case Row::Kind::Snippet: return L"Snippets";
    case Row::Kind::Layout: return L"Layouts";
    case Row::Kind::Room: return L"Rooms";
    case Row::Kind::RoomPick: return L"Windows & Apps";
    case Row::Kind::Menu: return L"Menu Items";
    case Row::Kind::Calendar: return L"Calendar";
    case Row::Kind::Note: return L"Notes";
    case Row::Kind::Dictionary: return L"Dictionary";
    case Row::Kind::Extension: return L"Extensions";
    case Row::Kind::QuickAI: return L"Quick AI";
    case Row::Kind::Mcp: return L"MCP";
    case Row::Kind::Sync: return L"Sync";
    case Row::Kind::WindowSize: return L"Commands";
    case Row::Kind::ScriptOutput: return L"Script Output";
    }
    return L"";
}

// A copyable calculator answer is painted as a card; status text ("Fetching rates...") stays a plain row.
static bool answerCard(int row) {
    return row >= 0 && row < (int)g_rows.size() && g_rows[(size_t)row].kind == Row::Kind::Answer && g_answer &&
           !g_answer->copy.empty();
}

static bool sameGroup(int a, int b) {
    return lstrcmpW(groupLabel(g_rows[(size_t)a]), groupLabel(g_rows[(size_t)b])) == 0;
}

// Writes the visible header/row slots and the total content height; returns the slot count.
static int makeSlots(listview::Slot* slots, int startY, int& height) {
    if (g_rows.empty()) {
        height = 0;
        return 0;
    }
    if (g_gridActive) {
        int y = startY, written = 0, total = (int)g_gridLayout.rows.size();
        for (int i = g_scroll; i < total && i < g_scroll + kGridPage; ++i) {
            const gridview::VisualRow& row = g_gridLayout.rows[(size_t)i];
            int slotHeight = row.header ? S(kHeader) : gridTileHeight();
            if (written < 2 * kMaxRows) {
                if (slots) slots[written] = {row.first, y, slotHeight, row.header};
                ++written;
            }
            y += slotHeight;
        }
        height = y - startY;
        return written;
    }
    auto rowHeight = [](int row) { return answerCard(row) ? S(kAnswer) : S(kRow); };
    return listview::layoutSlots(g_scroll, (int)g_rows.size(), kMaxRows, rowHeight, S(kHeader), startY, sameGroup,
                                 slots, 2 * kMaxRows, height);
}

// What Enter does to the row, shown in the footer; it must match each screen's activate.
static const wchar_t* primaryLabel(const Row& row) {
    switch (row.kind) {
    case Row::Kind::Answer: return L"Copy Answer";
    case Row::Kind::Clip: return L"Paste";
    case Row::Kind::Emoji: return L"Paste Emoji";
    case Row::Kind::Dictionary:
    case Row::Kind::ScriptOutput: return L"Copy";
    case Row::Kind::Snippet: return L"Paste Snippet";
    case Row::Kind::QuickAI: return row.index == 2 ? L"Copy Answer" : row.index == 0 ? L"Stop" : L"Ask Quick AI";
    case Row::Kind::Mcp: return L"Connect";
    case Row::Kind::Sync: return L"Run";
    case Row::Kind::Window: return L"Switch to Window";
    case Row::Kind::Layout: return row.index < 0 ? L"Save Layout" : L"Restore Layout";
    case Row::Kind::Room:
        if (!g_screens.empty() && g_screens.back() == &kRoomsScreen)
            return row.index >= 0 ? L"Enter Room" : row.index == -2 ? L"Edit Room" : L"Create Room";
        return L"Enter Room";
    case Row::Kind::RoomPick:
        if (row.index >= 0 && row.index < (int)g_roomPickRows.size() && g_roomPickRows[(size_t)row.index].picked)
            return L"Remove";
        return L"Add";
    case Row::Kind::App: return L"Open Application";
    case Row::Kind::Command:
    case Row::Kind::Custom:
    case Row::Kind::ExtensionCommand:
    case Row::Kind::WindowSize: return L"Open Command";
    case Row::Kind::Quicklink: return L"Open Quicklink";
    case Row::Kind::File: return L"Open File";
    case Row::Kind::Note: return L"Open Note";
    case Row::Kind::Extension:
        if (row.index >= 0 && row.index < (int)g_ext.view.rows.size())
            if (const extensions::Action* action = extensions::primaryAction(g_ext.view.rows[(size_t)row.index].actions))
                if (!action->title.empty()) return action->title.c_str();
        return L"Open";
    default: return L"Open";
    }
}

static int gridHitRow(int x, int y) {
    if (!g_gridActive) return -1;
    listview::Slot slots[2 * kMaxRows];
    int height = 0;
    int count = makeSlots(slots, barHeight() + S(kPad), height);
    int cellWidth = gridCellWidth(), gap = S(gridtile::kGap);
    for (int i = 0; i < count; ++i) {
        if (slots[i].header || y < slots[i].top || y >= slots[i].top + slots[i].height) continue;
        int relative = x - gridTileLeft(0);
        if (relative < 0) return -1;
        int column = relative / (cellWidth + gap);
        if (relative - column * (cellWidth + gap) >= cellWidth) return -1;
        if (slots[i].row < 0 || slots[i].row >= (int)g_gridLayout.rowOf.size()) return -1;
        int visual = g_gridLayout.rowOf[(size_t)slots[i].row];
        if (visual < 0) return -1;
        const gridview::VisualRow& row = g_gridLayout.rows[(size_t)visual];
        if (column >= row.count) return -1;
        return row.first + column;
    }
    return -1;
}

static void layout() {
    int rows = g_gridActive ? (int)g_gridLayout.rows.size()
                            : listview::visibleCount((int)g_rows.size(), kMaxRows);
    int width = S(kWidth);
    int height = barHeight() + S(kFooter);
    if (rows) {
        listview::Slot slots[2 * kMaxRows];
        int content = 0;
        makeSlots(slots, 0, content);
        height += S(kPad) * 2 + content;
    } else if (!g_screens.empty()) {
        height += S(kEmpty);  // room to say why the list is empty rather than collapsing to the bar
    }
    if (width != g_winWidth || height != g_winHeight) {
        g_winWidth = width;
        g_winHeight = height;
        SetWindowPos(g_wnd, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(g_wnd, nullptr, FALSE);
}

static void applyDpi(UINT dpi) {
    if (dpi == g_dpi) return;
    g_dpi = dpi;
    for (HFONT f : {g_barFont, g_rowFont, g_subFont, g_smallFont, g_iconFont, g_keyIconFont, g_emptyIconFont, g_boldFont, g_codeFont, g_footerFont, g_answerFont})
        if (f) DeleteObject(f);
    g_barFont = theme::font(S(18), true);
    g_rowFont = theme::font(S(14));
    g_subFont = theme::font(S(14));
    g_smallFont = theme::font(S(12));
    g_iconFont = theme::iconFont(S(13));
    g_keyIconFont = theme::iconFont(S(11));
    g_emptyIconFont = theme::iconFont(S(28));
    g_boldFont = theme::font(S(14), false, FW_SEMIBOLD);
    g_footerFont = theme::font(S(12), false, FW_SEMIBOLD);
    g_answerFont = theme::font(S(24), true, FW_SEMIBOLD);
    g_codeFont = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                             L"Consolas");
    if (g_logo) DestroyIcon(g_logo);
    g_logo = nullptr;
    LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), S(20), S(20), &g_logo);
    SendMessageW(g_edit, WM_SETFONT, (WPARAM)g_barFont, FALSE);
    if (g_editArea) SendMessageW(g_editArea, WM_SETFONT, (WPARAM)g_barFont, FALSE);
    HDC dc = GetDC(g_edit);
    HGDIOBJ old = SelectObject(dc, g_barFont);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(g_edit, dc);
    g_editHeight = tm.tmHeight;
    positionEdit();
    g_winWidth = g_winHeight = 0;
    releaseBackBuffer();
    clearIcons();
    clearClipThumbnails();
    layout();
}

static void refilter() {
    if (g_screens.empty()) return;
    wchar_t buf[256];
    GetWindowTextW(g_edit, buf, 256);
    std::wstring raw = buf;
    size_t start = raw.find_first_not_of(L" \t\r\n"), end = raw.find_last_not_of(L" \t\r\n");
    std::wstring trimmed = start == std::wstring::npos ? L"" : raw.substr(start, end - start + 1);
    auto query = match::text(trimmed);
    g_query = query.units;
    g_rows.clear();
    g_sel = g_screens.back() == &kAppsScreen && trimmed.empty() ? -1 : 0;
    g_hover = -1;
    g_scroll = 0;
    g_screens.back()->compute(trimmed, query, g_rows);
    listview::groupBySection(g_rows, [](const Row& a, const Row& b) {
        return lstrcmpW(groupLabel(a), groupLabel(b)) == 0;
    });
    g_gridActive = gridActive();
    g_gridLayout = gridview::Layout{};
    if (g_gridActive && !g_rows.empty()) {
        g_gridLayout = gridview::build((int)g_rows.size(), gridColumns(), [](int i) {
            const Row& row = g_rows[(size_t)i];
            return row.kind == Row::Kind::Extension && row.index >= 0 &&
                   row.index < (int)g_ext.view.rows.size() && g_ext.view.rows[(size_t)row.index].header;
        });
        if (g_sel >= 0 && g_sel < (int)g_rows.size() && g_gridLayout.rowOf[(size_t)g_sel] < 0) {
            int first = gridview::firstCell(g_gridLayout);
            if (first >= 0) g_sel = first;
        }
    }
    layout();
}

static void cancelFiles() {
    if (g_wnd) KillTimer(g_wnd, kFilesTimer);
    g_fileGeneration.fetch_add(1);
    g_fileQuery.clear();
    g_filesPending = false;
    std::vector<filesearch::Hit>().swap(g_files);
}

static void cancelCalendar() {
    g_calendarGeneration.fetch_add(1);
    g_calendarLoading = g_calendarLoaded = g_calendarAvailable = false;
    std::vector<calendar::Event>().swap(g_calendarEvents);
    std::vector<CalendarDisplayRow>().swap(g_calendarRows);
    std::wstring().swap(g_calendarNotice);
}

static void unloadDictionary() {
    g_dictionary.close();
    g_dictionaryWord.clear();
    g_dictionaryEntry = 0;
}

static void clearRoomPicker() {
    std::vector<RoomPickerState::Pick>().swap(g_roomPicker.picks);
    std::vector<rooms::LiveWindow>().swap(g_roomPicker.windows);
    std::vector<RoomPickRow>().swap(g_roomPickRows);
    g_roomPicker.name.clear();
    g_roomPicker.editing.clear();
    g_roomPicker.loaded = false;
}

static bool loadDictionary() {
    if (g_dictionary.isOpen()) return true;
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n == 0 || n >= (DWORD)MAX_PATH) return false;
    std::wstring file(path, n);
    size_t slash = file.find_last_of(L"\\/");
    file.resize(slash == std::wstring::npos ? 0 : slash + 1);
    file += L"dictionary.bin";
    g_dictionaryWord.clear();
    g_dictionaryEntry = 0;
    return g_dictionary.open(file);
}

static void hide() {
    stopFormEdit();
    g_formField = -1;
    g_ext.close();
    g_gridLayout = gridview::Layout{};
    g_gridActive = false;
    cancelFiles();
    cancelCalendar();
    quickai::reset(g_quickAI);
    clearFileIcons();
    clearIcons();  // reload on the next open; app and extension icons must not outlive the palette
    unloadDictionary();
    clearMcp();
    ShowWindow(g_wnd, SW_HIDE);
    releaseBackBuffer();
    clearClipThumbnails();
    clearWindowSnapshot();  // the snapshot lives only while the palette shows
    clearScriptOutput();
    std::vector<layouts::Entry>().swap(g_layoutDraft.entries);
    clearRoomPicker();
    clearMenuSnapshot();
    std::vector<notes::Summary>().swap(g_noteRows);
    g_noteCache.clear();
    std::vector<Row>().swap(g_rows);  // an Emoji screen leaves room for 1906 rows
    std::unordered_map<std::wstring, std::wstring>().swap(g_fileDescCache);
    std::unordered_map<std::wstring, WeatherEntry>().swap(g_weatherCache);
    std::vector<sync::StatusRow>().swap(g_syncRows);
    if (!g_snippetKeyHook) {  // without keyword expansion, snippets are only needed while the screen is open
        std::vector<snippets::Snippet>().swap(g_snippets);
        std::vector<snippets::KeywordMatcher::Keyword>().swap(g_snippetKeywords.keywords);
        g_snippetsDirty = true;
    }
    CoFreeUnusedLibrariesEx(0, 0);  // WIC and shell handlers stay loaded while their COM objects are cached
    idletrim::release();
}

static void enterScreen(const Screen* screen) {
    stopFormEdit();
    g_formField = -1;
    std::vector<Row>().swap(g_rows);  // the previous screen's largest result list should not set the next one's size
    quickai::reset(g_quickAI);
    if (screen != &kFilesScreen) {
        cancelFiles();
        clearFileIcons();
    }
    if (screen != &kClipboardScreen) clearClipThumbnails();
    if (screen != &kScriptOutputScreen) clearScriptOutput();
    clearMenuSnapshot();
    clearWindowSnapshot();
    if (screen != &kCalendarScreen) cancelCalendar();
    if (screen != &kExtensionScreen) {
        g_ext.close();
        clearExtensionIcons();
    }
    if (screen != &kNotesScreen) std::vector<notes::Summary>().swap(g_noteRows);
    g_noteCache.clear();  // fresh directory snapshot on every entry; freed on leave/hide
    if (screen == &kDictionaryScreen) loadDictionary();
    else unloadDictionary();
    if (screen == &kMcpScreen) {
        clearMcp();
        g_mcpServers = mcp::loadServers();
    } else clearMcp();
    if (screen == &kRoomPickerScreen) {
        g_roomPicker.loaded = false;
        std::vector<rooms::LiveWindow>().swap(g_roomPicker.windows);
        std::vector<RoomPickRow>().swap(g_roomPickRows);
    } else {
        clearRoomPicker();
    }
    g_switchingScreen = true;
    if (screen == &kScriptOutputScreen && !g_scriptTitle.empty()) {
        std::wstring cue = g_scriptTitle + L" output...";
        SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)cue.c_str());
    } else {
        SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)screen->cue);
    }
    positionEdit();
    SetWindowTextW(g_edit, L"");
    g_switchingScreen = false;
    refilter();
}

static void pushScreen(const Screen* screen) {
    g_direct = false;
    g_screens.push_back(screen);
    enterScreen(screen);
}

// Fallback rows open a screen with the typed text already filtering it.
static void pushScreenWithQuery(const Screen* screen, const std::wstring& query) {
    pushScreen(screen);
    g_switchingScreen = true;
    SetWindowTextW(g_edit, query.c_str());
    SendMessageW(g_edit, EM_SETSEL, (WPARAM)query.size(), (LPARAM)query.size());
    g_switchingScreen = false;
    refilter();
}

static void show(const Screen* screen, bool direct) {
    HWND foreground = GetForegroundWindow();
    if (foreground != g_wnd) g_previous = foreground;
    g_direct = direct;
    g_screens.resize(1);
    g_screens[0] = screen;
    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    UINT dpiX, dpiY;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    applyDpi(dpiX);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(monitor, &mi);
    const RECT& work = mi.rcWork;
    SetWindowPos(g_wnd, HWND_TOPMOST, work.left + (work.right - work.left - S(kWidth)) / 2,
                 work.top + (work.bottom - work.top) / 4, 0, 0, SWP_NOSIZE);
    enterScreen(screen);
    RECT wr{};
    if (GetWindowRect(g_wnd, &wr) && wr.bottom > mi.rcWork.bottom) {
        int y = (std::max)(mi.rcWork.top, mi.rcWork.bottom - (wr.bottom - wr.top));
        SetWindowPos(g_wnd, nullptr, wr.left, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(g_wnd, SW_SHOW);
    SetForegroundWindow(g_wnd);
    SetFocus(g_edit);
    if (screen == &kAppsScreen) startIndexing();  // picks up apps installed since the last show
}

// `internal` marks the write as NanoCast's own, so capture does not record it a second time.
static void copyText(const std::wstring& text, bool internal = false) {
    static UINT marker = RegisterClipboardFormatW(L"NanoCastInternal");
    if (!OpenClipboard(g_wnd)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(mem);
        }
        if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
    }
    if (HGLOBAL mem = internal ? GlobalAlloc(GMEM_MOVEABLE, 1) : nullptr)
        if (!SetClipboardData(marker, mem)) GlobalFree(mem);
    CloseClipboard();
}

static UINT internalMarker() {
    static UINT marker = RegisterClipboardFormatW(L"NanoCastInternal");
    return marker;
}

static void markInternal() {
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, 1))
        if (!SetClipboardData(internalMarker(), mem)) GlobalFree(mem);
}

static bool copyFiles(const std::vector<std::wstring>& paths, bool internal = false) {
    if (paths.empty()) return false;
    size_t bytes = sizeof(DROPFILES) + sizeof(wchar_t);  // final wchar_t makes the list double-NUL terminated
    for (auto& p : paths) bytes += (p.size() + 1) * sizeof(wchar_t);
    if (!OpenClipboard(g_wnd)) return false;
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* raw = GlobalLock(mem)) {
            memset(raw, 0, bytes);
            DROPFILES* df = (DROPFILES*)raw;
            df->pFiles = sizeof(DROPFILES);
            df->fWide = TRUE;
            wchar_t* dst = (wchar_t*)((BYTE*)raw + sizeof(DROPFILES));
            for (auto& p : paths) {
                memcpy(dst, p.c_str(), (p.size() + 1) * sizeof(wchar_t));
                dst += p.size() + 1;
            }
            GlobalUnlock(mem);
        }
        if (SetClipboardData(CF_HDROP, mem)) ok = true;
        else GlobalFree(mem);
    }
    if (ok && internal) markInternal();
    CloseClipboard();
    return ok;
}

// Stored images are PNG on disk; apps expect a CF_DIB on paste.
static bool copyImage(const std::wstring& hash) {
    std::vector<BYTE> png, dib;
    int width = 0, height = 0;
    if (!clip::readImage(g_clipsDir, hash, png) || !clipimage::pngToDib(png.data(), png.size(), dib, width, height))
        return false;
    std::vector<BYTE>().swap(png);
    if (!OpenClipboard(g_wnd)) return false;
    EmptyClipboard();
    bool ok = false;
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, dib.size())) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, dib.data(), dib.size());
            GlobalUnlock(mem);
        }
        if (SetClipboardData(CF_DIB, mem)) ok = true;
        else GlobalFree(mem);
    }
    if (ok) markInternal();
    CloseClipboard();
    return ok;
}

static void saveClipsSoon() {
    g_clipsDirty = true;
    SetTimer(g_wnd, kSaveTimer, 2000, nullptr);  // one write for a burst of copies
}

static void saveClips(bool async = false) {
    KillTimer(g_wnd, kSaveTimer);
    if (!g_clipsDirty || g_clipsPath.empty()) {
        g_clipsDirty = false;
        return;
    }
    g_clipsDirty = false;
    uint64_t gen = g_clipSaveGen.fetch_add(1) + 1;
    std::vector<BYTE> plain = clip::serialize(g_clips);
    std::wstring path = g_clipsPath;
    auto writeNow = [plain = std::move(plain), path = std::move(path), gen]() mutable {
        std::lock_guard<std::mutex> lock(g_clipSaveMu);
        if (gen == g_clipSaveGen.load()) {
            std::vector<BYTE> enc;
            if (clip::protectData(plain, enc)) clip::writeBytesAtomic(path, enc.data(), enc.size());
        }
        if (!plain.empty()) SecureZeroMemory(plain.data(), plain.size());
    };
    if (async) std::thread(std::move(writeNow)).detach();
    else writeNow();
}

static bool g_forgetSyncedClips = false;  // the history was lost during a sync pass, which works on its own state

static void forgetSyncedClips() {
    if (g_syncBusy.load()) {
        g_forgetSyncedClips = true;
        return;
    }
    g_forgetSyncedClips = false;
    sync::forgetClips(g_syncState);
    if (sync::State saved; sync::loadState(g_dataDir, saved)) {
        sync::forgetClips(saved);
        sync::saveState(g_dataDir, saved);
    }
}

// The next copy overwrites a history that cannot be read, so one that does not decrypt is set aside first, and sync is
// told its pins were lost rather than deleted.
static void loadClips() {
    clip::Loaded loaded;
    g_clips = clip::load(g_clipsPath, g_clipsDir, &loaded);
    for (int i = 0; loaded == clip::Loaded::Busy && i < 10; ++i) {
        Sleep(50);
        g_clips = clip::load(g_clipsPath, g_clipsDir, &loaded);
    }
    g_clips.dir = g_clipsDir;
    g_clipsDirty = false;
    if (loaded == clip::Loaded::Busy || loaded == clip::Loaded::Damaged) forgetSyncedClips();
    if (loaded == clip::Loaded::Damaged)
        MoveFileExW(g_clipsPath.c_str(), (g_dataDir + L"\\clipboard-unreadable.bin").c_str(), MOVEFILE_REPLACE_EXISTING);
}

// Records the clipboard's files, text or image, unless an app marked it as private or it is NanoCast's own write.
static void captureClipboard() {
    static UINT marker = RegisterClipboardFormatW(L"NanoCastInternal"),
                // Password managers and Windows' own clipboard history agree on these.
                exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
                ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore"),
                canInclude = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"),
                pngFormat = RegisterClipboardFormatW(L"PNG");
    static int retries;
    bool hasFiles = IsClipboardFormatAvailable(CF_HDROP) != 0;
    bool hasText = IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;
    bool hasPng = IsClipboardFormatAvailable(pngFormat) != 0;
    bool hasDib = IsClipboardFormatAvailable(CF_DIB) != 0 || IsClipboardFormatAvailable(CF_DIBV5) != 0;
    if (!g_clipsOn || g_quickCapturing || (!hasFiles && !hasText && !hasPng && !hasDib) ||
        IsClipboardFormatAvailable(marker) || IsClipboardFormatAvailable(exclude) || IsClipboardFormatAvailable(ignore))
        return;
    if (!OpenClipboard(g_wnd)) {  // the copying app may still hold it
        if (retries++ < 5) SetTimer(g_wnd, kRetryTimer, 100, nullptr);
        return;
    }
    retries = 0;
    bool allowed = true;
    if (HANDLE h = GetClipboardData(canInclude)) {
        if (auto p = (const DWORD*)GlobalLock(h)) {
            allowed = GlobalSize(h) < sizeof(DWORD) || *p != 0;
            GlobalUnlock(h);
        }
    }
    std::vector<std::wstring> paths;
    std::wstring text;
    std::vector<BYTE> image;
    bool imageIsPng = false;
    if (allowed && hasFiles) {
        if (HANDLE h = GetClipboardData(CF_HDROP)) {
            UINT count = DragQueryFileW((HDROP)h, 0xFFFFFFFF, nullptr, 0);
            if (count > clip::kMaxFiles) count = (UINT)clip::kMaxFiles;
            for (UINT i = 0; i < count; ++i) {
                UINT len = DragQueryFileW((HDROP)h, i, nullptr, 0);
                if (!len) continue;
                std::wstring path(len + 1, L'\0');
                UINT got = DragQueryFileW((HDROP)h, i, path.data(), len + 1);
                if (got && got <= len) {
                    path.resize(got);
                    paths.push_back(std::move(path));
                }
            }
        }
    }
    if (allowed && paths.empty() && hasText) {
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (auto p = (const wchar_t*)GlobalLock(h)) {
                text.assign(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
                GlobalUnlock(h);
            }
        }
    }
    if (allowed && paths.empty() && (text.empty() || text.find_first_not_of(L" \t\r\n") == std::wstring::npos)) {
        if (hasPng) {
            if (HANDLE h = GetClipboardData(pngFormat)) {
                size_t size = GlobalSize(h);
                if (size && size <= clip::kMaxImageBytes) {
                    if (auto p = (const BYTE*)GlobalLock(h)) {
                        image.assign(p, p + size);
                        GlobalUnlock(h);
                        imageIsPng = true;
                    }
                }
            }
        }
        if (image.empty() && hasDib) {
            UINT format = IsClipboardFormatAvailable(CF_DIBV5) ? CF_DIBV5 : CF_DIB;
            if (HANDLE h = GetClipboardData(format)) {
                size_t size = GlobalSize(h);
                if (size && size < (256u << 20)) {
                    if (auto p = (const BYTE*)GlobalLock(h)) {
                        image.assign(p, p + size);
                        GlobalUnlock(h);
                    }
                }
            }
        }
    }
    CloseClipboard();
    if (!allowed) return;
    if (!paths.empty()) {
        if (g_clips.addFiles(paths, now())) saveClipsSoon();
        return;
    }
    if (!text.empty() && text.find_first_not_of(L" \t\r\n") != std::wstring::npos) {
        if (g_clips.add(text, now())) saveClipsSoon();
        return;
    }
    if (image.empty()) return;
    std::vector<BYTE> png;
    int width = 0, height = 0;
    if (imageIsPng) {
        if (!clipimage::pngSize(image.data(), image.size(), width, height)) return;
        png = std::move(image);
    } else {
        bool converted = clipimage::dibToPng(image.data(), image.size(), png, width, height);
        CoFreeUnusedLibrariesEx(0, 0);  // WIC ran on the UI apartment, which stays initialized for the process
        if (!converted) return;
        std::vector<BYTE>().swap(image);  // drop the raw DIB before hashing and writing the PNG
    }
    if (png.empty() || png.size() > clip::kMaxImageBytes) return;
    std::wstring hash = clip::hashBytes(png.data(), png.size());
    if (hash.empty() || !clip::writeImage(g_clipsDir, hash, png)) return;
    if (g_clips.addImage(hash, width, height, (UINT32)png.size(), now())) saveClipsSoon();
    else clip::deleteImage(g_clipsDir, hash);
}

static void recordVisit(const std::wstring& id) {
    ranking::visit(g_visits, id, g_query, now());
    if (!g_rankingPath.empty()) ranking::save(g_visits, g_rankingPath);  // a few KB, written after the launch
}

// Enter pastes into the app that had focus; Ctrl+Enter only copies.
static std::optional<std::wstring> readClipboardText() {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(g_wnd)) return std::nullopt;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    std::optional<std::wstring> text;
    if (h) if (auto p = (const wchar_t*)GlobalLock(h)) {
        text.emplace(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
        GlobalUnlock(h);
    }
    CloseClipboard();
    return text;
}

// Upstream lends the clipboard for a paste and restores it afterwards.
// shortcut: only plain-text clipboard contents are restored; snapshot all formats through OLE if images matter.
static void finishClipboardRestore() {
    KillTimer(g_wnd, kClipRestoreTimer);
    if (g_clipRestorePending && g_clipRestoreText && GetClipboardSequenceNumber() == g_clipRestoreSeq)
        copyText(*g_clipRestoreText, true);
    g_clipRestorePending = false;
    g_clipRestoreText.reset();
}

static void copyForPaste(const std::wstring& text, bool restore) {
    if (restore) {
        if (g_clipRestorePending) finishClipboardRestore();
        g_clipRestoreText = readClipboardText();
    }
    copyText(text, true);
    if (restore && g_clipRestoreText) {
        g_clipRestoreSeq = GetClipboardSequenceNumber();
        g_clipRestorePending = true;
        SetTimer(g_wnd, kClipRestoreTimer, 400, nullptr);  // let the target app read it before restoring
    }
}

// Hand focus back while NanoCast still owns the foreground, since Windows refuses it once hidden. A paste only
// goes to the window it was meant for: otherwise the text stays copied and nothing is typed.
static bool pasteInto(HWND target, int leftArrows, int backspaces = 0) {
    bool back = IsWindow(target) && (GetForegroundWindow() == target || SetForegroundWindow(target));
    hide();
    if (!back || GetAncestor(GetForegroundWindow(), GA_ROOTOWNER) != GetAncestor(target, GA_ROOTOWNER)) return false;
    std::vector<INPUT> keys;
    keys.reserve(4 + ((size_t)(leftArrows > 0 ? leftArrows : 0) + (size_t)(backspaces > 0 ? backspaces : 0)) * 2);
    auto key = [&](WORD vk, DWORD flags) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = vk;
        in.ki.dwFlags = flags;
        keys.push_back(in);
    };
    for (int i = 0; i < backspaces; ++i) {
        key(VK_BACK, 0);
        key(VK_BACK, KEYEVENTF_KEYUP);
    }
    key(VK_CONTROL, 0);
    key('V', 0);
    key('V', KEYEVENTF_KEYUP);
    key(VK_CONTROL, KEYEVENTF_KEYUP);
    for (int i = 0; i < leftArrows; ++i) {
        key(VK_LEFT, KEYEVENTF_EXTENDEDKEY);
        key(VK_LEFT, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP);
    }
    SendInput((UINT)keys.size(), keys.data(), sizeof(INPUT));
    return true;
}

static void pasteCopied(bool copyOnly);

static void useClip(int i, bool copyOnly) {
    if (i < 0 || i >= (int)g_clips.entries.size()) return;
    clip::Entry entry = g_clips.entries[i];
    g_clips.promote(i, now());
    saveClipsSoon();
    bool copied = true;
    switch (entry.kind) {
    case clip::Kind::Text: {
        std::wstring text;
        if (!g_clips.loadText(entry, text)) copied = false;
        else copyText(text, true);
        break;
    }
    case clip::Kind::Files: copied = copyFiles(entry.paths, true); break;
    case clip::Kind::Image: copied = copyImage(entry.hash); break;
    }
    if (copied) pasteCopied(copyOnly);
}

static void pasteText(const std::wstring& text, bool copyOnly) {
    copyText(text, true);
    pasteCopied(copyOnly);
}

// Pastes what is on the clipboard into the app that had focus; copyOnly just closes the palette.
static void pasteCopied(bool copyOnly) {
    if (copyOnly) hide();
    else pasteInto(g_previous, 0);
}

// ---- Quick actions: borrow the clipboard, Ctrl+C the selection, restore, transform, paste back ----

struct QuickDone {
    bool ok = false;
    std::wstring result;
    uint64_t generation = 0;
};
static uint64_t g_quickGeneration = 0;
static const quickactions::Action* g_quickAction = nullptr;
static quickactions::Lease g_quickLease;
static quickactions::SequenceWait g_quickWait;

// shortcut: only plain-text clipboard contents are saved and restored; snapshot all formats via OLE if images matter.
static bool quickClipSnapshot(void*, std::optional<std::wstring>& text) {
    if (!OpenClipboard(g_wnd)) return false;
    text.reset();
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (auto p = (const wchar_t*)GlobalLock(h)) {
                text = std::wstring(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
                GlobalUnlock(h);
            }
        }
    }
    CloseClipboard();
    return true;
}

static bool quickClipRead(void*, std::wstring& text) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(g_wnd)) return false;
    bool got = false;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto p = (const wchar_t*)GlobalLock(h)) {
            text.assign(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
            GlobalUnlock(h);
            got = true;
        }
    }
    CloseClipboard();
    return got;
}

static void quickClipWrite(void*, const std::wstring& text) { copyText(text, true); }

static void quickClipClear(void*) {
    if (OpenClipboard(g_wnd)) {
        EmptyClipboard();
        CloseClipboard();
    }
}

static DWORD quickClipSequence(void*) { return GetClipboardSequenceNumber(); }

static quickactions::Clipboard quickClipboard() {
    return {nullptr, &quickClipSnapshot, &quickClipRead, &quickClipWrite, &quickClipClear, &quickClipSequence};
}

static bool sendQuickCopy() {
    INPUT keys[4]{};
    auto key = [&](int i, WORD vk, DWORD flags) {
        keys[i].type = INPUT_KEYBOARD;
        keys[i].ki.wVk = vk;
        keys[i].ki.dwFlags = flags;
    };
    key(0, VK_CONTROL, 0);
    key(1, 'C', 0);
    key(2, 'C', KEYEVENTF_KEYUP);
    key(3, VK_CONTROL, KEYEVENTF_KEYUP);
    return SendInput(4, keys, sizeof(INPUT)) == 4;
}

static bool quickNeedsAi(const std::wstring& commandId) {
    if (g_quickTransform) return false;
    for (const quickactions::Action& action : quickactions::kActions)
        if (action.kind == quickactions::Kind::Ai && commandId == action.commandId) return true;
    return false;
}

static void quickAiDone(void* ctx, bool ok, const std::wstring& result) {
    const uint64_t generation = ctx ? *(const uint64_t*)ctx : 0;
    delete (uint64_t*)ctx;
    auto* done = new QuickDone{ok, result, generation};
    if (!g_wnd || !PostMessageW(g_wnd, WM_QUICK_DONE, 0, (LPARAM)done)) delete done;
}

// Anchor the result panel at the caret of the app we took the selection from, else at the cursor.
static POINT quickAnchor() {
    if (IsWindow(g_previous)) {
        DWORD pid = 0;
        const DWORD tid = GetWindowThreadProcessId(g_previous, &pid);
        GUITHREADINFO info{sizeof info};
        if (tid && GetGUIThreadInfo(tid, &info) && info.hwndCaret &&
            (info.rcCaret.right > info.rcCaret.left || info.rcCaret.bottom > info.rcCaret.top)) {
            POINT point{info.rcCaret.left, info.rcCaret.bottom};
            if (ClientToScreen(info.hwndCaret, &point)) return point;
        }
    }
    POINT cursor{};
    GetCursorPos(&cursor);
    return cursor;
}

static void quickPanelReplace() {
    const std::wstring result = g_quickResult;
    g_quickPanel.close();
    std::wstring().swap(g_quickResult);
    if (result.empty()) return;
    if (!IsWindow(g_previous)) {
        copyText(result);
        return;
    }
    copyForPaste(result, true);
    if (pasteInto(g_previous, 0)) return;
    finishClipboardRestore();  // the paste never landed, so keep the reply instead
    copyText(result);
    MessageBoxW(nullptr, L"The result couldn't replace the selection - copied instead.", L"NanoCast",
                MB_ICONINFORMATION);
}

static void quickPanelCopy() {
    if (!g_quickResult.empty()) copyText(g_quickResult);
}

static void quickPanelClose() {
    g_quickPanel.close();
    std::wstring().swap(g_quickResult);
    if (g_quickAction) {  // closed while the AI was still working; drop the late reply
        g_quickAction = nullptr;
        g_quickBusy = false;
        ++g_quickGeneration;
    }
}

static void deliverQuick(const quickactions::Action& action, const std::wstring& result) {
    g_quickBusy = false;
    g_quickResult = result;
    if (result.empty()) {
        g_quickPanel.close();
        std::wstring().swap(g_quickResult);
        return;
    }
    if (g_quickPanel.visible()) {
        g_quickPanel.setResult(result);
    } else {
        g_quickPanel.show(quickAnchor(), action.title, result, false, &quickPanelReplace, &quickPanelCopy,
                          &quickPanelClose);
    }
}

static void tickQuickAction() {
    if (!g_quickAction) {
        KillTimer(g_wnd, kQuickTimer);
        return;
    }
    auto clipboard = quickClipboard();
    auto state = g_quickWait.poll(clipboard.sequence(clipboard.ctx), GetTickCount64());
    if (state == quickactions::SequenceWait::State::Waiting) return;
    KillTimer(g_wnd, kQuickTimer);
    std::wstring selection;
    bool copied = false;
    if (state == quickactions::SequenceWait::State::Changed) {
        g_quickLease.copied = true;
        g_quickLease.copiedSequence = g_quickWait.sequence;
        copied = clipboard.readText(clipboard.ctx, selection);
    }
    quickactions::endBorrow(clipboard, g_quickLease);
    g_quickCapturing = false;
    const quickactions::Action* action = g_quickAction;
    g_quickAction = nullptr;
    if (!copied || selection.empty()) {
        g_quickBusy = false;
        MessageBoxW(nullptr, L"Select some text first.", L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    if (!quickactions::acceptedSelection(selection)) {
        g_quickBusy = false;
        MessageBoxW(nullptr,
                    selection.find_first_not_of(L" \t\r\n") == std::wstring::npos
                        ? L"Select some text first."
                        : L"That selection is too long to work on.",
                    L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    if (action->kind == quickactions::Kind::Local) {
        deliverQuick(*action, quickactions::applyCase(action->id, selection));
        return;
    }
    if (!g_quickTransform) {  // row detail already says it needs AI
        g_quickBusy = false;
        return;
    }
    g_quickAction = action;
    g_quickResult.clear();
    g_quickPanel.show(quickAnchor(), action->title, L"", true, &quickPanelReplace, &quickPanelCopy, &quickPanelClose);
    g_quickTransform(quickactions::instructions(action->id), quickactions::message(action->id, selection), &quickAiDone,
                     new uint64_t(++g_quickGeneration));
}

static void runQuickAction(quickactions::Id id) {
    if (!g_quickActionsOn || g_quickBusy) return;
    const quickactions::Action* action = quickactions::find(id);
    if (!action) return;
    if (action->kind == quickactions::Kind::Ai && !g_quickTransform) return;
    if (!IsWindow(g_previous) || (GetForegroundWindow() != g_previous && !SetForegroundWindow(g_previous))) {
        MessageBoxW(nullptr, L"Select text in another app first.", L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    auto clipboard = quickClipboard();
    if (!quickactions::beginBorrow(clipboard, g_quickLease)) {
        MessageBoxW(nullptr, L"NanoCast couldn't read the clipboard.", L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    g_quickAction = action;
    g_quickCapturing = true;
    g_quickBusy = true;
    if (!sendQuickCopy()) {
        quickactions::endBorrow(clipboard, g_quickLease);
        g_quickCapturing = false;
        g_quickBusy = false;
        g_quickAction = nullptr;
        MessageBoxW(nullptr, L"NanoCast couldn't copy the selection.", L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    g_quickWait.begin(g_quickLease.originalSequence, GetTickCount64());
    SetTimer(g_wnd, kQuickTimer, quickactions::kPollIntervalMs, nullptr);
}

static void cancelQuickAction() {
    if (g_wnd) KillTimer(g_wnd, kQuickTimer);
    if (g_quickLease.active) {
        auto clipboard = quickClipboard();
        quickactions::endBorrow(clipboard, g_quickLease);
    }
    g_quickCapturing = false;
    g_quickBusy = false;
    g_quickAction = nullptr;
    ++g_quickGeneration;
    g_quickPanel.close();
    std::wstring().swap(g_quickResult);
}

static std::wstring singleLine(const std::wstring& text) {
    std::wstring out;
    bool space = false;
    for (wchar_t c : text) {
        if (c == L'\r' || c == L'\n' || c == L'\t') {
            space = !out.empty();
            continue;
        }
        if (space) out += L' ';
        space = false;
        out += c;
    }
    return out;
}

// Quick AI: Enter asks the typed question, streams the answer into the row, then Enter copies it.
static void quickAICompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (g_quickAI.streaming) out.push_back({Row::Kind::QuickAI, 0});
    else if (g_quickAI.hasResult && (trimmed.empty() || trimmed == g_quickAI.question))
        out.push_back({Row::Kind::QuickAI, 2});
    else if (!trimmed.empty()) out.push_back({Row::Kind::QuickAI, 1, trimmed});
    else out.push_back({Row::Kind::QuickAI, 3});
}

static void quickAIDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::QuickAI) return;
    switch (row.index) {
    case 0:
        view.title = g_quickAI.answer.empty() ? L"Thinking\u2026" : singleLine(g_quickAI.answer);
        view.sub = singleLine(g_quickAI.question);
        view.detail = L"Streaming";
        break;
    case 1:
        view.title = L"Ask AI";
        view.sub = singleLine(row.argument);
        view.detail = L"Ask";
        break;
    case 2:
        view.title = singleLine(g_quickAI.error.empty() ? g_quickAI.answer : g_quickAI.error);
        view.sub = singleLine(g_quickAI.question);
        view.detail = g_quickAI.error.empty() ? L"Enter to copy" : L"Error";
        break;
    default:
        view.title = L"Quick AI";
        view.sub = L"Type a question and press Enter";
        view.detail = L"AI";
        break;
    }
}

static void quickAIActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::QuickAI) return;
    if (row.index == 1) {
        std::wstring question = row.argument;
        quickai::start(g_quickAI, question, g_wnd, WM_AI_DELTA, WM_AI_DONE);
        refilter();
    } else if (row.index == 0) {
        quickai::cancel(g_quickAI);
        g_quickAI.hasResult = true;
        if (g_quickAI.answer.empty()) g_quickAI.error = L"Stopped.";
        refilter();
    } else if (row.index == 2) {
        if (!g_quickAI.answer.empty()) copyText(g_quickAI.answer);
        hide();
    }
}

static void startQuickAI(const std::wstring& question) {
    pushScreen(&kQuickAIScreen);  // enterScreen clears any previous Quick AI state
    quickai::start(g_quickAI, question, g_wnd, WM_AI_DELTA, WM_AI_DONE);
    refilter();
}

static void dictationPanelFinish() {
    if (!g_dictationSession) return;
    g_dictationSession->finish();
    if (g_dictationPanel.visible()) g_dictationPanel.update(L"Finishing...", g_dictationSession->snapshot().display);
}

static void dictationPanelCancel() {
    if (g_dictationSession) g_dictationSession->cancel();
}

static void updateDictationPanel() {
    if (!g_dictationSession) return;
    auto snap = g_dictationSession->snapshot();
    if (snap.phase != dictation::Phase::Listening && snap.phase != dictation::Phase::Stopping) return;
    std::wstring status = snap.phase == dictation::Phase::Stopping
                              ? L"Finishing..."
                              : L"Listening \u2014 Enter to finish, Esc to cancel";
    if (!g_dictationPanel.visible())
        g_dictationPanel.show(GetModuleHandleW(nullptr), status, snap.display, dictationPanelFinish, dictationPanelCancel);
    else
        g_dictationPanel.update(status, snap.display);
}

static void toggleDictation() {
    if (g_dictationSession) {
        dictationPanelFinish();
        return;
    }
    if (!g_dictationOn) return;
    HWND target = GetForegroundWindow();
    if (target == g_wnd || !IsWindow(target)) target = g_previous;
    g_dictationTarget = target;
    g_dictationSession = dictationsource::start(g_wnd, WM_DICTATION_UPDATE, WM_DICTATION_DONE, g_dictationLanguage);
}

static const std::wstring& localCurrency() {
    if (!g_localCurrency.empty()) return g_localCurrency;
    wchar_t code[16] = L"";
    if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SINTLSYMBOL, code, 16) > 0) {
        for (wchar_t* p = code; *p; ++p) {
            if (*p >= L'a' && *p <= L'z') *p = (wchar_t)(*p - L'a' + L'A');
            if (*p < L'A' || *p > L'Z') {
                g_localCurrency.clear();
                return g_localCurrency;
            }
            g_localCurrency += *p;
        }
        if (g_localCurrency.size() != 3) g_localCurrency.clear();
    }
    return g_localCurrency;
}

static std::wstring todayIso() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[16];
    swprintf(buf, 16, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return buf;
}

static currency::Rates readCurrencyCache(const std::wstring& path) {
    if (path.empty()) return {};
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string text;
    char buf[4096];
    DWORD got = 0;
    bool ok = true;
    while (text.size() < 64u * 1024) {
        if (!ReadFile(f, buf, (DWORD)sizeof buf, &got, nullptr)) {
            ok = false;
            break;
        }
        if (!got) break;
        text.append(buf, got);
    }
    CloseHandle(f);
    if (!ok) return {};
    return currency::parseCache(text).value_or(currency::Rates{});
}

static void writeCurrencyCache(const std::wstring& path, const currency::Rates& rates) {
    if (path.empty()) return;
    const std::string text = currency::serializeRates(rates);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(f, text.data(), (DWORD)text.size(), &written, nullptr);
    CloseHandle(f);
}

static void startCurrencyFetch() {
    std::thread([] {
        auto* done = new CurrencyFetchDone;
        std::string body;
        if (updates::httpFetch(currency::kEcbUrl, nullptr, &body, L"")) {
            if (auto parsed = currency::parseEcbXml(body)) {
                done->ok = true;
                done->rates = std::move(*parsed);
            }
        }
        done->now = (long long)time(nullptr);
        if (!PostMessageW(g_wnd, WM_CURRENCY_DONE, 0, (LPARAM)done)) {
            delete done;
            g_currencyBusy = false;
        }
    }).detach();
}

static std::optional<calc::Result> answerCurrency(const currency::Query& query, std::wstring& note) {
    if (!g_currencyLoaded) {
        g_currencyLoaded = true;
        g_currencyRates = readCurrencyCache(g_currencyPath);
        if (!g_currencyRates.usable() && g_currencyRates.checked > 0) g_currencyOffline = true;
    }
    if (currency::fetchDue(g_currencyRates.checked, (long long)time(nullptr)) && !g_currencyBusy.exchange(true))
        startCurrencyFetch();
    if (!g_currencyRates.usable()) {
        note = L"Currency";
        if (g_currencyBusy) return calc::Result{L"Fetching rates...", L""};
        return calc::Result{L"Exchange rates unavailable \u2014 check your connection.", L""};
    }
    auto output = g_currencyRates.convert(query.amount, query.from, query.to);
    if (!output) {
        const std::wstring& missing = !g_currencyRates.rateFor(query.from) ? query.from : query.to;
        note = L"Currency";
        return calc::Result{L"No exchange rate for " + missing + L".", L""};
    }
    note = currency::rateNote(g_currencyRates.date, g_currencyOffline, todayIso());
    return currency::moneyResult(*output, query.to);
}

static const weather::Current* cachedWeather(const std::wstring& key) {
    auto found = g_weatherCache.find(key);
    if (found == g_weatherCache.end() || GetTickCount64() >= found->second.expires) return nullptr;
    return &found->second.current;
}

static std::wstring weatherKey(const std::wstring& location) { return match::normalized(location); }

static calc::Result answerWeather(const weather::Query& request) {
    const std::wstring key = weatherKey(request.location);
    if (const weather::Current* current = cachedWeather(key)) {
        if (current->conditions.empty()) return {L"Weather unavailable", L""};
        return {current->conditions, current->location + L": " + current->conditions};
    }
    if (!g_weatherBusy.exchange(true)) {
        std::thread([wnd = g_wnd, request, key] {
            wchar_t measure[4]{};
            GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IMEASURE, measure, 4);
            auto* done = new WeatherDone{key, {}};
            std::string body;
            if (updates::httpFetch(weather::url(request, measure[0] == L'1'), nullptr, &body, L"", 1024))
                done->current = weather::parse(updates::widen(body));
            if (!PostMessageW(wnd, WM_WEATHER_DONE, 0, (LPARAM)done)) {
                delete done;
                g_weatherBusy = false;
            }
        }).detach();
    }
    if (g_weatherBusy) return {L"Fetching weather...", L""};
    return {L"Weather unavailable", L""};
}

static void appsCompute(const std::wstring& trimmed, const match::SearchText& query, std::vector<Row>& out) {
    g_answerNote.clear();
    g_answerUnit = nullptr;
    if (auto request = weather::parseQuery(trimmed)) {
        g_answer = answerWeather(*request);
        g_answerUnit = L"Current weather";
        g_answerNote = L"wttr.in";
    } else g_answer = dates::evaluate(trimmed);
    if (!g_answer) g_answer = calc::evaluate(trimmed);
    if (!g_answer && g_currencyOn) {
        if (auto money = currency::parse(trimmed, localCurrency())) {
            g_answer = answerCurrency(*money, g_answerNote);
            for (const currency::Def& def : currency::kDefs)
                if (money->to == def.code) g_answerUnit = def.name;
        }
    }
    if (g_answer) out.push_back({Row::Kind::Answer, 0});  // an answer leads, as in NanoCast
    // Aliases and favorites name an app or command; resolved every pass, since g_apps is replaced in the background.
    auto resolveRow = [](const std::wstring& target) -> std::optional<Row> {
        if (int i = userlists::resolve(g_apps, target); i >= 0) return Row{Row::Kind::App, i};
        for (int i = 0; i < (int)std::size(kCommands); ++i)
            if (kCommands[i].enabled() && userlists::matches(kCommands[i], target)) return Row{Row::Kind::Command, i};
        for (int i = 0; i < (int)g_extCommands.size(); ++i)
            if (userlists::matches(g_extCommands[(size_t)i], target)) return Row{Row::Kind::ExtensionCommand, i};
        for (int i = 0; i < (int)g_quicklinks.size(); ++i)
            if (userlists::matches(g_quicklinks[i], target)) return Row{Row::Kind::Quicklink, i};
        for (int i = 0; i < (int)g_custom.size(); ++i)
            if (userlists::matches(g_custom[i], target)) return Row{Row::Kind::Custom, i};
        for (int i = 0; i < (int)g_windowSizes.size(); ++i)
            if (userlists::matches(g_windowSizes[i], target)) return Row{Row::Kind::WindowSize, i};
        for (int i = 0; i < (int)g_rooms.size(); ++i) {
            if (_wcsicmp(rooms::id(g_rooms[(size_t)i].name).c_str(), target.c_str()) == 0 ||
                _wcsicmp(g_rooms[(size_t)i].name.c_str(), target.c_str()) == 0)
                return Row{Row::Kind::Room, i};
        }
        return std::nullopt;
    };
    if (query.units.empty()) {  // the home view: favorites, then what was opened lately, then a few places to start
        auto shown = [&](const Row& row) {
            return std::any_of(out.begin(), out.end(), [&](const Row& r) { return r.kind == row.kind && r.index == row.index; });
        };
        auto add = [&](std::optional<Row> row, const wchar_t* section) {
            if (!row || shown(*row)) return false;
            row->section = section;
            out.push_back(*row);
            return true;
        };
        for (auto& target : g_favorites) add(resolveRow(target), L"Favorites");
        int recent = 0;
        for (const std::wstring* id : ranking::mostRecent(g_visits)) {
            if (recent == kHomeRecent) break;
            if (add(resolveRow(*id), L"Recent")) ++recent;
        }
        int suggested = 0;
        for (const wchar_t* id : {L"nanocast:clipboard", L"nanocast:files", L"nanocast:window", L"nanocast:quick-ai",
                                  L"nanocast:emoji", L"nanocast:settings"})
            if (suggested < kHomeSuggestions && add(resolveRow(id), L"Suggestions")) ++suggested;
        return;
    }
    std::unordered_map<const std::wstring*, match::SearchText> aliases;  // keyed by the address of the entry's id string; the first listed wins
    for (auto& a : g_aliases)
        if (auto row = resolveRow(a.target)) {
            const std::wstring& id = row->kind == Row::Kind::App              ? g_apps[row->index].id
                                     : row->kind == Row::Kind::ExtensionCommand ? g_extCommands[row->index].id
                                     : row->kind == Row::Kind::Quicklink      ? g_quicklinks[row->index].id
                                     : row->kind == Row::Kind::Custom         ? g_custom[row->index].id
                                     : row->kind == Row::Kind::WindowSize     ? g_windowSizes[row->index].id
                                     : row->kind == Row::Kind::Room           ? rooms::id(g_rooms[(size_t)row->index].name)
                                                                              : kCommands[row->index].id;
            aliases.try_emplace(&id, match::text(a.name));
        }
    for (int i = 0; i < (int)g_quicklinks.size(); ++i) {
        if (!quicklinks::hasQuery(g_quicklinks[i].target)) continue;
        if (auto arg = quicklinks::argumentFor(trimmed, g_quicklinks[i].name); arg && !arg->empty()) {
            out.push_back({Row::Kind::Quicklink, i, *arg});
            break;
        }
    }
    for (int i = 0; i < (int)g_custom.size(); ++i) {
        if (!customcommands::hasPlaceholder(g_custom[i].line)) continue;
        if (auto arg = quicklinks::argumentFor(trimmed, g_custom[i].name); arg && !arg->empty()) {
            out.push_back({Row::Kind::Custom, i, *arg});
            break;
        }
    }
    double t = now();
    const int qLength = (int)query.units.size();
    const int qLetters = match::countLetters(query.units);
    struct ScoredRow {
        ranking::Candidate cand;
        Row row;
        int order;
    };
    std::vector<ScoredRow> scored;
    int nextOrder = 0;
    auto consider = [&](const std::wstring& name, const std::wstring& id, const match::SearchText& text, Row row) {
        auto o = match::matchView(query.units, qLetters, text.units, text.humps.data(), text.humps.size());
        auto found = aliases.find(&id);
        const match::SearchText* alias = found == aliases.end() ? nullptr : &found->second;
        auto hit = alias ? ranking::aliasHit(alias->units, query.units) : ranking::AliasHit::None;
        // An alias that is neither an exact nor a prefix hit still counts as one more title, as upstream's alternates do.
        std::optional<match::Outcome> alt;
        if (alias && hit == ranking::AliasHit::None)
            alt = match::matchView(query.units, qLetters, alias->units, alias->humps.data(), alias->humps.size());
        bool titleHit = o && match::accepts(*o, qLength), altHit = alt && match::accepts(*alt, qLength);
        if (hit == ranking::AliasHit::None && !titleHit && !altHit) return;
        long long title = (std::max)(o ? o->value() : LLONG_MIN, alt ? alt->value() : LLONG_MIN);
        bool titleExact = (o && o->exact) || (alt && alt->exact);
        bool titlePrefix = text.units.starts_with(query.units) || (alt && alias->units.starts_with(query.units));
        ranking::Candidate c{title, titleExact, titlePrefix, {}, 1, &name, hit, alias != nullptr};
        if (auto v = g_visits.find(id); v != g_visits.end()) {
            c.frecency = ranking::frecency(v->second.anchor, t);
            c.term = ranking::termHit(ranking::recentTerms(v->second, t), query.units);
        }
        scored.push_back({c, row, nextOrder++});
    };
    for (int i = 0; i < (int)g_apps.size(); ++i)
        consider(g_apps[i].name, g_apps[i].id, g_apps[i].text, {Row::Kind::App, i});
    int commandIndex = 0;
    for (const Command& command : kCommands) {
        if (command.enabled()) consider(command.name, command.id, command.text, {Row::Kind::Command, commandIndex});
        ++commandIndex;
    }
    for (int i = 0; i < (int)g_extCommands.size(); ++i) {
        const auto& command = g_extCommands[(size_t)i];
        consider(command.name, command.id, g_extCommandText[(size_t)i], {Row::Kind::ExtensionCommand, i});
    }
    for (int i = 0; i < (int)g_quicklinks.size(); ++i)
        consider(g_quicklinks[i].name, g_quicklinks[i].id, g_quicklinks[i].text, {Row::Kind::Quicklink, i});
    for (int i = 0; i < (int)g_custom.size(); ++i)
        consider(g_custom[i].name, g_custom[i].id, g_customText[(size_t)i], {Row::Kind::Custom, i});
    for (int i = 0; i < (int)g_windowSizes.size(); ++i)
        consider(g_windowSizes[i].name, g_windowSizes[i].id, g_windowSizeText[(size_t)i], {Row::Kind::WindowSize, i});
    for (int i = 0; i < (int)g_rooms.size(); ++i)
        consider(g_rooms[(size_t)i].name, rooms::id(g_rooms[(size_t)i].name),
                 match::text(g_rooms[(size_t)i].name), {Row::Kind::Room, i});
    size_t length = query.units.size();
    auto less = [&](const ScoredRow& a, const ScoredRow& b) {
        int c = ranking::compare(a.cand, b.cand, length);
        return c != 0 ? c < 0 : a.order < b.order;
    };
    // Only the first kMaxAppRows rows are shown; partial_sort with original order matches stable_sort identically.
    if (scored.size() > (size_t)kMaxAppRows)
        std::partial_sort(scored.begin(), scored.begin() + kMaxAppRows, scored.end(), less);
    else
        std::sort(scored.begin(), scored.end(), less);
    for (int i = 0; i < (int)scored.size() && i < kMaxAppRows; ++i) out.push_back(scored[i].row);
    g_fallbackSection = fallbacks::sectionTitle(trimmed);
    auto commandRowIndex = [](const wchar_t* id) {
        for (int i = 0; i < (int)std::size(kCommands); ++i)
            if (kCommands[i].id == id) return i;
        return 0;  // unreachable: both fallback commands are built in
    };
    fallbacks::appendRows(out, g_fallbackEntries, [&](const fallbacks::Entry& entry) {
        const wchar_t* section = g_fallbackSection.c_str();
        if (entry.kind == fallbacks::Kind::QuickAI) return Row{Row::Kind::QuickAI, -1, trimmed, section};
        if (entry.kind == fallbacks::Kind::Snippets)
            return Row{Row::Kind::Command, commandRowIndex(fallbacks::kSnippetsId), trimmed, section};
        if (entry.kind == fallbacks::Kind::Files)
            return Row{Row::Kind::Command, commandRowIndex(fallbacks::kFilesId), trimmed, section};
        return Row{Row::Kind::Quicklink, entry.quicklink, trimmed, section};
    });
}

static void appsDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    switch (row.kind) {
    case Row::Kind::Answer:
        view.title = g_answer->display;
        if (g_answer->copy.empty()) {
            view.detail = g_answerNote;
        } else {
            view.detail = L"Copy answer";
            view.sub = g_answerNote;
        }
        break;
    case Row::Kind::Command: {
        const Command& command = kCommands[row.index];
        view.title = command.name;
        if (!row.argument.empty()) view.sub = singleLine(row.argument);
        view.detail = quickNeedsAi(command.id) ? L"Needs AI (set up AI chat)" : L"Command";
        break;
    }
    case Row::Kind::ExtensionCommand:
        view.title = g_extCommands[row.index].name;
        view.detail = g_extCommands[row.index].extensionTitle;
        break;
    case Row::Kind::Quicklink:
        view.title = g_quicklinks[row.index].name;
        view.detail = L"Quicklink";
        if (!row.argument.empty()) view.sub = singleLine(row.argument);
        break;
    case Row::Kind::Custom:
        view.title = g_custom[row.index].name;
        view.detail = L"Command";
        break;
    case Row::Kind::WindowSize:
        view.title = g_windowSizes[row.index].name;
        view.detail = L"Window size";
        break;
    case Row::Kind::Room:
        if (row.index >= 0 && row.index < (int)g_rooms.size()) {
            const rooms::Room& room = g_rooms[(size_t)row.index];
            view.title = room.name;
            view.detail = L"Room \u00B7 " + rooms::summary(room);
            view.sub = rooms::appNames(room);
        }
        break;
    case Row::Kind::QuickAI:
        if (row.index == -1 && !row.argument.empty()) {
            view.title = L"Ask Quick AI";
            view.sub = singleLine(row.argument);
            view.detail = L"Quick AI";
        }
        break;
    case Row::Kind::App: {
        const App& app = g_apps[row.index];
        view.title = app.name;
        view.detail = L"Application";
        view.icon = iconFor(app.id);
        break;
    }
    case Row::Kind::Clip:
    case Row::Kind::Window:
    case Row::Kind::Emoji:
    case Row::Kind::File:
    case Row::Kind::Snippet:
    case Row::Kind::Layout:
    case Row::Kind::RoomPick:
    case Row::Kind::Menu:
    case Row::Kind::Calendar:
    case Row::Kind::Note:
    case Row::Kind::Dictionary:
    case Row::Kind::Extension:
    case Row::Kind::Mcp:
    case Row::Kind::Sync:
    case Row::Kind::ScriptOutput:
        break;
    }
}

// Hands the foreground back to the app the user was in before running, as a paste does, so actions on
// "the active window" act on theirs rather than on the palette.
static void runCommand(const Command& c) {
    if (IsWindowVisible(g_wnd)) {
        if (IsWindow(g_previous)) SetForegroundWindow(g_previous);
        hide();
    }
    c.run();
}

// Argument mode: leave the name plus a space in the edit box so typing continues as its argument.
static void promptArgument(const std::wstring& name) {
    std::wstring text = name + L" ";
    g_switchingScreen = true;
    SetWindowTextW(g_edit, text.c_str());
    SendMessageW(g_edit, EM_SETSEL, (WPARAM)text.size(), (LPARAM)text.size());
    g_switchingScreen = false;
    refilter();
}

static void openQuicklink(const QuicklinkItem& q, const std::wstring& argument) {
    quicklinks::Context ctx;
    ctx.argument = argument;
    if (quicklinks::hasClipboard(q.target)) ctx.clipboard = readClipboardText().value_or(L"");
    GetLocalTime(&ctx.now);
    std::wstring target = quicklinks::expand(q.target, ctx);
    if (target.empty()) return;
    recordVisit(q.id);
    ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    hide();
}

static void runCustom(const customcommands::Entry& entry, const std::wstring& arg) {
    std::wstring line = customcommands::expand(entry.line, arg);
    if (line.empty()) return;
    wchar_t profile[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       *profile ? profile : nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return;
    }
    DWORD error = GetLastError();
    wchar_t* message = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   error, 0, (LPWSTR)&message, 0, nullptr);
    std::wstring text = L"Could not run \"" + entry.name + L"\".\n\n";
    if (message) {
        text += message;
        LocalFree(message);
    } else {
        text += L"Error " + std::to_wstring(error);
    }
    MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_ICONERROR);
}

static void startScriptOutput(const customcommands::Entry& entry, const std::wstring& arg) {
    std::wstring line = customcommands::expand(entry.line, arg);
    if (line.empty()) return;
    wchar_t profile[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    std::wstring cwd = profile;
    uint64_t generation = g_scriptGen.fetch_add(1) + 1;
    std::wstring title = entry.name;
    HWND wnd = g_wnd;
    std::thread([line = std::move(line), cwd = std::move(cwd), title = std::move(title), generation, wnd] {
        auto* done = new ScriptDone;
        done->generation = generation;
        done->title = title;
        auto result = customcommands::captureOutput(line, cwd);
        if (!result.started) {
            done->lines.push_back(result.error.empty() ? L"The command could not start." : result.error);
        } else {
            done->lines = std::move(result.lines);
            if (result.timedOut)
                done->lines.push_back(L"[timed out after " +
                                      std::to_wstring(customcommands::kOutputTimeoutMs / 1000) + L" s]");
            else if (result.exitCode != 0)
                done->lines.push_back(L"[exit code " + std::to_wstring(result.exitCode) + L"]");
        }
        if (!PostMessageW(wnd, WM_SCRIPT_DONE, 0, (LPARAM)done)) delete done;
    }).detach();
}

static void launchCustom(int index, const std::wstring& arg) {
    if (index < 0 || index >= (int)g_custom.size()) return;
    if (IsWindowVisible(g_wnd)) {
        if (IsWindow(g_previous)) SetForegroundWindow(g_previous);
        hide();
    }
    if (customcommands::showsOutput(g_custom[index].line)) startScriptOutput(g_custom[index], arg);
    else runCustom(g_custom[index], arg);
}

static void appsActivate(const Row& row, bool) {
    switch (row.kind) {
    case Row::Kind::Answer:  // the answer: copied ungrouped, so it pastes back as a number
        if (g_answer->copy.empty()) break;
        copyText(g_answer->copy);
        hide();
        break;
    case Row::Kind::Command:
        if (quickNeedsAi(kCommands[row.index].id)) break;
        recordVisit(kCommands[row.index].id);
        if (kCommands[row.index].screen) {
            if (row.argument.empty()) pushScreen(kCommands[row.index].screen);
            else pushScreenWithQuery(kCommands[row.index].screen, row.argument);
        } else runCommand(kCommands[row.index]);
        break;
    case Row::Kind::ExtensionCommand:
        recordVisit(g_extCommands[row.index].id);
        launchExtension(row.index);
        break;
    case Row::Kind::Custom:
        if (customcommands::hasPlaceholder(g_custom[row.index].line) && row.argument.empty()) {
            promptArgument(g_custom[row.index].name);
            break;
        }
        recordVisit(g_custom[row.index].id);
        launchCustom(row.index, row.argument);
        break;
    case Row::Kind::App: {
        const App& app = g_apps[row.index];
        ShellExecuteW(nullptr, nullptr, (L"shell:AppsFolder\\" + app.id).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        recordVisit(app.id);
        hide();
        break;
    }
    case Row::Kind::Room:
        if (row.index >= 0 && row.index < (int)g_rooms.size()) {
            recordVisit(rooms::id(g_rooms[(size_t)row.index].name));
            enterRoomAt(row.index);
        }
        break;
    case Row::Kind::Clip:
    case Row::Kind::Window:
    case Row::Kind::Emoji:
    case Row::Kind::File:
    case Row::Kind::Snippet:
    case Row::Kind::Layout:
    case Row::Kind::RoomPick:
    case Row::Kind::Menu:
    case Row::Kind::Calendar:
    case Row::Kind::Note:
    case Row::Kind::Dictionary:
    case Row::Kind::Extension:
    case Row::Kind::ScriptOutput:
        break;
    case Row::Kind::QuickAI:
        if (row.index == -1) {
            std::wstring question = row.argument;
            startQuickAI(question);
        }
    case Row::Kind::Mcp:
    case Row::Kind::Sync:
        break;
    case Row::Kind::Quicklink: {
        const QuicklinkItem& q = g_quicklinks[row.index];
        if (quicklinks::hasQuery(q.target) && row.argument.empty()) promptArgument(q.name);
        else openQuicklink(q, row.argument);
        break;
    }
    case Row::Kind::WindowSize:
        recordVisit(g_windowSizes[row.index].id);
        runWindowSize(row.index);
        break;
    }
}

static void clipboardCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    auto found = clip::search(g_clips, trimmed, clip::kMaxEntries);
    out.reserve(out.size() + found.size());
    for (int i : found) out.push_back({Row::Kind::Clip, i});
}

static void clipboardDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Clip) return;
    const clip::Entry& entry = g_clips.entries[row.index];
    view.title = clip::title(entry);
    view.detail = clip::subtitle(entry, now());
    if (entry.kind == clip::Kind::Image) view.icon = clipThumbnail(entry.hash);
}

static void clipboardActivate(const Row& row, bool alternate) {
    if (row.kind == Row::Kind::Clip) useClip(row.index, alternate);
}

static void scriptCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (g_scriptLines.empty()) {
        out.push_back({Row::Kind::ScriptOutput, -1, L"No output"});
        return;
    }
    for (int i = 0; i < (int)g_scriptLines.size(); ++i)
        if (trimmed.empty() || clip::contains(g_scriptLines[i], trimmed)) out.push_back({Row::Kind::ScriptOutput, i});
    if (out.empty()) out.push_back({Row::Kind::ScriptOutput, -1, L"No matching output"});
}

static void scriptDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::ScriptOutput) return;
    if (row.index >= 0 && row.index < (int)g_scriptLines.size())
        view.title = g_scriptLines[row.index];
    else
        view.title = row.argument;
}

static void scriptActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::ScriptOutput || row.index < 0 || row.index >= (int)g_scriptLines.size()) return;
    copyText(g_scriptLines[row.index]);
    hide();
}

static std::wstring exeStem(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t start = slash == std::wstring::npos ? 0 : slash + 1;
    size_t dot = path.rfind(L'.');
    if (dot == std::wstring::npos || dot < start) dot = path.size();
    return path.substr(start, dot - start);
}

// shortcut: caches up to 64 exe file descriptions for the process lifetime; clear if an exe is upgraded in place.
static std::wstring fileDescription(const std::wstring& path) {
    if (auto it = g_fileDescCache.find(path); it != g_fileDescCache.end()) return it->second;
    std::wstring result;
    DWORD unused = 0;
    DWORD bytes = GetFileVersionInfoSizeW(path.c_str(), &unused);
    if (bytes) {
        std::vector<BYTE> data(bytes);
        if (GetFileVersionInfoW(path.c_str(), 0, bytes, data.data())) {
            struct Translation { WORD language, codepage; } * translations = nullptr;
            UINT count = 0;
            if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**)&translations, &count) &&
                count >= sizeof(Translation)) {
                wchar_t key[64];
                swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", translations->language,
                           translations->codepage);
                wchar_t* desc = nullptr;
                UINT descLen = 0;
                if (VerQueryValueW(data.data(), key, (void**)&desc, &descLen) && descLen && desc[0])
                    result = desc;
            }
        }
    }
    if (result.empty()) result = exeStem(path);
    if (g_fileDescCache.size() >= 64) g_fileDescCache.clear();
    g_fileDescCache[path] = result;
    return result;
}

static std::wstring processName(DWORD pid) {
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return L"";
    wchar_t path[2048];  // shortcut: longer exe paths fall back to an empty subtitle, upgrade to a growing buffer if one shows up
    DWORD size = (DWORD)std::size(path);
    std::wstring name;
    if (QueryFullProcessImageNameW(proc, 0, path, &size)) name = fileDescription(std::wstring(path, size));
    CloseHandle(proc);
    return name;
}

// Alt+Tab lists one window per root owner: the owner, or its visible last active popup.
static bool ownedByAnother(HWND hwnd) {
    HWND walk = GetAncestor(hwnd, GA_ROOTOWNER);
    if (!walk) return true;
    for (HWND popup; (popup = GetLastActivePopup(walk)) != walk;) {
        if (IsWindowVisible(popup)) break;
        walk = popup;
    }
    return walk != hwnd;
}

static BOOL CALLBACK collectWindow(HWND hwnd, LPARAM l) {
    windowlist::Facts facts;
    facts.visible = IsWindowVisible(hwnd) != 0;
    if (!facts.visible) return TRUE;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof cloaked))) facts.cloaked = cloaked != 0;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    facts.toolWindow = (ex & WS_EX_TOOLWINDOW) != 0;
    facts.appWindow = (ex & WS_EX_APPWINDOW) != 0;
    facts.owned = ownedByAnother(hwnd);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    facts.self = pid == GetCurrentProcessId();
    int len = GetWindowTextLengthW(hwnd);
    facts.hasTitle = len > 0;
    if (!windowlist::eligible(facts)) return TRUE;
    std::wstring title(len + 1, L'\0');
    int n = GetWindowTextW(hwnd, title.data(), len + 1);
    if (n <= 0) return TRUE;
    title.resize(n);
    if (title.find_first_not_of(L" \t\r\n") == std::wstring::npos) return TRUE;
    WindowRow row;
    row.hwnd = hwnd;
    row.title = std::move(title);
    row.app = processName(pid);
    row.titleText = match::text(row.title);
    row.appText = match::text(row.app);
    ((std::vector<WindowRow>*)l)->push_back(std::move(row));
    return TRUE;
}

static void clearWindowSnapshot() {
    for (auto& w : g_windows)
        if (w.icon) DeleteObject(w.icon);
    std::vector<WindowRow>().swap(g_windows);  // release the buffer too, not just its contents
    g_windowsLoaded = false;
}

static void refreshWindows() {
    clearWindowSnapshot();
    EnumWindows(collectWindow, (LPARAM)&g_windows);
    g_windowsLoaded = true;
}

static HBITMAP bitmapFromIcon(HICON icon) {
    if (!icon) return nullptr;
    HDC screen = GetDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = S(kIcon);
    bi.bmiHeader.biHeight = -S(kIcon);
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HDC mem = CreateCompatibleDC(screen);
        HGDIOBJ old = SelectObject(mem, bmp);
        DrawIconEx(mem, 0, 0, icon, S(kIcon), S(kIcon), 0, nullptr, DI_NORMAL);
        SelectObject(mem, old);
        DeleteDC(mem);
    }
    ReleaseDC(nullptr, screen);
    return bmp;
}

static void emojiCompute(const std::wstring& trimmed, const match::SearchText& query, std::vector<Row>& out) {
    if (trimmed.empty()) {
        auto recent = emoji::recent(g_visits, now());
        for (uint32_t i : recent) out.push_back({Row::Kind::Emoji, (int)i});
        for (uint32_t i = 0; i < emoji::count(); ++i)
            if (std::find(recent.begin(), recent.end(), i) == recent.end()) out.push_back({Row::Kind::Emoji, (int)i});
        return;
    }
    for (const auto& hit : emoji::search(trimmed, query, &g_visits, now()))
        out.push_back({Row::Kind::Emoji, (int)hit.index});
}

static void emojiDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Emoji || row.index < 0 || row.index >= (int)emoji::count()) return;
    view.title = emoji::displayName((uint32_t)row.index);
    view.detail = L"Emoji";
    view.lead = emoji::at((uint32_t)row.index).glyph;
}

static void emojiActivate(const Row& row, bool alternate) {
    if (row.kind != Row::Kind::Emoji || row.index < 0 || row.index >= (int)emoji::count()) return;
    uint32_t i = (uint32_t)row.index;
    recordVisit(emoji::id(i));
    pasteText(emoji::at(i).glyph, alternate);
}

static void windowCompute(const std::wstring&, const match::SearchText& query, std::vector<Row>& out) {
    if (!g_windowsLoaded) refreshWindows();  // one sweep per open; EnumWindows order is the recency order
    auto found = windowlist::search(g_windows, query);
    out.reserve(out.size() + found.size());
    for (int i : found) out.push_back({Row::Kind::Window, i});
}

static void windowDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Window || row.index < 0 || row.index >= (int)g_windows.size()) return;
    WindowRow& w = g_windows[row.index];
    if (!w.iconTried) {
        w.iconTried = true;
        HICON icon = nullptr;
        DWORD_PTR found = 0;
        if (SendMessageTimeoutW(w.hwnd, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &found) && found)
            icon = (HICON)found;
        found = 0;
        if (!icon && SendMessageTimeoutW(w.hwnd, WM_GETICON, ICON_SMALL, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &found) &&
            found)
            icon = (HICON)found;
        if (!icon) icon = (HICON)GetClassLongPtrW(w.hwnd, GCLP_HICONSM);
        w.icon = bitmapFromIcon(icon);
    }
    view.title = w.title;
    view.detail = w.app;
    view.icon = w.icon;
}

static void windowActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Window || row.index < 0 || row.index >= (int)g_windows.size()) return;
    HWND target = g_windows[row.index].hwnd;
    if (!IsWindow(target)) return;
    if (IsIconic(target)) ShowWindow(target, SW_RESTORE);
    // While the palette still owns the foreground, since Windows refuses it once hidden.
    SetForegroundWindow(target);
    hide();
}

static void performWindowSize(int index) {
    if (index < 0 || index >= (int)g_windowSizes.size()) return;
    HWND foreground = GetForegroundWindow();
    if (!foreground) return;
    HMONITOR monitor = MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof info};
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return;
    windowlayout::Rect work{info.rcWork.left, info.rcWork.top, info.rcWork.right, info.rcWork.bottom};
    windowlayout::performRect(windowsizes::resolve(g_windowSizes[index], work));
}

static void runWindowSize(int index) {
    if (IsWindowVisible(g_wnd)) {
        if (IsWindow(g_previous)) SetForegroundWindow(g_previous);
        hide();
    }
    performWindowSize(index);
}

static void clearMenuSnapshot() {
    g_menuGeneration.fetch_add(1);  // cancels an in-flight walk
    std::vector<menusearch::Item>().swap(g_menuItems);  // release the buffer too, not just its contents
    g_menuReading = g_menuDone = g_menuHasMenuBar = false;
    g_menuTarget = nullptr;
    g_menuApp.clear();
}

static void startMenuWalk() {
    g_menuReading = true;
    g_menuDone = false;
    g_menuHasMenuBar = false;
    g_menuItems.clear();
    uint64_t generation = g_menuGeneration.fetch_add(1) + 1;
    g_menuTarget = IsWindow(g_previous) ? g_previous : nullptr;
    if (!g_menuTarget) {
        g_menuReading = false;
        g_menuDone = true;
        g_menuApp.clear();
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(g_menuTarget, &pid);
    g_menuApp = processName(pid);
    HWND target = g_menuTarget;
    std::thread([target, generation] {
        auto* done = new MenuWalkDone;
        done->generation = generation;
        bool hasBar = false;
        done->items = menusearch::walkWin32(target, &hasBar);
        if (done->items.empty()) {
            bool uiaBar = false;
            std::vector<menusearch::Item> uiaItems;
            menuautomation::walkUia(target, uiaItems, &uiaBar);
            if (uiaBar) hasBar = true;
            if (done->items.empty()) done->items = std::move(uiaItems);
        }
        done->hasMenuBar = hasBar;
        if (g_menuGeneration.load() != generation || !PostMessageW(g_wnd, WM_MENU_DONE, 0, (LPARAM)done))
            delete done;
    }).detach();
}

static void menuCompute(const std::wstring& trimmed, const match::SearchText& query, std::vector<Row>& out) {
    if (!g_menuReading && !g_menuDone) startMenuWalk();
    if (g_menuReading) {
        out.push_back({Row::Kind::Menu, -1, L"Reading menu\u2026"});
        return;
    }
    if (!g_menuTarget) {
        out.push_back({Row::Kind::Menu, -1, L"No application to search"});
        return;
    }
    if (!g_menuHasMenuBar) {
        out.push_back({Row::Kind::Menu, -1,
                       g_menuApp.empty() ? L"No menu bar to search" : g_menuApp + L" has no menu bar to search"});
        return;
    }
    if (g_menuItems.empty()) {
        out.push_back({Row::Kind::Menu, -1,
                       g_menuApp.empty() ? L"No menu items found" : L"No menu items found in " + g_menuApp});
        return;
    }
    if (trimmed.empty()) {
        for (int i = 0; i < (int)g_menuItems.size(); ++i) out.push_back({Row::Kind::Menu, i});
        return;
    }
    for (int i : menusearch::rank(g_menuItems, query)) out.push_back({Row::Kind::Menu, i});
}

static void menuDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Menu) return;
    if (row.index < 0) {
        view.title = row.argument;
        return;
    }
    if (row.index >= (int)g_menuItems.size()) return;
    const menusearch::Item& item = g_menuItems[row.index];
    view.title = item.path;
    view.detail = item.shortcut;
}

static void menuActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Menu || row.index < 0 || row.index >= (int)g_menuItems.size()) return;
    HWND target = g_menuTarget;
    if (!IsWindow(target)) return;
    menusearch::Item item = g_menuItems[row.index];  // the snapshot is freed by hide()
    if (IsIconic(target)) ShowWindow(target, SW_RESTORE);
    // While the palette still owns the foreground, since Windows refuses it once hidden.
    SetForegroundWindow(target);
    hide();
    if (item.uia) {
        std::thread([target, parents = std::move(item.parents), title = item.title] {
            menuautomation::invokeUia(target, parents, title);
        }).detach();
    } else {
        menusearch::invokeWin32(target, item);
    }
}

static void filesCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (g_wnd) KillTimer(g_wnd, kFilesTimer);
    g_fileGeneration.fetch_add(1);
    g_fileQuery = trimmed;
    if (!filesearch::wantsSearch(trimmed)) {
        std::vector<filesearch::Hit>().swap(g_files);
        g_filesPending = false;
        return;
    }
    for (int i = 0; i < (int)g_files.size(); ++i) out.push_back({Row::Kind::File, i});
    if (g_wnd) g_filesPending = SetTimer(g_wnd, kFilesTimer, filesearch::kDebounceMs, nullptr) != 0;
}

static void filesDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::File || row.index < 0 || row.index >= (int)g_files.size()) return;
    const filesearch::Hit& hit = g_files[row.index];
    view.title = hit.name;
    view.detail = hit.parent;
    view.icon = fileIconFor(hit.path);
}

static void filesActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::File || row.index < 0 || row.index >= (int)g_files.size()) return;
    const std::wstring path = g_files[row.index].path;
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    hide();
}

static void calendarCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (!g_calendarLoaded && !g_calendarLoading) {
        g_calendarLoading = true;
        uint64_t generation = g_calendarGeneration.load();
        double nowUtc = now();
        std::thread([generation, nowUtc] {
            auto* done = new CalendarDone;
            done->generation = generation;
            done->result = calendarsource::load(nowUtc, calendar::kSpanDays);
            if (g_calendarGeneration.load() != generation || !PostMessageW(g_wnd, WM_CALENDAR_DONE, 0, (LPARAM)done))
                delete done;
        }).detach();
    }
    g_calendarRows.clear();
    if (!g_calendarLoaded) {
        g_calendarRows.push_back({true, L"Loading calendar\u2026", -1});
        out.push_back({Row::Kind::Calendar, 0});
        return;
    }
    auto indices = calendar::rowIndicesFor(g_calendarEvents, now(), trimmed);
    if (indices.empty()) {
        std::wstring message;
        if (!g_calendarAvailable) message = g_calendarNotice;
        else if (!trimmed.empty()) message = L"No matching meetings";
        else message = g_calendarNotice.empty() ? L"Nothing scheduled in the next 7 days" : g_calendarNotice;
        g_calendarRows.push_back({true, message, -1});
        out.push_back({Row::Kind::Calendar, 0});
        return;
    }
    auto groups = calendar::groupIndicesByDay(g_calendarEvents, indices, calendar::todayIndexAt(now()));
    auto ctx = dates::detail::defaultContext();
    for (const auto& group : groups) {
        g_calendarRows.push_back({true, calendar::dayTitle(group.day, ctx), -1});
        for (size_t index : group.meetings) g_calendarRows.push_back({false, L"", (int)index});
    }
    for (int i = 0; i < (int)g_calendarRows.size(); ++i) out.push_back({Row::Kind::Calendar, i});
}

static void calendarDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Calendar || row.index < 0 || row.index >= (int)g_calendarRows.size()) return;
    const CalendarDisplayRow& display = g_calendarRows[row.index];
    if (display.header) {
        view.title = display.label;
        return;
    }
    if (display.event < 0 || display.event >= (int)g_calendarEvents.size()) return;
    const calendar::Event& event = g_calendarEvents[display.event];
    auto ctx = dates::detail::defaultContext();
    view.title = calendar::timeRange(event, ctx) + L"  " + event.title;
    if (event.link) view.detail = calendar::providerTitle(event.link->provider);
    else view.detail = event.location;
}

static void calendarActivate(const Row& row, bool alternate) {
    if (row.kind != Row::Kind::Calendar || row.index < 0 || row.index >= (int)g_calendarRows.size()) return;
    const CalendarDisplayRow& display = g_calendarRows[row.index];
    if (display.header || display.event < 0 || display.event >= (int)g_calendarEvents.size()) return;
    const calendar::Event& event = g_calendarEvents[display.event];
    if (!event.link) return;
    if (alternate) {
        copyText(event.link->url);
        hide();
        return;
    }
    ShellExecuteW(nullptr, L"open", event.link->url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    hide();
}

static void joinNextMeeting() {
    // shortcut: reads synchronously after the palette hides; move to a worker if a slow Outlook profile stalls it.
    auto result = calendarsource::load(now(), calendar::kSpanDays);
    auto pick = calendar::nextMeetingIndex(result.events, now(), calendar::kJoinLeadMinutes);
    if (!pick) {
        MessageBoxW(nullptr, L"Nothing to join right now.", L"NanoCast", MB_ICONINFORMATION | MB_OK);
        return;
    }
    ShellExecuteW(nullptr, L"open", result.events[*pick].link->url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static std::wstring snippetUUID() {
    GUID g{};
    if (FAILED(CoCreateGuid(&g))) return L"";
    wchar_t buf[40];
    swprintf_s(buf, L"%08lX-%04hX-%04hX-%02X%02X-%02X%02X%02X%02X%02X%02X", g.Data1, g.Data2, g.Data3, g.Data4[0],
               g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

static snippets::Context snippetContext(std::wstring& currentClipboard, std::vector<std::wstring>& loaded) {
    snippets::Context ctx;
    if (auto clip = readClipboardText()) {
        currentClipboard = std::move(*clip);
        ctx.clipboardHistory.push_back(currentClipboard);
    }
    for (auto& entry : g_clips.entries) {
        if (entry.kind != clip::Kind::Text) continue;
        std::wstring text;
        if (!g_clips.loadText(entry, text)) continue;
        if (ctx.clipboardHistory.empty() || ctx.clipboardHistory.back() != std::wstring_view(text)) {
            loaded.push_back(std::move(text));
            ctx.clipboardHistory.push_back(loaded.back());
        }
    }
    GetLocalTime(&ctx.now);
    ctx.makeUUID = &snippetUUID;
    return ctx;
}

static void loadSnippets() {
    g_snippets = snippets::load(g_snippetsPath);
    std::vector<snippets::KeywordMatcher::Keyword> keywords;
    for (int i = 0; i < (int)g_snippets.size(); ++i)
        if (!g_snippets[i].keyword.empty()) keywords.emplace_back(i, g_snippets[i].keyword);
    g_snippetKeywords.update(std::move(keywords));
    g_snippetsDirty = false;
}

static void snippetsCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (g_snippetsDirty) loadSnippets();
    for (int i : snippets::search(g_snippets, trimmed)) out.push_back({Row::Kind::Snippet, i});
}

static void snippetsDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Snippet) return;
    const snippets::Snippet& snippet = g_snippets[row.index];
    view.title = snippet.name;
    view.detail = snippets::preview(snippet.text);
}

static void snippetsActivate(const Row& row, bool alternate) {
    if (row.kind != Row::Kind::Snippet || row.index < 0 || row.index >= (int)g_snippets.size()) return;
    std::wstring currentClipboard;
    std::vector<std::wstring> clipTexts;
    auto ctx = snippetContext(currentClipboard, clipTexts);
    auto expanded = snippets::expand(g_snippets[row.index], ctx);
    if (alternate) {  // Ctrl+Enter copies the expanded text, like the clipboard screen
        copyText(expanded.text);
        hide();
        return;
    }
    // shortcut: {cursor} only moves left from the paste end, capped at 200 arrows; wait for the target if it drifts.
    int arrows = expanded.cursorOffsetFromEnd ? (int)(std::min)(*expanded.cursorOffsetFromEnd, (size_t)200) : 0;
    copyForPaste(expanded.text, true);
    pasteInto(g_previous, arrows);
}

static void saveWindowLayout() {
    g_layoutDraft = layouts::captureLayout(L"");
    if (g_layoutDraft.entries.empty()) {
        MessageBoxW(nullptr, L"NanoCast could not find any open windows to save.", L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    show(&kSaveLayoutScreen, true);
}

static void saveLayoutCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (!trimmed.empty()) out.push_back({Row::Kind::Layout, -1, trimmed});
}

static void saveLayoutDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Layout) return;
    if (row.index < 0) {
        view.title = row.argument;
        view.detail = L"Save layout";
    } else if (row.index < (int)g_layouts.size()) {
        view.title = g_layouts[row.index].name;
        view.detail = layouts::summary(g_layouts[row.index]);
    }
}

static void saveLayoutNamed(const std::wstring& rawName) {
    std::wstring name = layouts::trim(rawName);
    if (name.empty()) return;
    if (layouts::findByName(g_layouts, name) >= 0) {
        MessageBoxW(g_wnd, L"A window layout with this name already exists.", L"NanoCast", MB_ICONWARNING);
        SetFocus(g_edit);
        return;
    }
    if (g_layouts.size() >= layouts::kMaxLayouts) {
        MessageBoxW(g_wnd, L"Too many saved window layouts.", L"NanoCast", MB_ICONWARNING);
        SetFocus(g_edit);
        return;
    }
    g_layoutDraft.name = name;
    auto updated = g_layouts;
    updated.push_back(g_layoutDraft);
    std::stable_sort(updated.begin(), updated.end(), [](const layouts::Layout& a, const layouts::Layout& b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    if (!layouts::save(updated, g_layoutsPath)) {
        MessageBoxW(g_wnd, L"Could not write layouts.ini.", L"NanoCast", MB_ICONERROR);
        SetFocus(g_edit);
        return;
    }
    g_layouts = std::move(updated);
    std::vector<layouts::Entry>().swap(g_layoutDraft.entries);
    hide();
}

static void saveLayoutActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Layout) return;
    if (row.index < 0) saveLayoutNamed(row.argument);
}

static void clearLayoutPending() {
    if (g_wnd) KillTimer(g_wnd, kLayoutTimer);
    std::vector<PendingLayoutWindow>().swap(g_layoutPending);
    std::vector<HWND>().swap(g_layoutBound);
}

static void restoreLayout(const layouts::Layout& layout) {
    clearLayoutPending();
    auto displays = layouts::connectedDisplays();
    if (displays.empty()) return;
    auto windows = layouts::snapshotWindows();
    std::vector<layouts::LiveWindow> live;
    live.reserve(windows.size());
    for (auto& w : windows) live.push_back(w.live);
    for (auto& item : layouts::plan(layout, displays, live)) {
        if (item.entry < 0 || item.entry >= (int)layout.entries.size()) continue;
        const layouts::Entry& entry = layout.entries[item.entry];
        if (item.live >= 0 && item.live < (int)windows.size() && IsWindow(windows[item.live].hwnd)) {
            HWND hwnd = windows[item.live].hwnd;
            layouts::placeWindow(hwnd, item.target, item.state);
            g_layoutBound.push_back(hwnd);
            continue;
        }
        bool already = false;
        for (auto& p : g_layoutPending)
            if (layouts::sameApp(p.entry, entry)) already = true;
        if (already || !layouts::launchEntry(entry)) continue;
        g_layoutPending.push_back({entry, item.target, item.state});
    }
    if (!g_layoutPending.empty()) {
        g_layoutDeadline = GetTickCount64() + layouts::kLaunchDeadlineMs;
        SetTimer(g_wnd, kLayoutTimer, layouts::kLaunchPollMs, nullptr);
    }
}

static void runLayout(const layouts::Layout& layout) {
    if (IsWindowVisible(g_wnd)) hide();
    restoreLayout(layout);
}

static void tickLayoutPending() {
    if (g_layoutPending.empty()) {
        KillTimer(g_wnd, kLayoutTimer);
        return;
    }
    if (GetTickCount64() >= g_layoutDeadline) {
        clearLayoutPending();
        return;
    }
    auto windows = layouts::snapshotWindows();
    std::vector<layouts::LiveWindow> live;
    live.reserve(windows.size());
    for (auto& w : windows) live.push_back(w.live);
    std::vector<bool> used(windows.size(), false);
    for (size_t i = 0; i < windows.size(); ++i)
        for (HWND hwnd : g_layoutBound)
            if (hwnd == windows[i].hwnd) used[i] = true;
    for (size_t p = 0; p < g_layoutPending.size();) {
        int found = layouts::findWindow(g_layoutPending[p].entry, live, used);
        if (found < 0) {
            ++p;
            continue;
        }
        HWND hwnd = windows[found].hwnd;
        layouts::placeWindow(hwnd, g_layoutPending[p].target, g_layoutPending[p].state);
        g_layoutBound.push_back(hwnd);
        used[found] = true;
        g_layoutPending.erase(g_layoutPending.begin() + (ptrdiff_t)p);
    }
    if (g_layoutPending.empty()) clearLayoutPending();
}

static void layoutsCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (trimmed.empty()) g_layouts = layouts::load(g_layoutsPath);
    for (int i : layouts::search(g_layouts, trimmed)) out.push_back({Row::Kind::Layout, i});
}

static void layoutsDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Layout || row.index < 0 || row.index >= (int)g_layouts.size()) return;
    view.title = g_layouts[row.index].name;
    view.detail = layouts::summary(g_layouts[row.index]);
}

static void layoutsActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Layout || row.index < 0 || row.index >= (int)g_layouts.size()) return;
    runLayout(g_layouts[row.index]);
}

// ---- Rooms ------------------------------------------------------------------
// shortcut: palette rows stand in for upstream's room preview and HUD; add an overlay window if a
// live preview is needed.

static bool roomsTargetDisplay(rooms::Display& out) {
    if (auto display = rooms::cursorDisplay()) {
        out = *display;
        return true;
    }
    auto displays = rooms::connectedDisplays();
    if (displays.empty()) return false;
    out = displays[0];
    return true;
}

static const wchar_t* roomValidationMessage(rooms::Validation validation) {
    switch (validation) {
    case rooms::Validation::EmptyName: return L"Enter a name for the room.";
    case rooms::Validation::DuplicateName: return L"A room with this name already exists.";
    case rooms::Validation::NoWindows: return L"Choose at least one window for the room.";
    case rooms::Validation::InvalidCharacter: return L"Names cannot contain null characters.";
    default: return L"";
    }
}

static void roomsCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    for (int i : rooms::search(g_rooms, trimmed)) out.push_back({Row::Kind::Room, i});
    if (!trimmed.empty()) {
        if (int existing = rooms::findByName(g_rooms, trimmed); existing >= 0)
            out.push_back({Row::Kind::Room, -2, g_rooms[(size_t)existing].name});
        else
            out.push_back({Row::Kind::Room, -1, trimmed});
    }
}

static void roomsDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Room) return;
    if (row.index < 0) {
        if (row.index == -1) view.title = L"Create Room \u201C" + row.argument + L"\u201D";
        else if (row.index == -2) view.title = L"Choose Windows for \u201C" + row.argument + L"\u201D";
        if (row.index == -1 || row.index == -2)
            view.detail = L"Pick the open windows that belong in it";
        return;
    }
    if (row.index >= (int)g_rooms.size()) return;
    const rooms::Room& room = g_rooms[(size_t)row.index];
    view.title = room.name;
    std::wstring detail;
    if (!g_currentRoom.empty() && _wcsicmp(g_currentRoom.c_str(), room.name.c_str()) == 0) detail = L"Current \u00B7 ";
    rooms::Display target;
    std::wstring device;
    if (roomsTargetDisplay(target)) device = target.device;
    detail += rooms::summary(room) + L" \u00B7 " + rooms::kindTitle(room.layoutOn(device));
    view.detail = detail;
    view.sub = rooms::appNames(room);
}

static void roomsActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Room) return;
    if (row.index >= 0 && row.index < (int)g_rooms.size()) {
        recordVisit(rooms::id(g_rooms[(size_t)row.index].name));
        enterRoomAt(row.index);
    } else if (row.index == -1) {
        openRoomPicker(L"", row.argument);
    } else if (row.index == -2) {
        openRoomPicker(row.argument, row.argument);
    }
}

static bool sameRoomPick(const RoomPickerState::Pick& lhs, const RoomPickerState::Pick& rhs) {
    if (lhs.isApp != rhs.isApp) return false;
    if (!lhs.isApp) return lhs.live.hwnd != 0 && lhs.live.hwnd == rhs.live.hwnd;
    return rooms::appKey(lhs.app, lhs.appId, lhs.appName) == rooms::appKey(rhs.app, rhs.appId, rhs.appName);
}

static bool samePickAsRow(const RoomPickerState::Pick& pick, const RoomPickRow& row) {
    if (pick.isApp != row.isApp) return false;
    if (!pick.isApp) return pick.live.hwnd != 0 && pick.live.hwnd == row.live.hwnd;
    return rooms::appKey(pick.app, pick.appId, pick.appName) == rooms::appKey(row.app, row.appId, row.appName);
}

static void openRoomPicker(const std::wstring& editing, const std::wstring& name) {
    clearRoomPicker();
    g_roomPicker.editing = editing;
    g_roomPicker.name = layouts::trim(name);
    if (IsWindowVisible(g_wnd)) pushScreen(&kRoomPickerScreen);
    else show(&kRoomPickerScreen, true);
}

static void loadRoomPickerSnapshot() {
    g_roomPicker.windows = rooms::snapshotWindows();
    g_roomPicker.picks.clear();
    g_roomPicker.loaded = true;
    if (g_roomPicker.editing.empty()) return;
    int roomIndex = rooms::findByName(g_rooms, g_roomPicker.editing);
    if (roomIndex < 0) return;
    const rooms::Room& room = g_rooms[(size_t)roomIndex];
    auto assignment = rooms::matchWindows(room.windows, g_roomPicker.windows,
                                          rooms::claimedHwnds(g_rooms, room.name));
    for (int i = 0; i < (int)room.windows.size(); ++i) {
        const rooms::Window& member = room.windows[(size_t)i];
        RoomPickerState::Pick pick;
        if (assignment[(size_t)i] >= 0) {
            pick.isApp = false;
            pick.live = g_roomPicker.windows[(size_t)assignment[(size_t)i]];
            pick.app = pick.live.app;
            pick.appId = pick.live.appId;
            pick.appName = pick.live.appName;
        } else {
            pick.isApp = true;
            pick.app = member.app;
            pick.appId = member.appId;
            pick.appName = member.appName;
        }
        bool duplicate = false;
        for (const auto& existing : g_roomPicker.picks)
            if (sameRoomPick(existing, pick)) duplicate = true;
        if (!duplicate) g_roomPicker.picks.push_back(std::move(pick));
    }
}

static void roomPickCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (!g_roomPicker.loaded) loadRoomPickerSnapshot();
    g_roomPickRows.clear();
    std::wstring folded = layouts::folded(trimmed);
    auto matches = [&](const std::wstring& text) {
        return trimmed.empty() || layouts::folded(text).find(folded) != std::wstring::npos;
    };
    auto markPicked = [&](RoomPickRow& row) {
        for (size_t i = 0; i < g_roomPicker.picks.size(); ++i)
            if (samePickAsRow(g_roomPicker.picks[i], row)) {
                row.picked = true;
                row.pickNumber = (int)i + 1;
                break;
            }
    };
    for (const rooms::LiveWindow& window : g_roomPicker.windows) {
        if (!trimmed.empty() && !matches(window.title) && !matches(window.appName)) continue;
        RoomPickRow row;
        row.isApp = false;
        row.live = window;
        row.app = window.app;
        row.appId = window.appId;
        row.appName = window.appName;
        markPicked(row);
        g_roomPickRows.push_back(std::move(row));
    }
    auto addAppRow = [&](const std::wstring& app, const std::wstring& appId, const std::wstring& appName) {
        if (!matches(appName)) return false;
        RoomPickRow row;
        row.isApp = true;
        row.app = app;
        row.appId = appId;
        row.appName = appName;
        for (const RoomPickRow& existing : g_roomPickRows) {
            if (!existing.isApp) continue;
            if (rooms::appKey(existing.app, existing.appId, existing.appName) ==
                rooms::appKey(app, appId, appName))
                return false;
        }
        markPicked(row);
        g_roomPickRows.push_back(std::move(row));
        return true;
    };
    if (trimmed.empty()) {
        for (const auto& pick : g_roomPicker.picks)
            if (pick.isApp) addAppRow(pick.app, pick.appId, pick.appName);
    } else {
        for (const auto& pick : g_roomPicker.picks)
            if (pick.isApp) addAppRow(pick.app, pick.appId, pick.appName);
        int added = 0;
        for (const App& app : g_apps) {
            if (added >= 30) break;
            if (!matches(app.name)) continue;
            bool open = false;
            for (const auto& window : g_roomPicker.windows)
                if (window.appId == app.id || _wcsicmp(window.appName.c_str(), app.name.c_str()) == 0) {
                    open = true;
                    break;
                }
            if (open) continue;
            if (addAppRow(L"", app.id, app.name)) ++added;
        }
    }
    for (int i = 0; i < (int)g_roomPickRows.size(); ++i) out.push_back({Row::Kind::RoomPick, i});
}

static void roomPickDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::RoomPick || row.index < 0 || row.index >= (int)g_roomPickRows.size()) return;
    const RoomPickRow& pick = g_roomPickRows[(size_t)row.index];
    std::wstring detail = pick.isApp ? L"App" : pick.appName;
    if (pick.isApp) view.title = pick.appName;
    else view.title = pick.live.title.empty() ? pick.appName : pick.live.title;
    if (pick.picked) detail = L"#" + std::to_wstring(pick.pickNumber) + (detail.empty() ? L"" : L" \u00B7 " + detail);
    view.detail = detail;
}

static void toggleRoomPick(size_t rowIndex) {
    if (rowIndex >= g_roomPickRows.size()) return;
    const RoomPickRow row = g_roomPickRows[rowIndex];
    int found = -1;
    for (int i = 0; i < (int)g_roomPicker.picks.size(); ++i)
        if (samePickAsRow(g_roomPicker.picks[(size_t)i], row)) found = i;
    if (found >= 0) {
        g_roomPicker.picks.erase(g_roomPicker.picks.begin() + found);
    } else {
        RoomPickerState::Pick pick;
        pick.isApp = row.isApp;
        pick.live = row.live;
        pick.app = row.app;
        pick.appId = row.appId;
        pick.appName = row.appName;
        g_roomPicker.picks.push_back(std::move(pick));
    }
    refilter();
}

static void saveRoomsOrReport() {
    if (!rooms::saveRooms(g_rooms, g_roomsPath))
        MessageBoxW(g_wnd, L"Could not write rooms.ini.", L"NanoCast", MB_ICONERROR);
}

static void saveRoomPicker() {
    if (g_roomPicker.picks.empty()) {
        trayBalloon(L"NanoCast", L"Pick at least one window or app for the room");
        return;
    }
    std::wstring name = layouts::trim(g_roomPicker.name);
    if (name.empty()) {
        trayBalloon(L"NanoCast", L"Type a name for the room first");
        return;
    }
    int editingIndex = g_roomPicker.editing.empty() ? -1 : rooms::findByName(g_rooms, g_roomPicker.editing);
    rooms::Room base = editingIndex >= 0 ? g_rooms[(size_t)editingIndex] : rooms::Room{};
    base.name = name;
    std::vector<rooms::LiveWindow> livePicked;
    for (const auto& pick : g_roomPicker.picks)
        if (!pick.isApp) livePicked.push_back(pick.live);
    rooms::Room room = base;
    if (!livePicked.empty()) {
        auto displays = rooms::connectedDisplays();
        std::map<std::wstring, int> counts;
        for (const auto& window : livePicked) {
            int display = rooms::displayForRect(window.frame, displays);
            if (display >= 0) counts[displays[(size_t)display].device]++;
        }
        rooms::Display host;
        bool haveHost = false;
        int bestCount = -1;
        for (const auto& entry : counts) {
            if (entry.second <= bestCount) continue;
            for (const auto& display : displays)
                if (display.device == entry.first) {
                    host = display;
                    haveHost = true;
                    bestCount = entry.second;
                }
        }
        if (!haveHost && roomsTargetDisplay(host)) haveHost = true;
        if (haveHost) {
            std::vector<rooms::Size> minimums;
            for (const auto& window : livePicked)
                minimums.push_back(
                    g_roomMinimums.sizeFor(rooms::windowKey(window.app, window.appId, window.appName)));
            auto learned = rooms::learnRoom(base, livePicked, {}, host, counts.size() > 1, g_windowGap,
                                            minimums, true);
            std::vector<rooms::Window> learnedWindows = learned.first.windows;
            room = learned.first;
            room.windows.clear();
            size_t next = 0;
            for (const auto& pick : g_roomPicker.picks) {
                if (!pick.isApp) {
                    if (next < learnedWindows.size()) room.windows.push_back(learnedWindows[next++]);
                } else {
                    rooms::Window w;
                    w.app = pick.app;
                    w.appId = pick.appId;
                    w.appName = pick.appName;
                    room.windows.push_back(std::move(w));
                }
            }
        } else {
            room.windows.clear();
            for (const auto& pick : g_roomPicker.picks) {
                rooms::Window w;
                w.app = pick.app;
                w.appId = pick.appId;
                w.appName = pick.appName;
                if (!pick.isApp) {
                    w.title = pick.live.title;
                    w.hwnd = pick.live.hwnd;
                }
                room.windows.push_back(std::move(w));
            }
        }
    } else {
        room.windows.clear();
        for (const auto& pick : g_roomPicker.picks) {
            rooms::Window w;
            w.app = pick.app;
            w.appId = pick.appId;
            w.appName = pick.appName;
            room.windows.push_back(std::move(w));
        }
    }
    room.name = layouts::trim(name);
    rooms::Validation validation = rooms::validateRoom(g_rooms, room, g_roomPicker.editing);
    if (validation != rooms::Validation::Ok) {
        trayBalloon(L"NanoCast", roomValidationMessage(validation));
        return;
    }
    std::wstring savedName = room.name;
    if (editingIndex >= 0) g_rooms[(size_t)editingIndex] = room;
    else g_rooms.push_back(room);
    std::stable_sort(g_rooms.begin(), g_rooms.end(),
                     [](const rooms::Room& a, const rooms::Room& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    if (!rooms::saveRooms(g_rooms, g_roomsPath)) {
        MessageBoxW(g_wnd, L"Could not write rooms.ini.", L"NanoCast", MB_ICONERROR);
        return;
    }
    clearRoomPicker();
    hide();
    int index = rooms::findByName(g_rooms, savedName);
    if (index >= 0) enterRoomAt(index);
}

static void roomPickActivate(const Row& row, bool alternate) {
    if (row.kind != Row::Kind::RoomPick || row.index < 0 || row.index >= (int)g_roomPickRows.size()) return;
    if (alternate) {
        saveRoomPicker();
        return;
    }
    toggleRoomPick((size_t)row.index);
}

static void cycleRoomLayout(int index, bool backwards) {
    if (index < 0 || index >= (int)g_rooms.size()) return;
    rooms::Display target;
    if (!roomsTargetDisplay(target)) return;
    auto live = rooms::snapshotWindows();
    auto choices = rooms::layoutChoices(g_rooms[(size_t)index], live, target, g_windowGap, g_roomMinimums.sizes,
                                        rooms::claimedHwnds(g_rooms, g_rooms[(size_t)index].name));
    auto next = rooms::nextLayout(g_rooms[(size_t)index].layoutOn(target.device), choices, backwards);
    if (!next) {
        trayBalloon(L"NanoCast", L"Only one layout fits these windows here");
        return;
    }
    g_rooms[(size_t)index].layoutsByDisplay[layouts::folded(target.device)] = *next;
    saveRoomsOrReport();
    if (IsWindowVisible(g_wnd)) InvalidateRect(g_wnd, nullptr, FALSE);
}

static void rememberRoomArrangement(int index) {
    if (index < 0 || index >= (int)g_rooms.size()) return;
    rooms::Room room = g_rooms[(size_t)index];
    auto live = rooms::snapshotWindows();
    auto assignment = rooms::matchWindows(room.windows, live, rooms::claimedHwnds(g_rooms, room.name));
    std::vector<rooms::LiveWindow> arranged;
    std::vector<rooms::Window> kept;
    for (int i = 0; i < (int)room.windows.size(); ++i) {
        int found = assignment[(size_t)i];
        if (found >= 0 && !live[(size_t)found].minimized) arranged.push_back(live[(size_t)found]);
        else kept.push_back(room.windows[(size_t)i]);
    }
    if (arranged.empty()) {
        trayBalloon(L"NanoCast", L"None of " + room.name + L"'s windows are open");
        return;
    }
    auto displays = rooms::connectedDisplays();
    std::map<std::wstring, int> counts;
    for (const auto& window : arranged) {
        int display = rooms::displayForRect(window.frame, displays);
        if (display >= 0) counts[displays[(size_t)display].device]++;
    }
    rooms::Display host;
    bool haveHost = false;
    int bestCount = -1;
    for (const auto& entry : counts) {
        if (entry.second <= bestCount) continue;
        for (const auto& display : displays)
            if (display.device == entry.first) {
                host = display;
                haveHost = true;
                bestCount = entry.second;
            }
    }
    if (!haveHost && roomsTargetDisplay(host)) haveHost = true;
    if (!haveHost) return;
    std::vector<rooms::Size> minimums;
    for (const auto& window : arranged)
        minimums.push_back(g_roomMinimums.sizeFor(rooms::windowKey(window.app, window.appId, window.appName)));
    auto learned = rooms::learnRoom(room, arranged, kept, host, counts.size() > 1, g_windowGap, minimums, false);
    rooms::Room updated = learned.first;
    rooms::Validation validation = rooms::validateRoom(g_rooms, updated, room.name);
    if (validation != rooms::Validation::Ok) {
        trayBalloon(L"NanoCast", roomValidationMessage(validation));
        return;
    }
    g_rooms[(size_t)index] = updated;
    if (!rooms::saveRooms(g_rooms, g_roomsPath)) {
        MessageBoxW(g_wnd, L"Could not write rooms.ini.", L"NanoCast", MB_ICONERROR);
        return;
    }
    trayBalloon(L"NanoCast", room.name + L" \u2014 remembered as " + rooms::kindTitle(learned.second.kind));
    if (IsWindowVisible(g_wnd)) InvalidateRect(g_wnd, nullptr, FALSE);
}

static void deleteRoomAt(int index) {
    if (index < 0 || index >= (int)g_rooms.size()) return;
    std::wstring name = g_rooms[(size_t)index].name;
    std::wstring question = L"Delete \"" + name + L"\"?\n\nIts windows stay open. Its shortcut goes with it.";
    if (MessageBoxW(g_wnd, question.c_str(), L"NanoCast", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    if (_wcsicmp(g_currentRoom.c_str(), name.c_str()) == 0) g_currentRoom.clear();
    g_rooms.erase(g_rooms.begin() + index);
    saveRoomsOrReport();
    if (IsWindowVisible(g_wnd)) refilter();
}

static void enterRoomAt(int index) {
    if (index < 0 || index >= (int)g_rooms.size()) return;
    if (IsWindowVisible(g_wnd)) hide();
    rooms::Room room = g_rooms[(size_t)index];
    rooms::EnterContext ctx;
    ctx.gap = g_windowGap;
    if (!roomsTargetDisplay(ctx.target)) return;
    ctx.ledger = &g_roomLedger;
    ctx.ledgerPath = g_roomLedgerPath;
    ctx.minimums = &g_roomMinimums;
    ctx.minimumsPath = g_roomMinimumsPath;
    ctx.claimed = rooms::claimedHwnds(g_rooms, room.name);
    rooms::Outcome outcome = rooms::enter(room, ctx);
    if (outcome.placed == 0) {
        std::wstring text = L"Couldn't Enter \"" + room.name +
                            L"\"\n\nNone of its windows are open. Open them, then choose them again.";
        MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_ICONERROR | MB_OK);
        return;
    }
    g_currentRoom = room.name;
    int found = rooms::findByName(g_rooms, room.name);
    if (found >= 0) {
        g_rooms[(size_t)found].lastEntered = (long long)time(nullptr);
        if (!rooms::saveRooms(g_rooms, g_roomsPath)) trayBalloon(L"NanoCast", L"Could not write rooms.ini.");
    }
    if (!outcome.missing.empty()) {
        std::wstring missing;
        for (const auto& name : outcome.missing) {
            if (!missing.empty()) missing += L", ";
            missing += name;
        }
        trayBalloon(L"NanoCast", room.name + L" \u2014 " + missing + L" not open");
    }
}

static void enterPreviousRoom() {
    int index = rooms::previous(g_rooms, g_currentRoom);
    if (index < 0) {
        trayBalloon(L"NanoCast", L"No room to go back to");
        return;
    }
    enterRoomAt(index);
}

static void tidyCurrentRoom() {
    int index = g_currentRoom.empty() ? -1 : rooms::findByName(g_rooms, g_currentRoom);
    if (index < 0) {
        trayBalloon(L"NanoCast", L"Enter a room first");
        return;
    }
    enterRoomAt(index);
}

static void notesCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    g_noteRows = notes::searchCached(g_notesDir, g_noteCache, trimmed);
    for (int i = 0; i < (int)g_noteRows.size(); ++i) out.push_back({Row::Kind::Note, i});
}

static void notesDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Note || row.index < 0 || row.index >= (int)g_noteRows.size()) return;
    view.title = g_noteRows[row.index].displayTitle();
    view.detail = L"Note";
}

static void notesActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Note || row.index < 0 || row.index >= (int)g_noteRows.size()) return;
    std::wstring id = g_noteRows[row.index].id;
    hide();
    notesui::openNote(id);
}

constexpr int kDictionarySuggestion = -1, kDictionaryHint = -2;

static void dictionaryCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (!g_dictionary.isOpen()) {
        g_dictionaryWord.clear();
        out.push_back({Row::Kind::Dictionary, kDictionaryHint, L"Dictionary data missing: dictionary.bin is not next to nanocast.exe"});
        return;
    }
    const auto& dict = g_dictionary.dict();
    if (trimmed.empty()) {
        g_dictionaryWord.clear();
        out.push_back({Row::Kind::Dictionary, kDictionaryHint, L"Type a word to define"});
        return;
    }
    uint32_t entry = 0;
    if (dict.resolve(trimmed, entry)) {
        std::string_view key;
        if (dict.key(entry, key)) g_dictionaryWord = dictionary::utf8ToWide(key);
        g_dictionaryEntry = entry;
        for (uint32_t i = 0; i < dict.senseCount(entry); ++i) out.push_back({Row::Kind::Dictionary, (int)i});
        return;
    }
    g_dictionaryWord.clear();
    auto suggestions = dict.suggest(trimmed, 50);
    for (uint32_t e : suggestions) {
        std::string_view key;
        if (dict.key(e, key)) out.push_back({Row::Kind::Dictionary, kDictionarySuggestion, dictionary::utf8ToWide(key)});
    }
    if (!suggestions.empty()) return;
    out.push_back({Row::Kind::Dictionary, kDictionaryHint, L"No definition found for \"" + trimmed + L"\""});
}

static void dictionaryDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.sub.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Dictionary) return;
    if (row.index == kDictionaryHint) {
        view.title = row.argument;
        return;
    }
    if (row.index == kDictionarySuggestion) {
        view.title = row.argument;
        view.detail = L"Word";
        return;
    }
    dictionary::Sense sense;
    if (row.index < 0 || g_dictionaryWord.empty() || !g_dictionary.isOpen() ||
        !g_dictionary.dict().senseAt(g_dictionaryEntry, (uint32_t)row.index, sense))
        return;
    view.title = dictionary::utf8ToWide(sense.definition);
    view.detail = dictionary::posName(sense.pos);
    view.sub = dictionary::formatExtras(sense);
}

static void dictionaryActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Dictionary) return;
    if (row.index == kDictionarySuggestion) {
        g_switchingScreen = true;
        SetWindowTextW(g_edit, row.argument.c_str());
        SendMessageW(g_edit, EM_SETSEL, (WPARAM)row.argument.size(), (LPARAM)row.argument.size());
        g_switchingScreen = false;
        refilter();
        SetFocus(g_edit);
        return;
    }
    dictionary::Sense sense;
    if (row.index < 0 || g_dictionaryWord.empty() || !g_dictionary.isOpen() ||
        !g_dictionary.dict().senseAt(g_dictionaryEntry, (uint32_t)row.index, sense))
        return;
    copyText(dictionary::utf8ToWide(sense.definition));
    hide();
}

static void extensionCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    g_ext.update(trimmed);
    std::wstring status = g_ext.status();
    if (!status.empty()) {
        out.push_back({Row::Kind::Extension, -1, status});
        return;
    }
    for (int i : g_ext.display) out.push_back({Row::Kind::Extension, i});
}

static void extensionDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.sub.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    view.runs = nullptr;
    view.mdStyle = extensions::MarkdownLine::Style::Paragraph;
    if (row.kind != Row::Kind::Extension) return;
    if (row.index < 0) {
        view.title = row.argument;
        return;
    }
    if (row.index >= (int)g_ext.view.rows.size()) return;
    const extensions::RowItem& item = g_ext.view.rows[(size_t)row.index];
    view.title = item.title;
    view.sub = item.subtitle;
    view.detail = item.detail;
    if (!item.iconPath.empty()) {
        if (g_ext.view.kind == extensions::RenderView::Kind::Grid) {
            SIZE content = gridContentSize();
            view.icon = extensionIconFor(item.iconPath, content.cx, content.cy, gridFit() == gridtile::Fit::Fill, false);
        } else {
            view.icon = extensionIconFor(item.iconPath, S(kIcon), S(kIcon), false, true);
        }
    } else if (!item.iconText.empty()) {
        view.lead = item.iconText.c_str();
    }
    if (!item.runs.empty()) {
        view.runs = &item.runs;
        view.mdStyle = item.mdStyle;
    }
}

static std::wstring editText(HWND edit) {
    int length = GetWindowTextLengthW(edit);
    if (length <= 0) return L"";
    std::wstring text((size_t)length + 1, L'\0');
    int copied = GetWindowTextW(edit, text.data(), length + 1);
    text.resize((size_t)(copied > 0 ? copied : 0));
    return text;
}

static void stopFormEdit() {
    if (g_formField < 0 && !g_editArea) return;
    g_formField = -1;
    bool hadArea = g_editArea != nullptr;
    g_switchingScreen = true;
    SetWindowTextW(g_edit, L"");
    if (hadArea) {
        SetWindowTextW(g_editArea, L"");
        DestroyWindow(g_editArea);
        g_editArea = nullptr;
        ShowWindow(g_edit, SW_SHOW);
    }
    g_switchingScreen = false;
    if (hadArea) {
        positionEdit();
        layout();
        SetFocus(g_edit);
    }
}

static void beginFormEdit(int fieldIndex) {
    if (fieldIndex < 0 || fieldIndex >= (int)g_ext.view.fields.size()) return;
    stopFormEdit();
    g_formField = fieldIndex;
    const extensions::FormField& field = g_ext.view.fields[(size_t)fieldIndex];
    const std::wstring& value = field.value;
    HWND edit = g_edit;
    if (field.type == L"textarea") {
        if (!g_editArea) {
            g_editArea = CreateWindowExW(0, L"EDIT", L"",
                                         WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, 0, 0, 0,
                                         0, g_wnd, (HMENU)20, GetModuleHandleW(nullptr), nullptr);
            if (g_editArea) {
                SendMessageW(g_editArea, WM_SETFONT, (WPARAM)g_barFont, FALSE);
                SendMessageW(g_editArea, EM_LIMITTEXT, 32767, 0);
                SetWindowSubclass(g_editArea, editProc, 0, 0);
                ShowWindow(g_edit, SW_HIDE);
            }
        }
        if (g_editArea) edit = g_editArea;
    }
    g_switchingScreen = true;
    SetWindowTextW(edit, value.c_str());
    g_switchingScreen = false;
    LRESULT length = GetWindowTextLengthW(edit);
    SendMessageW(edit, EM_SETSEL, (WPARAM)length, (LPARAM)length);
    if (edit == g_editArea) {
        positionEdit();
        layout();
    }
    SetFocus(edit);
}

// Where the actions popover's bottom-right corner sits: just inside the palette, above the footer.
static POINT actionsAnchor() {
    RECT rc;
    GetClientRect(g_wnd, &rc);
    POINT at{rc.right - S(8), rc.bottom - S(kFooter) - S(8)};
    ClientToScreen(g_wnd, &at);
    return at;
}

static void extensionActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Extension || row.index < 0 || row.index >= (int)g_ext.view.rows.size()) return;
    const extensions::RowItem& item = g_ext.view.rows[(size_t)row.index];
    if (item.header) return;
    if (!item.linkUrl.empty()) {
        ShellExecuteW(nullptr, L"open", item.linkUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (g_ext.view.kind == extensions::RenderView::Kind::Form && item.formField >= 0 &&
        item.formField < (int)g_ext.view.fields.size()) {
        const extensions::FormField& field = g_ext.view.fields[(size_t)item.formField];
        if (field.type == L"checkbox") {
            if (!field.handler.empty())
                g_ext.host.send(extensions::requestAction(field.handler, field.value == L"true" ? "[false]" : "[true]"));
            return;
        }
        if (field.type == L"dropdown") {
            if (field.options.empty() || field.handler.empty()) return;
            const extensions::FormField dropdown = field;  // the extension may re-render while the menu is open
            std::vector<actionmenu::Entry> choices;
            for (const auto& option : dropdown.options)  // a check marks the current value
                choices.push_back({option.value == dropdown.value ? L'' : L' ', option.title.c_str(), nullptr, 0});
            int chosen = actionmenu::show(g_wnd, actionsAnchor(), dropdown.title.c_str(), choices);
            if (chosen >= 0) {
                std::string arg = "[" + extensions::jsonQuote(raycastimport::toUtf8(dropdown.options[(size_t)chosen].value)) + "]";
                g_ext.host.send(extensions::requestAction(dropdown.handler, arg));
            }
            return;
        }
        beginFormEdit(item.formField);
        return;
    }
    const extensions::Action* action = extensions::primaryAction(item.actions);
    if (!action || action->handler.empty()) return;
    g_ext.host.send(extensions::requestAction(action->handler));
}

constexpr int kMcpHint = -1;

static bool mcpContains(const std::wstring& haystack, const std::wstring& needle) {
    if (needle.empty()) return true;
    size_t n = needle.size();
    if (haystack.size() < n) return false;
    for (size_t i = 0; i + n <= haystack.size(); ++i) {
        size_t k = 0;
        while (k < n && towlower(haystack[i + k]) == towlower(needle[k])) ++k;
        if (k == n) return true;
    }
    return false;
}

static void clearMcp() {
    g_mcpGeneration.fetch_add(1);
    g_mcpClient.reset();
    std::vector<mcp::Tool>().swap(g_mcpTools);
    std::vector<mcp::Server>().swap(g_mcpServers);
    g_mcpSelected = -1;
    g_mcpConnecting = false;
    g_mcpToolsView = false;
    std::wstring().swap(g_mcpError);
}

static void mcpCompute(const std::wstring& trimmed, const match::SearchText&, std::vector<Row>& out) {
    if (g_mcpServers.empty()) {
        out.push_back({Row::Kind::Mcp, kMcpHint, L"No MCP servers in %APPDATA%\\NanoCast\\mcp.json"});
        return;
    }
    if (g_mcpToolsView) {
        for (int i = 0; i < (int)g_mcpTools.size(); ++i) {
            std::wstring name = mcp::toWide(g_mcpTools[i].name);
            std::wstring description = mcp::toWide(g_mcpTools[i].description);
            if (mcpContains(name, trimmed) || mcpContains(description, trimmed))
                out.push_back({Row::Kind::Mcp, i});
        }
        if (out.empty()) out.push_back({Row::Kind::Mcp, kMcpHint, trimmed.empty() ? L"No tools" : L"No matching tools"});
        return;
    }
    for (int i = 0; i < (int)g_mcpServers.size(); ++i) {
        std::wstring name = mcp::toWide(g_mcpServers[i].name);
        std::wstring summary = mcp::toWide(g_mcpServers[i].summary());
        if (mcpContains(name, trimmed) || mcpContains(summary, trimmed)) out.push_back({Row::Kind::Mcp, i});
    }
    if (out.empty()) out.push_back({Row::Kind::Mcp, kMcpHint, L"No matching servers"});
}

static void mcpDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.sub.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Mcp) return;
    if (row.index < 0) {
        view.title = row.argument;
        return;
    }
    if (g_mcpToolsView) {
        if (row.index >= (int)g_mcpTools.size()) return;
        const mcp::Tool& tool = g_mcpTools[row.index];
        view.title = mcp::toWide(tool.name);
        view.sub = mcp::toWide(tool.description);
        return;
    }
    if (row.index >= (int)g_mcpServers.size()) return;
    const mcp::Server& server = g_mcpServers[row.index];
    view.title = mcp::toWide(server.name);
    view.sub = mcp::toWide(server.summary());
    if (!server.enabled) {
        view.detail = L"Disabled";
    } else if (row.index == g_mcpSelected) {
        if (g_mcpConnecting) view.detail = L"Connecting\u2026";
        else if (g_mcpClient) view.detail = std::to_wstring(g_mcpTools.size()) + L" tools";
        else if (!g_mcpError.empty()) view.detail = L"Failed: " + g_mcpError;
        else view.detail = L"Stopped";
    } else {
        view.detail = L"Stopped";
    }
}

static void mcpActivate(const Row& row, bool) {
    if (row.kind != Row::Kind::Mcp || row.index < 0 || g_mcpToolsView || g_mcpConnecting) return;
    if (row.index >= (int)g_mcpServers.size() || !g_mcpServers[row.index].enabled) return;
    int index = row.index;
    mcp::Server server = g_mcpServers[index];
    g_mcpSelected = index;
    g_mcpConnecting = true;
    std::wstring().swap(g_mcpError);
    uint64_t generation = g_mcpGeneration.fetch_add(1) + 1;
    std::thread([server = std::move(server), generation] {
        auto* done = new McpConnectDone;
        done->generation = generation;
        auto client = std::make_unique<mcp::Client>(server);
        if (client->connect(done->error)) {
            done->tools = client->listTools(done->error);
            if (done->error.empty()) done->client = std::move(client);
        }
        if (g_mcpGeneration.load() != generation || !PostMessageW(g_wnd, WM_MCP_DONE, 0, (LPARAM)done)) delete done;
    }).detach();
    refilter();
}

static void selectRow(int row) {
    g_sel = row;
    if (g_gridActive) {
        int visual = row >= 0 && row < (int)g_gridLayout.rowOf.size() ? g_gridLayout.rowOf[(size_t)row] : -1;
        if (visual >= 0)
            g_scroll = listview::reveal(g_scroll, visual, (int)g_gridLayout.rows.size(), kGridPage);
    } else {
        g_scroll = listview::reveal(g_scroll, g_sel, (int)g_rows.size(), kMaxRows);
    }
    layout();
}

static void moveGrid(int dx, int dy) {
    if (!g_gridActive || g_rows.empty()) return;
    int next = gridview::move(g_gridLayout, g_sel, dx, dy);
    if (next != g_sel) selectRow(next);
}

static void moveSelection(int delta) {
    if (g_gridActive) {
        moveGrid(0, delta > 0 ? 1 : -1);
        return;
    }
    int n = (int)g_rows.size();
    if (!n) return;
    selectRow(selection::move(g_sel, delta, n));
}

static void movePage(int delta) {
    if (g_gridActive) {
        moveGrid(0, delta > 0 ? kGridPage : -kGridPage);
        return;
    }
    int n = (int)g_rows.size();
    if (!n) return;
    if (g_sel < 0 || g_sel >= n) {
        selectRow(delta < 0 ? n - 1 : 0);
        return;
    }
    selectRow(listview::pageMove(g_sel, delta, n));
}

static void scrollList(int delta) {
    if (g_gridActive)
        g_scroll = listview::scrollBy(g_scroll, delta, (int)g_gridLayout.rows.size(), kGridPage);
    else
        g_scroll = listview::scrollBy(g_scroll, delta, (int)g_rows.size(), kMaxRows);
    g_hover = -1;  // another row slides under the pointer; the next mouse move finds it
    layout();
}

static void goBack() {  // back out of a pushed screen, unless its own hotkey opened it or it is the root
    if (!g_screens.empty() && g_screens.back() == &kExtensionScreen && g_ext.view.canGoBack) {
        g_ext.host.send(extensions::requestBack());
        return;
    }
    if (g_direct || g_screens.size() <= 1) {
        hide();
        return;
    }
    g_screens.pop_back();
    enterScreen(g_screens.back());
}

// Fills the Ctrl+K target for a row; shared by the live popover and the offscreen action-popover shot.
static bool buildActionsTarget(int rowIndex, actions::Target& target, std::wstring& title, std::wstring& noteText,
                               std::wstring& dictionaryDefinition, std::wstring& toolName) {
    if (rowIndex < 0 || rowIndex >= (int)g_rows.size() || g_screens.empty() || !g_screens.back()) return false;
    const Row& row = g_rows[(size_t)rowIndex];
    RowView view;
    g_screens.back()->describe(row, view);
    title = view.title;
    target.row = rowIndex;
    target.title = title.c_str();
    switch (row.kind) {
    case Row::Kind::App:
        target.kind = actions::Kind::App;
        target.appName = &g_apps[row.index].name;
        target.appId = &g_apps[row.index].id;
        break;
    case Row::Kind::Answer:
        target.kind = weather::matches(g_query) ? actions::Kind::PlainAnswer : actions::Kind::Answer;
        target.answerCopy = &g_answer->copy;
        target.answerGrouped = &g_answer->display;
        break;
    case Row::Kind::Command: target.kind = actions::Kind::ClipboardCommand; break;
    case Row::Kind::ExtensionCommand: target.kind = actions::Kind::ClipboardCommand; break;
    case Row::Kind::Quicklink: target.kind = actions::Kind::ClipboardCommand; break;  // Open only
    case Row::Kind::File:
        target.kind = actions::Kind::File;
        target.filePath = &g_files[row.index].path;
        break;
    case Row::Kind::Custom: target.kind = actions::Kind::ClipboardCommand; break;
    case Row::Kind::WindowSize: target.kind = actions::Kind::ClipboardCommand; break;
    case Row::Kind::Window: target.kind = actions::Kind::Window; break;
    case Row::Kind::Emoji: target.kind = actions::Kind::Emoji; break;
    case Row::Kind::Layout:
        if (row.index < 0 || row.index >= (int)g_layouts.size()) return false;
        target.kind = actions::Kind::Layout;
        break;
    case Row::Kind::Room:
        if (row.index < 0 || row.index >= (int)g_rooms.size()) return false;
        target.kind = actions::Kind::Room;
        break;
    case Row::Kind::RoomPick: return false;
    case Row::Kind::Snippet: return false;
    case Row::Kind::Menu: return false;
    case Row::Kind::Extension: return false;
    case Row::Kind::QuickAI: return false;
    case Row::Kind::Sync: return false;
    case Row::Kind::ScriptOutput: return false;
    case Row::Kind::Calendar: {
        if (row.index < 0 || row.index >= (int)g_calendarRows.size()) return false;
        const CalendarDisplayRow& display = g_calendarRows[row.index];
        if (display.header || display.event < 0 || display.event >= (int)g_calendarEvents.size()) return false;
        const calendar::Event& event = g_calendarEvents[display.event];
        if (!event.link) return false;
        target.kind = actions::Kind::Calendar;
        target.calendarLink = &event.link->url;
        break;
    }
    case Row::Kind::Note:
        target.kind = actions::Kind::Note;
        if (row.index >= 0 && row.index < (int)g_noteRows.size()) {
            if (auto text = notes::readNote(g_notesDir, g_noteRows[row.index].id)) noteText = std::move(*text);
        }
        target.noteText = &noteText;
        break;
    case Row::Kind::Dictionary: {
        dictionary::Sense sense;
        if (row.index < 0 || g_dictionaryWord.empty() || !g_dictionary.isOpen() ||
            !g_dictionary.dict().senseAt(g_dictionaryEntry, (uint32_t)row.index, sense))
            return false;
        dictionaryDefinition = dictionary::utf8ToWide(sense.definition);
        target.kind = actions::Kind::Dictionary;
        target.word = &g_dictionaryWord;
        target.definition = &dictionaryDefinition;
        break;
    }
    case Row::Kind::Mcp: {
        if (!g_mcpToolsView || row.index < 0 || row.index >= (int)g_mcpTools.size()) return false;
        toolName = mcp::toWide(g_mcpTools[row.index].name);
        target.kind = actions::Kind::McpTool;
        target.toolName = &toolName;
        break;
    }
    case Row::Kind::Clip:
        target.kind = actions::Kind::Clip;
        target.pinned = g_clips.entries[row.index].isPinned();
        break;
    }
    return true;
}

// The same entries actions::show would place in its popover, without creating or showing its window.
static bool buildShotActionEntries(int rowIndex, std::wstring& title, std::vector<actionmenu::Entry>& entries) {
    actions::Target target;
    std::wstring noteText, dictionaryDefinition, toolName;
    if (!buildActionsTarget(rowIndex, target, title, noteText, dictionaryDefinition, toolName)) return false;
    // Headless render skips the shell context-menu verb probe: without a visible foreground shell it can block
    // indefinitely, and the base action list is the same for Store apps and apps with no extra verbs.
    actions::ShellVerbs verbs;
    auto items = actions::itemsFor(target.kind, verbs.runAs, verbs.location, target.pinned,
                                   target.calendarLink != nullptr);
    if (items.empty()) return false;
    for (const actions::Item& item : items)
        entries.push_back({actions::glyph(item.id), item.label, actions::keys(item.id), actions::group(item.id)});
    return true;
}

// Ctrl+K: the selected row's secondary actions, in a popover above the footer's right end.
static void openActions() {
    if (g_sel < 0 || g_sel >= (int)g_rows.size()) return;
    const Row& row = g_rows[g_sel];
    POINT at = actionsAnchor();
    if (row.kind == Row::Kind::Extension) {
        RowView view;
        g_screens.back()->describe(row, view);
        if (row.index < 0 || row.index >= (int)g_ext.view.rows.size()) return;
        const extensions::RowItem& item = g_ext.view.rows[(size_t)row.index];
        if (item.header || item.actions.empty()) return;
        auto actions = item.actions;  // the extension may replace its rows while the menu is open
        int chosen = extensions::showActionMenu(g_wnd, at, view.title.c_str(), actions);
        if (chosen >= 0 && !actions[(size_t)chosen].handler.empty())
            g_ext.host.send(extensions::requestAction(actions[(size_t)chosen].handler));
        if (IsWindowVisible(g_wnd)) SetFocus(g_edit);
        return;
    }
    actions::Target target;
    std::wstring title, noteText, dictionaryDefinition, toolName;
    if (!buildActionsTarget(g_sel, target, title, noteText, dictionaryDefinition, toolName)) return;
    actions::show(g_wnd, at, target, {
        nullptr,
        [](void*, int i, bool alternate) { g_screens.back()->activate(g_rows[i], alternate); },
        [](void*, const std::wstring& text) { copyText(text); },
        [](void*, int i) {
            g_clips.remove(g_rows[i].index);
            g_clipsDirty = true;
            saveClips();  // a deletion is for privacy, so it reaches the disk at once
            refilter();
        },
        [](void*, int i, actions::Id id) {
            if (i < 0 || i >= (int)g_rows.size() || g_rows[i].kind != Row::Kind::Window) return;
            HWND target = g_windows[g_rows[i].index].hwnd;
            if (!IsWindow(target)) return;
            if (id == actions::Id::CloseWindow) PostMessageW(target, WM_CLOSE, 0, 0);
            if (id == actions::Id::MinimizeWindow) ShowWindow(target, SW_MINIMIZE);
            hide();
        },
        [](void*, int i) {
            g_clips.togglePin(g_rows[i].index, now());
            g_clipsDirty = true;
            saveClips();
            refilter();
        },
        [](void*, int i) {
            if (i < 0 || i >= (int)g_rows.size() || g_rows[i].kind != Row::Kind::Layout) return;
            int index = g_rows[i].index;
            if (index < 0 || index >= (int)g_layouts.size()) return;
            g_layouts.erase(g_layouts.begin() + index);
            if (!layouts::save(g_layouts, g_layoutsPath))
                MessageBoxW(g_wnd, L"Could not write layouts.ini.", L"NanoCast", MB_ICONERROR);
            refilter();
        },
        [](void*, int i, actions::Id id) {
            if (i < 0 || i >= (int)g_rows.size() || g_rows[i].kind != Row::Kind::Room) return;
            int index = g_rows[i].index;
            if (id == actions::Id::EnterRoom) {
                if (index >= 0) enterRoomAt(index);
                return;
            }
            if (index < 0 || index >= (int)g_rooms.size()) return;
            if (id == actions::Id::NextLayout) cycleRoomLayout(index, false);
            else if (id == actions::Id::RememberArrangement) rememberRoomArrangement(index);
            else if (id == actions::Id::ChooseWindows)
                openRoomPicker(g_rooms[(size_t)index].name, g_rooms[(size_t)index].name);
            else if (id == actions::Id::DeleteRoom) deleteRoomAt(index);
        },
        [](void*, int i) {
            if (i < 0 || i >= (int)g_rows.size() || g_rows[i].kind != Row::Kind::Note) return;
            if (g_rows[i].index < 0 || g_rows[i].index >= (int)g_noteRows.size()) return;
            std::wstring id = g_noteRows[g_rows[i].index].id;
            std::wstring title = g_noteRows[g_rows[i].index].displayTitle();
            std::wstring question = L"Move \"" + title + L"\" to the Recycle Bin?";
            if (MessageBoxW(g_wnd, question.c_str(), L"NanoCast", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
            if (notes::trashNote(g_notesDir, id)) {
                g_noteCache.clear();
                refilter();
            }
        },
        [](void*) { hide(); },
    });
    if (IsWindowVisible(g_wnd)) SetFocus(g_edit);
}

static void actionsMenu() {
    g_actionsOpen = true;  // the footer's Actions button reads as pressed while its menu is up
    InvalidateRect(g_wnd, nullptr, FALSE);
    openActions();
    g_actionsOpen = false;
    InvalidateRect(g_wnd, nullptr, FALSE);
}

// The uninstallKey on an app row: asks, then runs the app's uninstaller (the same path as Ctrl+K > Uninstall).
static bool uninstallSelectedApp(HWND edit) {
    UINT mods = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) |
                (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) |
                (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0 ? MOD_WIN : 0);
    if (mods != g_uninstallKey.mods) return false;
    if (g_sel < 0 || g_sel >= (int)g_rows.size() || g_rows[g_sel].kind != Row::Kind::App) return false;
    if (!mods) {  // a bare key such as Delete still edits the query unless the caret is at its end
        DWORD start = 0, end = 0;
        SendMessageW(edit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
        if (start != end || end != (DWORD)GetWindowTextLengthW(edit)) return false;
    }
    App app = g_apps[g_rows[g_sel].index];  // a copy: re-indexing may replace g_apps while the prompt is open
    actions::uninstallApp(g_wnd, app.name, app.id);
    hide();
    return true;
}

static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && g_formField >= 0) {
        if (w == VK_RETURN) {
            bool textarea = h == g_editArea;
            if (!textarea || GetKeyState(VK_CONTROL) < 0) {
                stopFormEdit();
                const extensions::Action* action = extensions::primaryAction(g_ext.view.formActions);
                if (action && !action->handler.empty()) g_ext.host.send(extensions::requestAction(action->handler));
                return 0;
            }
            return DefSubclassProc(h, m, w, l);
        }
        if (w == VK_ESCAPE) {
            stopFormEdit();
            return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
    if ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && g_uninstallKey.vk && w == g_uninstallKey.vk && uninstallSelectedApp(h))
        return 0;  // SYSKEYDOWN carries Alt combinations
    if (m == WM_KEYDOWN) {
        if (w == VK_TAB && quickAIHint()) {  // the same question the "Ask Quick AI" row would ask
            if (!g_rows.empty() && g_rows.back().kind == Row::Kind::QuickAI) startQuickAI(g_rows.back().argument);
            else pushScreen(&kQuickAIScreen);
            return 0;
        }
        if (!g_screens.empty() && (g_screens.back() == &kRoomsScreen || g_screens.back() == &kRoomPickerScreen) &&
            w == VK_TAB) {
            if (g_screens.back() == &kRoomsScreen && g_sel >= 0 && g_sel < (int)g_rows.size() &&
                g_rows[(size_t)g_sel].kind == Row::Kind::Room && g_rows[(size_t)g_sel].index >= 0)
                cycleRoomLayout(g_rows[(size_t)g_sel].index, GetKeyState(VK_SHIFT) < 0);
            return 0;
        }
        if (GetKeyState(VK_CONTROL) < 0 && !g_screens.empty() && g_screens.back() == &kClipboardScreen &&
            ((w >= '1' && w <= '9') || w == '0')) {
            int slot = w == '0' ? 9 : (int)(w - '1');
            if (int index = clip::nthPinned(g_clips, (size_t)slot); index >= 0) {
                useClip(index, false);
                return 0;
            }
        }
        if (g_gridActive && g_formField < 0) {
            if (w == VK_LEFT) return moveGrid(-1, 0), 0;
            if (w == VK_RIGHT) return moveGrid(1, 0), 0;
            if (w == VK_UP) return moveGrid(0, -1), 0;
            if (w == VK_DOWN) return moveGrid(0, 1), 0;
            if (w == VK_NEXT) return moveGrid(0, kGridPage), 0;
            if (w == VK_PRIOR) return moveGrid(0, -kGridPage), 0;
        }
        switch (w) {
        case VK_DOWN: moveSelection(1); return 0;
        case VK_UP: moveSelection(-1); return 0;
        case VK_NEXT: movePage(kMaxRows); return 0;
        case VK_PRIOR: movePage(-kMaxRows); return 0;
        case VK_RETURN:
            if (g_sel >= 0 && g_sel < (int)g_rows.size())
                g_screens.back()->activate(g_rows[g_sel], GetKeyState(VK_CONTROL) < 0);
            return 0;
        case VK_ESCAPE: goBack(); return 0;
        case 'K':
            if (GetKeyState(VK_CONTROL) < 0) return actionsMenu(), 0;
            break;
        }
    }
    if (m == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        if (delta) scrollList(delta > 0 ? -kScrollRows : kScrollRows);
        return 0;
    }
    if (m == WM_CHAR) {
        if (w == VK_RETURN) {
            if (h == g_editArea) {
                if (GetKeyState(VK_CONTROL) < 0) return 0;
                return DefSubclassProc(h, m, w, l);
            }
            return 0;  // no beep in the single-line search box
        }
        if (w == VK_ESCAPE) return 0;
    }
    if (m == WM_CHAR && w == VK_TAB && !g_screens.empty() &&
        (g_screens.back() == &kRoomsScreen || g_screens.back() == &kRoomPickerScreen ||
         g_screens.back() == &kQuickAIScreen || g_screens.back() == &kAppsScreen))
        return 0;
    if (m == WM_CHAR && w == 0x7F) {  // Ctrl+Backspace: the plain EDIT control inserts a box instead
        DWORD caret;
        SendMessageW(h, EM_GETSEL, 0, (LPARAM)&caret);
        wchar_t buf[256];
        GetWindowTextW(h, buf, 256);
        DWORD start = caret;
        while (start && buf[start - 1] == L' ') --start;
        while (start && buf[start - 1] != L' ') --start;
        SendMessageW(h, EM_SETSEL, start, caret);
        SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L"");
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

struct Glyph {
    wchar_t code;
    COLORREF tint;
};

// Icon-font glyphs for built-in commands, tinted by area: system blue, power red, windows green, AI purple.
static Glyph commandGlyph(const std::wstring& id) {
    using namespace theme;
    static const wchar_t kSparkle = lstrcmpW(iconFace(), L"Segoe Fluent Icons") == 0 ? 0xF4A5 : 0xE945;  // MDL2 has no sparkle
    static const struct {
        const wchar_t* id;
        Glyph glyph;
    } kTable[] = {
        {L"clipboard", {0xE77F, kOrange}}, {L"lock-screen", {0xE72E, kBlue}}, {L"sleep", {0xE708, kBlue}},
        {L"hibernate", {0xE708, kBlue}}, {L"shut-down", {0xE7E8, kRed}}, {L"restart", {0xE777, kRed}},
        {L"sign-out", {0xE8D4, kRed}}, {L"empty-recycle-bin", {0xE74D, kRed}}, {L"show-desktop", {0xEC4E, kBlue}},
        {L"toggle-mute", {0xE74F, kBlue}}, {L"volume-up", {0xE995, kBlue}}, {L"volume-down", {0xE993, kBlue}},
        {L"toggle-dark-mode", {0xE793, kBlue}}, {L"open-windows-settings", {0xE713, kBlue}},
        {L"turn-off-display", {0xE7F4, kBlue}}, {L"window-left-half", {0xE90C, kGreen}},
        {L"window-right-half", {0xE90D, kGreen}}, {L"window-top-half", {0xE737, kGreen}},
        {L"window-bottom-half", {0xE90E, kGreen}}, {L"window-top-left-quarter", {0xE8A9, kGreen}},
        {L"window-top-right-quarter", {0xE8A9, kGreen}}, {L"window-bottom-left-quarter", {0xE8A9, kGreen}},
        {L"window-bottom-right-quarter", {0xE8A9, kGreen}}, {L"window-first-third", {0xE80A, kGreen}},
        {L"window-center-third", {0xE80A, kGreen}}, {L"window-last-third", {0xE80A, kGreen}},
        {L"window-maximize", {0xE740, kGreen}}, {L"window-almost-maximize", {0xE922, kGreen}},
        {L"window-center", {0xE73F, kGreen}}, {L"window-reasonable-size", {0xE923, kGreen}},
        {L"window-next-display", {0xE7F4, kGreen}}, {L"window-previous-display", {0xE7F4, kGreen}},
        {L"window-restore", {0xE777, kGreen}}, {L"save-window-layout", {0xE78C, kGreen}},
        {L"restore-layout", {0xE8A1, kGreen}}, {L"switch-room", {0xE7C4, kGreen}},
        {L"create-room", {0xE710, kGreen}}, {L"previous-room", {0xE72B, kGreen}},
        {L"tidy-current-room", {0xE8A1, kGreen}}, {L"window", {0xE7C4, kGreen}}, {L"emoji", {0xE76E, kPink}},
        {L"files", {0xE8B7, kTeal}}, {L"menu-search", {0xE700, kBlue}}, {L"snippets", {0xE943, kOrange}},
        {L"check-updates", {0xE896, kBlue}}, {L"raycast-import", {0xE8B5, kBlue}}, {L"calendar", {0xE787, kRed}},
        {L"join-next-meeting", {0xE714, kRed}}, {L"notes", {0xE70B, kYellow}}, {L"new-note", {0xE70F, kYellow}},
        {L"search-notes", {0xE70B, kYellow}}, {L"edit-aliases", {0xE8EC, kGrey}}, {L"edit-quicklinks", {0xE71B, kGrey}},
        {L"settings", {0xE713, kGrey}}, {L"quick-ai", {kSparkle, kPurple}}, {L"ai-chat", {0xE8BD, kPurple}},
        {L"set-ai-api-key", {0xE8D7, kPurple}}, {L"define-word", {0xE82D, kTeal}}, {L"mcp", {0xE968, kTeal}},
        {L"dictation", {0xE720, kPink}}, {L"export-backup", {0xE898, kGrey}}, {L"restore-backup", {0xE896, kGrey}},
        {L"fix-grammar", {0xE8FB, kPurple}}, {L"rewrite", {0xE70F, kPurple}}, {L"translate", {0xE8C1, kPurple}},
        {L"summarize", {0xE8E4, kPurple}}, {L"uppercase", {0xE8D2, kOrange}}, {L"lowercase", {0xE8D2, kOrange}},
        {L"title-case", {0xE8D2, kOrange}}, {L"sentence-case", {0xE8D2, kOrange}}, {L"camera", {0xE722, kPink}},
        {L"set-sync-folder", {0xE8B7, kTeal}}, {L"sync-now", {0xE895, kTeal}}, {L"sync-status", {0xE895, kTeal}},
    };
    std::wstring_view key(id);
    if (key.starts_with(L"nanocast:")) key.remove_prefix(9);
    for (const auto& entry : kTable)
        if (key == entry.id) return entry.glyph;
    return {0xE756, kGrey};
}

// The glyph for a row with no bitmap icon; content rows stay neutral so commands stand out.
static Glyph rowGlyph(const Row& row) {
    using namespace theme;
    switch (row.kind) {
    case Row::Kind::App: return {0xE71D, kGrey};  // shown only until the shell icon arrives
    case Row::Kind::Command: return commandGlyph(kCommands[row.index].id);
    case Row::Kind::Custom: return {0xE756, kGrey};
    case Row::Kind::ExtensionCommand: return {0xEA86, kBlue};
    case Row::Kind::Answer: return {0xE8EF, kOrange};
    case Row::Kind::Quicklink: return {0xE71B, kBlue};
    case Row::Kind::QuickAI: return commandGlyph(L"quick-ai");
    case Row::Kind::Clip:
        if (row.index >= 0 && row.index < (int)g_clips.entries.size()) {
            clip::Kind kind = g_clips.entries[(size_t)row.index].kind;
            if (kind == clip::Kind::Image) return {0xEB9F, kGrey};
            if (kind == clip::Kind::Files) return {0xE8A5, kGrey};
        }
        return {0xE8E4, kGrey};
    case Row::Kind::Window: return {0xE737, kGrey};
    case Row::Kind::Emoji: return {0xE76E, kPink};
    case Row::Kind::File: return {0xE8A5, kGrey};
    case Row::Kind::Snippet: return {0xE943, kGrey};
    case Row::Kind::Layout: return row.index < 0 ? Glyph{0xE78C, kGreen} : Glyph{0xE8A1, kGrey};
    case Row::Kind::Room:
        return row.index < 0 ? Glyph{(wchar_t)(row.index == -2 ? 0xE8B5 : 0xE710), kGreen}
                             : Glyph{0xE7C4, kGrey};
    case Row::Kind::RoomPick:
        if (row.index >= 0 && row.index < (int)g_roomPickRows.size()) {
            const RoomPickRow& pick = g_roomPickRows[(size_t)row.index];
            if (pick.picked) return {0xE73E, kGreen};
            return pick.isApp ? Glyph{0xE71D, kGrey} : Glyph{0xE7C4, kGrey};
        }
        return {0xE7C4, kGrey};
    case Row::Kind::Menu: return row.index < 0 ? Glyph{0xE946, kGrey} : Glyph{0xE700, kGrey};
    case Row::Kind::Calendar:
        if (row.index >= 0 && row.index < (int)g_calendarRows.size()) {
            const CalendarDisplayRow& display = g_calendarRows[(size_t)row.index];
            if (display.header) return {0xE787, kGrey};
            if (display.event >= 0 && display.event < (int)g_calendarEvents.size() &&
                g_calendarEvents[(size_t)display.event].link)
                return {0xE714, kGrey};
        }
        return {0xE823, kGrey};
    case Row::Kind::Note: return {0xE70B, kGrey};
    case Row::Kind::Dictionary:
        return row.index == kDictionaryHint ? Glyph{0xE946, kGrey}
               : row.index < 0              ? Glyph{0xE721, kGrey}
                                            : Glyph{0xE82D, kGrey};
    case Row::Kind::Extension: return row.index < 0 ? Glyph{0xE946, kGrey} : Glyph{0xEA86, kGrey};
    case Row::Kind::Mcp:
        return row.index < 0 ? Glyph{0xE946, kGrey} : g_mcpToolsView ? Glyph{0xE90F, kGrey} : Glyph{0xE968, kGrey};
    case Row::Kind::Sync: return {0xE895, kGrey};
    }
    return {0xE756, kGrey};
}

struct EmptyState {
    wchar_t glyph;
    const wchar_t* title;
    std::wstring hint;
};

// What an empty list says on each screen: still working, nothing matched, or how to fill it.
static EmptyState emptyState() {
    const Screen* screen = g_screens.back();
    if (screen == &kFilesScreen) {
        if (g_filesPending) return {0xE721, L"Searching…", L"Looking through indexed files"};
        if (!filesearch::wantsSearch(g_fileQuery))
            return {0xE8B7, L"Search files", L"Type at least " + std::to_wstring(filesearch::kMinChars) + L" characters"};
        return {0xE721, L"No files found", L"Only folders Windows Search indexes are searched"};
    }
    if (screen == &kSaveLayoutScreen) return {0xE78C, L"Name this layout", L"Type a name, then press Enter"};
    if (screen == &kRoomPickerScreen)
        return !g_query.empty() ? EmptyState{0xE946, L"No windows or apps found", L"Try a different search"}
                                : EmptyState{0xE7C4, L"No open windows", L"Type an app's name to add it"};
    if (!g_query.empty()) return {0xE721, L"No results", L"Try a different search"};
    if (screen == &kClipboardScreen) return {0xE77F, L"Clipboard history is empty", L"Copied text, images and files show up here"};
    if (screen == &kWindowScreen) return {0xE7C4, L"No other windows", L"Open windows show up here"};
    if (screen == &kSnippetsScreen) return {0xE943, L"No snippets yet", L"Snippets you add show up here"};
    if (screen == &kNotesScreen) return {0xE70B, L"No notes yet", L"Create one with New Note"};
    if (screen == &kLayoutsScreen) return {0xE8A1, L"No saved layouts", L"Save one with Save Window Layout"};
    if (screen == &kRoomsScreen) return {0xE7C4, L"No rooms yet", L"Type a name to make your first room"};
    return {0xE946, L"Nothing here yet", L""};
}

static std::wstring headerLabel(const Row& row) {
    if (row.kind == Row::Kind::Extension && row.index >= 0 && row.index < (int)g_ext.view.rows.size()) {
        const extensions::RowItem& item = g_ext.view.rows[(size_t)row.index];
        if (item.header) return item.title;
    }
    return groupLabel(row);
}

// A keycap starting at x (ending at x when fromRight), centred on cy; returns its other edge.
static int paintKeycap(HDC dc, int x, int cy, const wchar_t* text, HFONT font, bool fromRight) {
    SelectObject(dc, font);
    SIZE sz{};
    GetTextExtentPoint32W(dc, text, lstrlenW(text), &sz);
    int w = (std::max)((int)sz.cx + S(10), S(20)), h = S(20);
    int left = fromRight ? x - w : x;
    theme::keycap(dc, {left, cy - h / 2, left + w, cy - h / 2 + h}, text, S(8));
    return fromRight ? left : left + w;
}

// The [Hotkeys] text bound to the row's app or command, or null.
static const std::wstring* rowHotkey(const Row& row) {
    const std::wstring* id = nullptr;
    const std::wstring* name = nullptr;  // apps may be bound by name, matched case-blind as bindings::resolve does
    switch (row.kind) {
    case Row::Kind::App: id = &g_apps[row.index].id, name = &g_apps[row.index].name; break;
    case Row::Kind::Command: id = &kCommands[row.index].id; break;
    case Row::Kind::ExtensionCommand: id = &g_extCommands[row.index].id; break;
    case Row::Kind::Quicklink: id = &g_quicklinks[row.index].id; break;
    case Row::Kind::Custom: id = &g_custom[row.index].id; break;
    case Row::Kind::WindowSize: id = &g_windowSizes[row.index].id; break;
    default: return nullptr;
    }
    for (size_t i = 0; i < g_bindingTargets.size() && i < g_bindingKeys.size(); ++i)
        if (g_bindingTargets[i] == *id || (name && _wcsicmp(g_bindingTargets[i].c_str(), name->c_str()) == 0))
            return &g_bindingKeys[i];
    return nullptr;
}

// The calculator's answer: the typed expression and the result side by side, each with a small label chip.
static void paintAnswerCard(HDC dc, const RECT& card, bool selected) {
    COLORREF fill = selected ? kSel : theme::kKeyBg;
    theme::roundRect(dc, card, S(16), fill, selected ? theme::kKeyEdge : fill);
    int mid = (card.left + card.right) / 2, cy = (card.top + card.bottom) / 2;
    SetDCBrushColor(dc, theme::kBorder);
    RECT divider{mid, card.top + S(16), mid + (std::max)(1, S(1)), card.bottom - S(16)};
    FillRect(dc, &divider, (HBRUSH)GetStockObject(DC_BRUSH));
    int r = S(14);
    RECT arrow{mid - r, cy - r, mid + r, cy + r};
    theme::roundRect(dc, arrow, 2 * r, fill, theme::kBorder);
    SelectObject(dc, g_subFont);
    SetTextColor(dc, kSub);
    DrawTextW(dc, L"→", 1, &arrow, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    wchar_t typed[256];
    GetWindowTextW(g_edit, typed, 256);
    const wchar_t* expression = typed;
    while (*expression == L' ') ++expression;
    auto half = [&](int left, int right, const wchar_t* text, const wchar_t* label) {
        RECT big{left + S(16), card.top + S(18), right - S(24), card.top + S(70)};
        SelectObject(dc, g_answerFont);
        SetTextColor(dc, kText);
        DrawTextW(dc, text, -1, &big, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, g_smallFont);
        SIZE sz{};
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &sz);
        int w = sz.cx + S(16), x = (big.left + big.right - w) / 2;
        RECT chip{x, card.top + S(80), x + w, card.top + S(102)};
        theme::roundRect(dc, chip, S(22), theme::mix(kText, fill, 8), theme::mix(kText, fill, 8));
        SetTextColor(dc, kSub);
        DrawTextW(dc, label, -1, &chip, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    };
    if (auto request = weather::parseQuery(g_query)) {
        const weather::Current* current = cachedWeather(weatherKey(request->location));
        const bool local = request->location.empty();
        std::wstring fallback = local ? L"Local weather" : request->location;
        half(card.left, mid,
             current && !current->conditions.empty() ? current->location.c_str() : fallback.c_str(),
             local ? L"Approximate location by IP" : L"Location");
    } else half(card.left, mid, expression, L"Expression");
    half(mid + S(8), card.right + S(8), g_answer->display.c_str(), g_answerUnit ? g_answerUnit : L"Answer");
    if (!g_answerNote.empty()) {
        SetTextColor(dc, theme::kFaint);
        RECT note{mid + S(16), card.top + S(108), card.right - S(16), card.top + S(128)};
        DrawTextW(dc, g_answerNote.c_str(), -1, &note, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
}

static void paint(HDC dc, const RECT& rc) {
    FillRect(dc, &rc, g_bgBrush);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ oldPen = SelectObject(dc, g_divPen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    HGDIOBJ oldFont = SelectObject(dc, g_rowFont);
    int barBottom = barHeight(), footerTop = rc.bottom - S(kFooter);
    if (g_drawBorder) {
        SelectObject(dc, g_borderPen);
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, g_divPen);
    }
    MoveToEx(dc, 0, barBottom - 1, nullptr);
    LineTo(dc, rc.right, barBottom - 1);
    if (footerTop != barBottom) {
        MoveToEx(dc, 0, footerTop, nullptr);
        LineTo(dc, rc.right, footerTop);
    }
    SelectObject(dc, GetStockObject(NULL_PEN));
    if (!g_editArea) {  // the multi-line form editor takes the whole bar
        if (g_logo) DrawIconEx(dc, S(16), (S(kBar) - S(20)) / 2, g_logo, S(20), S(20), 0, nullptr, DI_NORMAL);
        if (quickAIHint()) {
            int left = paintKeycap(dc, rc.right - S(16), S(kBar) / 2, L"Tab", g_smallFont, true);
            SelectObject(dc, g_subFont);
            SetTextColor(dc, kSub);
            RECT hint{rc.right - S(150), 0, left - S(8), S(kBar)};
            DrawTextW(dc, L"Quick AI", -1, &hint, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
        }
    }
    if (!g_rows.empty() && !g_screens.empty() && g_screens.back()) {
        listview::Slot slots[2 * kMaxRows];
        int content = 0;
        int count = makeSlots(slots, barBottom + S(kPad), content);
        if (!g_iconDc) g_iconDc = CreateCompatibleDC(dc);
        RowView view;
        for (int i = 0; i < count; ++i) {
            const listview::Slot& slot = slots[i];
            if (slot.header) {
                SelectObject(dc, g_smallFont);
                SetTextColor(dc, kSub);
                RECT header{S(16), slot.top, rc.right - S(16), slot.top + slot.height};
                DrawTextW(dc, headerLabel(g_rows[(size_t)slot.row]).c_str(), -1, &header,
                          DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
                continue;
            }
            if (g_gridActive) {
                if (slot.row < 0 || slot.row >= (int)g_gridLayout.rowOf.size()) continue;
                int visual = g_gridLayout.rowOf[(size_t)slot.row];
                if (visual < 0) continue;
                const gridview::VisualRow& tileRow = g_gridLayout.rows[(size_t)visual];
                SIZE tile = gridTile();
                gridtile::Fonts fonts{g_subFont, g_smallFont, g_emptyIconFont, g_barFont};
                for (int c = 0; c < tileRow.count; ++c) {
                    int row = tileRow.first + c;
                    if (row < 0 || row >= (int)g_rows.size()) continue;
                    int left = gridTileLeft(c);
                    view.title.clear();
                    view.detail.clear();
                    view.sub.clear();
                    view.icon = nullptr;
                    view.lead = nullptr;
                    view.runs = nullptr;
                    view.mdStyle = extensions::MarkdownLine::Style::Paragraph;
                    g_screens.back()->describe(g_rows[(size_t)row], view);
                    gridtile::paintGridTile(dc, {left, slot.top, left + tile.cx, slot.top + tile.cy}, view.icon,
                                            view.title.c_str(), view.sub.c_str(), row == g_sel, row == g_hover,
                                            g_dpi, fonts, view.lead, g_ext.view.aspectRatio, gridFit(), gridInset());
                }
                continue;
            }
            int row = slot.row, top = slot.top;
            if (answerCard(row)) {
                paintAnswerCard(dc, {S(kPad), top + S(4), rc.right - S(kPad), top + slot.height - S(4)}, row == g_sel);
                continue;
            }
            if (row == g_sel || row == g_hover)
                theme::roundRect(dc, {S(kPad), top, rc.right - S(kPad), top + slot.height}, S(16),
                                 row == g_sel ? kSel : theme::kHover, row == g_sel ? kSel : theme::kHover);
            view.title.clear();
            view.detail.clear();
            view.sub.clear();
            view.icon = nullptr;
            view.lead = nullptr;
            view.runs = nullptr;
            view.mdStyle = extensions::MarkdownLine::Style::Paragraph;
            g_screens.back()->describe(g_rows[(size_t)row], view);
            RECT gutter{S(16), top + (slot.height - S(kIcon)) / 2, S(16) + S(kIcon), 0};
            gutter.bottom = gutter.top + S(kIcon);
            if (view.lead) {  // an emoji or an extension's own icon text
                SelectObject(dc, g_rowFont);
                SetTextColor(dc, kText);
                DrawTextW(dc, view.lead, -1, &gutter, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
            } else if (!view.icon || !g_iconDc) {
                Glyph glyph = rowGlyph(g_rows[(size_t)row]);
                theme::tile(dc, gutter, glyph.code, glyph.tint, g_iconFont, S(6));
            } else {
                BITMAP bm;
                GetObjectW(view.icon, sizeof bm, &bm);
                HGDIOBJ old = SelectObject(g_iconDc, view.icon);
                BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                AlphaBlend(dc, S(16), top + (slot.height - S(kIcon)) / 2, S(kIcon), S(kIcon), g_iconDc, 0, 0,
                           bm.bmWidth, bm.bmHeight, blend);
                SelectObject(g_iconDc, old);
            }
            // The detail takes the width it needs, up to half the row, so the title keeps the rest.
            SelectObject(dc, g_subFont);
            int detailLeft = rc.right - S(16);
            if (!view.detail.empty()) {
                SIZE ds{};
                GetTextExtentPoint32W(dc, view.detail.c_str(), (int)view.detail.size(), &ds);
                detailLeft = (std::max)(rc.right - S(16) - (int)ds.cx, rc.right / 2);
            }
            RECT name{S(48), top, detailLeft - S(12), top + slot.height};
            RECT kind{detailLeft, top, rc.right - S(16), top + slot.height};
            SelectObject(dc, g_rowFont);
            SetTextColor(dc, kText);
            const std::wstring* hotkey = rowHotkey(g_rows[(size_t)row]);
            if (view.runs && !view.runs->empty() && view.sub.empty()) {
                int x = name.left;
                for (const auto& run : *view.runs) {
                    if (x >= name.right || run.text.empty()) continue;
                    bool bold = run.bold || view.mdStyle == extensions::MarkdownLine::Style::Heading2 ||
                                view.mdStyle == extensions::MarkdownLine::Style::Heading3;
                    HFONT font = view.mdStyle == extensions::MarkdownLine::Style::Heading1 ? g_barFont
                                 : (run.code || view.mdStyle == extensions::MarkdownLine::Style::Code) ? g_codeFont
                                 : bold ? g_boldFont : g_rowFont;
                    SelectObject(dc, font);
                    SetTextColor(dc, !run.url.empty() ? RGB(110, 170, 255) : kText);
                    SIZE runSize{};
                    GetTextExtentPoint32W(dc, run.text.c_str(), (int)run.text.size(), &runSize);
                    RECT runRect{x, top, name.right, top + slot.height};
                    DrawTextW(dc, run.text.c_str(), (int)run.text.size(), &runRect,
                              DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
                    x += runSize.cx;
                }
                SelectObject(dc, g_rowFont);
            } else {
                // Title in semibold, then the row's hotkey as keycaps, then the dim subtitle in what is left.
                SelectObject(dc, g_boldFont);
                SIZE ts{};
                if (!view.title.empty())
                    GetTextExtentPoint32W(dc, view.title.c_str(), (int)view.title.size(), &ts);
                int avail = (std::max)(0, (int)(name.right - name.left));
                int maxTitle = view.sub.empty() && !hotkey ? avail : (std::min)(avail, (std::max)(avail * 3 / 5, S(48)));
                int titleW = (std::min)((int)ts.cx, maxTitle);
                RECT titleRect{name.left, top, name.left + titleW, top + slot.height};
                if (titleW > 0)
                    DrawTextW(dc, view.title.c_str(), (int)view.title.size(), &titleRect,
                              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
                int x = name.left + titleW + S(10);
                if (hotkey)
                    for (const std::wstring& key : ui::splitKeys(*hotkey)) {
                        if (x + S(20) > name.right) break;
                        x = paintKeycap(dc, x, top + slot.height / 2, key.c_str(), g_smallFont, false) + S(4);
                    }
                if (!view.sub.empty() && x < name.right) {
                    SelectObject(dc, g_subFont);
                    SetTextColor(dc, kSub);
                    RECT subRect{x + (hotkey ? S(6) : 0), top, name.right, top + slot.height};
                    DrawTextW(dc, view.sub.c_str(), (int)view.sub.size(), &subRect,
                              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
                }
                SelectObject(dc, g_rowFont);
            }
            if (!view.detail.empty()) {
                SelectObject(dc, g_subFont);
                SetTextColor(dc, kSub);
                DrawTextW(dc, view.detail.c_str(), (int)view.detail.size(), &kind,
                          DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX |
                              (view.detail.find(L'\\') != std::wstring::npos ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS));
            }
        }
        int scrollCount = g_gridActive ? (int)g_gridLayout.rows.size() : (int)g_rows.size();
        int scrollPage = g_gridActive ? kGridPage : kMaxRows;
        if (scrollCount > scrollPage) {  // a thin thumb in the right margin shows where the visible slice sits
            int trackTop = barBottom + S(kPad), trackH = footerTop - S(kPad) - trackTop;
            int thumbH = (std::max)(S(24), trackH * scrollPage / scrollCount);
            int thumbTop = trackTop + (trackH - thumbH) * g_scroll / (scrollCount - scrollPage);
            theme::roundRect(dc, {rc.right - S(6), thumbTop, rc.right - S(2), thumbTop + thumbH}, S(4), theme::kThumb,
                             theme::kThumb);
        }
    } else if (!g_screens.empty()) {
        EmptyState empty = emptyState();
        int mid = barBottom + (footerTop - barBottom) / 2;
        RECT icon{0, mid - S(40), rc.right, mid - S(4)};
        SelectObject(dc, g_emptyIconFont);
        SetTextColor(dc, theme::kFaint);
        DrawTextW(dc, &empty.glyph, 1, &icon, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, g_rowFont);
        SetTextColor(dc, kText);
        RECT title{S(20), mid, rc.right - S(20), mid + S(24)};
        DrawTextW(dc, empty.title, -1, &title, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, g_subFont);
        SetTextColor(dc, kSub);
        RECT hint{S(20), mid + S(24), rc.right - S(20), mid + S(44)};
        DrawTextW(dc, empty.hint.c_str(), -1, &hint, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    // Footer: a menu glyph at the left; at the right the selected row's Enter action, a divider, then Actions.
    int footerMid = footerTop + S(kFooter) / 2;
    SelectObject(dc, g_iconFont);
    SetTextColor(dc, kSub);
    wchar_t menuGlyph = 0xE700;
    RECT menu{S(16), footerTop, S(16) + S(20), rc.bottom};
    DrawTextW(dc, &menuGlyph, 1, &menu, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    auto labelLeftOf = [&](int right, const wchar_t* label, HFONT font, COLORREF color) {
        SelectObject(dc, font);
        SetTextColor(dc, color);
        SIZE sz{};
        GetTextExtentPoint32W(dc, label, lstrlenW(label), &sz);
        RECT lr{right - sz.cx, footerTop, right, rc.bottom};
        DrawTextW(dc, label, -1, &lr, DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
        return (int)lr.left;
    };
    if (g_actionsOpen) {  // a pill behind "Actions" and its keycaps, measured the way they are painted below
        auto capW = [&](const wchar_t* t) {
            SIZE sz{};
            GetTextExtentPoint32W(dc, t, lstrlenW(t), &sz);
            return (std::max)((int)sz.cx + S(10), S(20));
        };
        SelectObject(dc, g_smallFont);
        SIZE label{};
        GetTextExtentPoint32W(dc, L"Actions", 7, &label);
        int right = rc.right - S(16), left = right - capW(L"K") - S(4) - capW(L"Ctrl") - S(8) - label.cx;
        theme::roundRect(dc, {left - S(10), footerMid - S(14), right + S(6), footerMid + S(14)}, S(12), theme::kSel,
                         theme::kSel);
    }
    int x = paintKeycap(dc, rc.right - S(16), footerMid, L"K", g_smallFont, true) - S(4);
    x = paintKeycap(dc, x, footerMid, L"Ctrl", g_smallFont, true) - S(8);
    x = labelLeftOf(x, L"Actions", g_smallFont, kSub) - S(12);
    if (g_sel >= 0 && g_sel < (int)g_rows.size()) {
        SetDCBrushColor(dc, theme::kBorder);
        RECT divider{x - (std::max)(1, S(1)), footerMid - S(8), x, footerMid + S(8)};
        FillRect(dc, &divider, (HBRUSH)GetStockObject(DC_BRUSH));
        x = paintKeycap(dc, divider.left - S(12), footerMid, L"\uE751", g_keyIconFont, true) - S(8);  // Return key glyph
        labelLeftOf(x, primaryLabel(g_rows[(size_t)g_sel]), g_footerFont, kText);
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
}

// The registry is the only record, so Settings > Apps > Startup and this menu always agree.
static const wchar_t *kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                     *kApprovedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

static bool startsAtLogin() {
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"NanoCast", RRF_RT_REG_SZ, nullptr, nullptr, nullptr)) return false;
    BYTE approved[12];
    DWORD size = sizeof approved;
    // Settings' Startup page turns an entry off by setting the low bit of this value's first byte.
    return RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, L"NanoCast", RRF_RT_REG_BINARY, nullptr, approved, &size) ||
           !(approved[0] & 1);
}

static void setStartAtLogin(bool on) {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, L"NanoCast");  // drop a stale "off" from Settings
    if (!on) {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"NanoCast");
        return;
    }
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
    RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, L"NanoCast", REG_SZ, cmd.c_str(), DWORD((cmd.size() + 1) * sizeof(wchar_t)));
}

static void trayIcon(DWORD action) {  // NIM_ADD, NIM_MODIFY or NIM_DELETE
    if (g_shotMode) return;
    NOTIFYICONDATAW nid{sizeof nid};
    nid.hWnd = g_wnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    static HICON icon;
    if (!icon) LoadIconMetric(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), LIM_SMALL, &icon);
    nid.hIcon = icon;
    std::wstring tip = g_hotkey.empty() ? L"NanoCast (no hotkey: click to open)" : L"NanoCast (" + g_hotkey + L")";
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(action, &nid);
}

constexpr int kLauncherHotkey = 1, kClipboardHotkey = 2, kFirstBindingHotkey = 100;  // WM_HOTKEY ids

static HHOOK g_winHook = nullptr;
static HWND g_winCapture = nullptr;
static hotkey::WinTap g_winTap;

static LRESULT CALLBACK winKeyProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(l);
        bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
        bool win = key.vkCode == VK_LWIN || key.vkCode == VK_RWIN;
        bool modified = down && win && ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_SHIFT) |
                                         GetAsyncKeyState(VK_MENU)) & 0x8000);
        if (!(key.flags & LLKHF_INJECTED) && g_winTap.event(key.vkCode, down, modified)) {
            // Leave Win down untouched for shell shortcuts. On a solo release, mask Start with
            // an unassigned key before delivering the replacement Win up in the same batch.
            INPUT input[3] = {};
            for (auto& i : input) i.type = INPUT_KEYBOARD;
            input[0].ki.wVk = input[1].ki.wVk = 0xE8;
            input[1].ki.dwFlags = KEYEVENTF_KEYUP;
            input[2].ki.wVk = (WORD)key.vkCode;
            input[2].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
            if (SendInput(3, input, sizeof(INPUT)) == 3) {
                if (g_winCapture) PostMessageW(g_winCapture, settingsui::kCaptureWin, 0, 0);
                else PostMessageW(g_wnd, WM_HOTKEY, kLauncherHotkey, 0);
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static bool updateWinHook(bool enabled) {
    g_winTap = {};
    if (g_shotMode) return true;
    if (enabled || g_winCapture) {
        if (!g_winHook) g_winHook = SetWindowsHookExW(WH_KEYBOARD_LL, winKeyProc, GetModuleHandleW(nullptr), 0);
        return g_winHook != nullptr;
    }
    if (g_winHook) UnhookWindowsHookEx(g_winHook);
    g_winHook = nullptr;
    return true;
}

static bool tryHotkey(const std::wstring& text, int id = kLauncherHotkey) {
    if (id == kLauncherHotkey && hotkey::winOnly(text)) {
        if (!updateWinHook(true)) return false;
        g_hotkey = text;
        return true;
    }
    auto key = hotkey::parse(text);
    if (!key || (!g_shotMode && !RegisterHotKey(g_wnd, id, key->mods | MOD_NOREPEAT, key->vk))) return false;
    if (id == kLauncherHotkey) g_hotkey = text;
    return true;
}

static std::wstring hotkeyProblem(const wchar_t* text) {
    return std::wstring(L"The hotkey \"") + text +
           (hotkey::parse(text) ? L"\" is taken by another app.\n" : L"\" in settings.ini is not one NanoCast can read.\n");
}

static std::wstring setting(const wchar_t* key) {
    wchar_t text[1024] = L"";  // room for paths such as syncFolder
    if (!g_settingsPath.empty()) GetPrivateProfileStringW(L"General", key, L"", text, 1024, g_settingsPath.c_str());
    return text;
}

static std::wstring sectionSetting(const wchar_t* section, const wchar_t* key) {
    wchar_t text[1024] = L"";
    if (!g_settingsPath.empty()) GetPrivateProfileStringW(section, key, L"", text, 1024, g_settingsPath.c_str());
    return text;
}

// A whole section as GetPrivateProfileSectionW gives it: NUL-separated "key=value" lines.
static std::wstring settingSection(const wchar_t* name) {
    if (g_settingsPath.empty()) return L"";
    for (DWORD size = 1024;; size *= 2) {
        std::wstring text(size, L'\0');
        DWORD n = GetPrivateProfileSectionW(name, text.data(), size, g_settingsPath.c_str());
        if (n < size - 2 || size >= 1u << 20) return text.resize(n), text;  // size - 2 means it was cut short
    }
}

static std::vector<std::wstring> commandIds() {
    std::vector<std::wstring> ids;
    for (const Command& c : kCommands)
        if (c.enabled()) ids.push_back(c.id);
    for (const auto& c : g_extCommands) ids.push_back(c.id);
    for (const QuicklinkItem& q : g_quicklinks) ids.push_back(q.id);
    for (const auto& c : g_custom) ids.push_back(c.id);
    for (const auto& w : g_windowSizes) ids.push_back(w.id);
    for (const auto& l : g_layouts) ids.push_back(layouts::id(l.name));
    for (const auto& r : g_rooms) ids.push_back(rooms::id(r.name));
    return ids;
}

// [Hotkeys]: one global hotkey per app or command. Problems join applySettings' single warning.
static void applyBindings(std::wstring& problem) {
    for (int i = 0; i < (int)g_bindingTargets.size(); ++i) UnregisterHotKey(g_wnd, kFirstBindingHotkey + i);
    g_bindingTargets.clear();
    g_bindingKeys.clear();
    auto add = [&](const std::wstring& line) {
        if (!problem.empty() && problem.back() != L'\n') problem += L'\n';
        problem += line;
    };
    auto parsed = bindings::parseSection(settingSection(L"Hotkeys"));
    for (auto& line : parsed.invalid) add(L"[Hotkeys] line \"" + line + L"\" is not one NanoCast can read.\n");
    auto commands = commandIds();
    for (auto& b : parsed.bindings) {
        int id = kFirstBindingHotkey + (int)g_bindingTargets.size();
        if (g_shotMode || RegisterHotKey(g_wnd, id, b.key.mods | MOD_NOREPEAT, b.key.vk)) {
            g_bindingTargets.push_back(b.target);
            g_bindingKeys.push_back(b.hotkeyText);
        } else {
            add(hotkeyProblem(b.hotkeyText.c_str()));
        }
        // The app index fills in on a background thread, so before it has, nothing can be said to be missing.
        if (!g_apps.empty() && bindings::resolve(b.target, g_apps, commands).kind == bindings::Resolved::Kind::None)
            add(L"The hotkey \"" + b.hotkeyText + L"\" is for \"" + b.target + L"\", which matches no app or command.\n");
    }
}

// Resolved when pressed, not when read, because the app index refreshes in the background.
static void fireTarget(const bindings::Resolved& target) {
    if (target.kind == bindings::Resolved::Kind::App) {
        const App& app = g_apps[target.app];
        ShellExecuteW(nullptr, nullptr, (L"shell:AppsFolder\\" + app.id).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ranking::visit(g_visits, app.id, L"", now());  // no query typed, so no search term to learn
        if (!g_rankingPath.empty()) ranking::save(g_visits, g_rankingPath);
        hide();
    } else if (target.kind == bindings::Resolved::Kind::Command) {
        for (const Command& c : kCommands)
            if (c.id == target.command && !c.screen) runCommand(c);
            else if (c.id == target.command)
                IsWindowVisible(g_wnd) && !g_screens.empty() && g_screens.back() == c.screen ? hide() : show(c.screen, true);
        for (int i = 0; i < (int)g_extCommands.size(); ++i)
            if (g_extCommands[(size_t)i].id == target.command) launchExtension(i);
        for (const QuicklinkItem& q : g_quicklinks)
            if (q.id == target.command) {
                if (!quicklinks::hasQuery(q.target)) openQuicklink(q, L"");
                else {
                    show(&kAppsScreen, false);
                    promptArgument(q.name);
                }
            }
        for (int i = 0; i < (int)g_custom.size(); ++i)
            if (g_custom[i].id == target.command) launchCustom(i, L"");
        for (int i = 0; i < (int)g_windowSizes.size(); ++i)
            if (g_windowSizes[i].id == target.command) runWindowSize(i);
        for (const auto& l : g_layouts)
            if (layouts::id(l.name) == target.command) runLayout(l);
        for (int i = 0; i < (int)g_rooms.size(); ++i)
            if (rooms::id(g_rooms[(size_t)i].name) == target.command) enterRoomAt(i);
    }
}

static void fireBinding(int index) {
    if (index < 0 || index >= (int)g_bindingTargets.size()) return;
    fireTarget(bindings::resolve(g_bindingTargets[index], g_apps, commandIds()));
}

static void openLink(const std::wstring& url) {
    auto link = deeplink::parse(url);
    if (!link) return;
    if (link->kind == deeplink::Link::Kind::Open) {
        show(&kAppsScreen, false);
        if (!link->query.empty()) {
            SetWindowTextW(g_edit, link->query.c_str());
            refilter();
            int n = (int)link->query.size();
            SendMessageW(g_edit, EM_SETSEL, n, n);
        }
        return;
    }
    if (link->kind == deeplink::Link::Kind::App) {
        static const std::vector<std::wstring> noCommands;
        auto target = bindings::resolve(link->target, g_apps, noCommands);
        if (target.kind != bindings::Resolved::Kind::App) {
            if (g_indexing) g_pendingLink = url;  // the app index arrives on its own
            return;
        }
        fireTarget(target);
        return;
    }
    static const std::vector<App> noApps;
    // Any web page can open a link, so links never reach [Commands], which run arbitrary command lines.
    std::vector<std::wstring> ids = commandIds();
    std::erase_if(ids, [](const std::wstring& id) { return id.starts_with(L"command:"); });
    auto target = bindings::resolve(link->target, noApps, ids);
    if (target.kind == bindings::Resolved::Kind::Command) fireTarget(target);
}

static std::wstring linkArgument() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring result;
    for (int i = 1; argv && i < argc; ++i)
        if (_wcsnicmp(argv[i], L"nanocast:", 9) == 0) {
            result = argv[i];
            break;
        }
    if (argv) LocalFree(argv);
    return result;
}

static bool quitRequested() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool found = false;
    for (int i = 1; argv && i < argc; ++i)
        if (_wcsicmp(argv[i], L"--quit") == 0) {
            found = true;
            break;
        }
    if (argv) LocalFree(argv);
    return found;
}

// Installer helper: ask the running instance to use its normal tray Quit path and wait for it to exit.
static void quitRunningInstance() {
    if (HWND target = FindWindowW(L"NanoCastPalette", nullptr)) {
        PostMessageW(target, WM_COMMAND, MAKEWPARAM(2, 0), 0);
        for (int i = 0; i < 100 && IsWindow(target); ++i) Sleep(50);
    }
}

// Hands a deeplink to the running instance. The first instance may still be creating its window.
static void forwardLink(const std::wstring& url) {
    for (int attempt = 0; attempt < 40; ++attempt) {
        HWND target = FindWindowW(L"NanoCastPalette", nullptr);
        if (target) {
            std::wstring copy = url;
            COPYDATASTRUCT data{kLinkCopyData, static_cast<DWORD>((copy.size() + 1) * sizeof(wchar_t)), copy.data()};
            DWORD_PTR result = 0;
            SendMessageTimeoutW(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 3000, &result);
            return;
        }
        Sleep(50);
    }
}

// Per-user protocol handler, like the HKCU Run key: no admin needed and Settings shows it under NanoCast.
static void registerProtocol() {
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return;
    std::wstring command = deeplink::openCommand(exe);
    const wchar_t* key = L"Software\\Classes\\nanocast";
    wchar_t current[2048] = L"";
    DWORD currentSize = sizeof current;
    bool hasCommand = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Classes\\nanocast\\shell\\open\\command", L"",
                                   RRF_RT_REG_SZ, nullptr, current, &currentSize) == ERROR_SUCCESS;
    wchar_t marker[8] = L"";
    DWORD markerSize = sizeof marker;
    bool hasProtocol =
        RegGetValueW(HKEY_CURRENT_USER, key, L"URL Protocol", RRF_RT_REG_SZ, nullptr, marker, &markerSize) == ERROR_SUCCESS;
    if (hasCommand && hasProtocol && _wcsicmp(current, command.c_str()) == 0) return;
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"", REG_SZ, L"NanoCast Protocol", sizeof(L"NanoCast Protocol"));
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"URL Protocol", REG_SZ, L"", sizeof(L""));
    std::wstring icon = L"\"" + std::wstring(exe) + L"\",0";
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"DefaultIcon", REG_SZ, icon.c_str(),
                    static_cast<DWORD>((icon.size() + 1) * sizeof(wchar_t)));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Classes\\nanocast\\shell\\open\\command", L"", REG_SZ,
                    command.c_str(), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
}

static bool processElevated(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return true;  // cannot inspect it, so treat it as above us
    HANDLE token = nullptr;
    bool elevated = true;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION info{};
        DWORD size = 0;
        elevated = !GetTokenInformation(token, TokenElevation, &info, sizeof info, &size) || info.TokenIsElevated != 0;
        CloseHandle(token);
    }
    CloseHandle(process);
    return elevated;
}

// Never record keys in NanoCast itself, an elevated app, or a password field.
// UI Automation's IsPassword covers browser and XAML password fields that the Win32 edit check misses.
// shortcut: only asked when a keyword matches; create the object per check and release it, and CoFreeUnusedLibraries
// when keyword expansion is turned off, so UIA is never held while snippets are off.
static bool uiaPassword() {
    IUIAutomation* uia = nullptr;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) || !uia)
        return false;
    g_uiaTouched = true;
    IUIAutomation2* timed = nullptr;
    if (SUCCEEDED(uia->QueryInterface(IID_PPV_ARGS(&timed))) && timed) {
        timed->put_ConnectionTimeout(200);
        timed->put_TransactionTimeout(200);
        timed->Release();
    }
    bool password = false;
    IUIAutomationElement* element = nullptr;
    if (SUCCEEDED(uia->GetFocusedElement(&element)) && element) {
        BOOL value = FALSE;
        if (SUCCEEDED(element->get_CurrentIsPassword(&value))) password = value != FALSE;
        element->Release();
    }
    uia->Release();
    return password;
}

static bool foregroundBlocked(HWND& foreground, HWND& focus, DWORD& threadId) {
    foreground = GetForegroundWindow();
    focus = nullptr;
    threadId = 0;
    if (!foreground) return true;
    DWORD pid = 0;
    threadId = GetWindowThreadProcessId(foreground, &pid);
    if (pid == GetCurrentProcessId()) return true;
    static DWORD cachedPid = 0;
    static bool cachedElevated = false;
    if (pid != cachedPid) {
        cachedPid = pid;
        static int selfElevated = -1;
        if (selfElevated < 0) selfElevated = processElevated(GetCurrentProcessId()) ? 1 : 0;
        cachedElevated = !selfElevated && processElevated(pid);
    }
    if (cachedElevated) return true;
    GUITHREADINFO gti{sizeof gti};
    focus = threadId && GetGUIThreadInfo(threadId, &gti) && gti.hwndFocus ? gti.hwndFocus : foreground;
    // shortcut: only Win32 edit controls report a password field; browsers and XAML apps do not, so a keyword typed in
    // their password boxes still expands. Ask UI Automation (IsPassword) if that matters.
    wchar_t cls[16] = L"";
    GetClassNameW(focus, cls, (int)std::size(cls));
    return _wcsicmp(cls, L"Edit") == 0 && (GetWindowLongPtrW(focus, GWL_STYLE) & ES_PASSWORD) != 0;
}

static LRESULT CALLBACK snippetKeyProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_KEYDOWN || w == WM_SYSKEYDOWN)) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        if (!(k->flags & LLKHF_INJECTED)) {
            if (g_snippetPending >= 0 && g_wnd) {  // any real key cancels a match still waiting to expand
                KillTimer(g_wnd, kSnippetTimer);
                g_snippetPending = -1;
            }
            HWND foreground = nullptr, focus = nullptr;
            DWORD threadId = 0;
            bool blocked = foregroundBlocked(foreground, focus, threadId);
            if (foreground != g_snippetLastForeground || focus != g_snippetLastFocus) {
                g_snippetKeywords.reset();
                g_snippetLastForeground = foreground;
                g_snippetLastFocus = focus;
            }
            if (blocked) {
                g_snippetKeywords.reset();
            } else {
                UINT vk = k->vkCode;
                bool shortcut = (GetAsyncKeyState(VK_CONTROL) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000) ||
                                (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000) ||
                                vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_MENU ||
                                vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN;
                std::optional<snippets::KeywordMatcher::Match> match;
                if (shortcut) g_snippetKeywords.process(snippets::KeywordMatcher::resetInput(), now());
                else if (snippets::isModifierKey(vk)) {
                } else if (vk == VK_BACK) {
                    g_snippetKeywords.process(snippets::KeywordMatcher::deleteInput(), now());
                } else if (snippets::isKeywordResetKey(vk)) {
                    g_snippetKeywords.process(snippets::KeywordMatcher::resetInput(), now());
                } else {
                    // The hook runs on our thread, whose key state never sees keys bound for other apps: ask the system.
                    BYTE state[256]{};
                    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) state[VK_SHIFT] = 0x80;
                    if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
                    wchar_t buf[8];
                    HKL layout = GetKeyboardLayout(threadId);
                    int n = ToUnicodeEx(vk, k->scanCode, state, buf, 8, 4, layout);  // 4: leave dead-key state to the app
                    if (n > 0) {
                        std::wstring text;
                        for (int i = 0; i < n; ++i)
                            if (buf[i] >= 0x20 && buf[i] != 0x7F) text += buf[i];
                        if (!text.empty())
                            match = g_snippetKeywords.process(snippets::KeywordMatcher::textInput(text), now());
                    } else if (n < 0) {
                        g_snippetKeywords.process(snippets::KeywordMatcher::resetInput(), now());  // dead key
                    }
                }
                if (match && g_wnd && !uiaPassword()) {
                    g_snippetPending = match->snippet;
                    g_snippetPendingDelete = match->deletionCount;
                    g_snippetTarget = foreground;
                    SetTimer(g_wnd, kSnippetTimer, 30, nullptr);  // let the triggering key reach the app first
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static LRESULT CALLBACK snippetMouseProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && (w == WM_LBUTTONDOWN || w == WM_RBUTTONDOWN || w == WM_MBUTTONDOWN)) {
        const MSLLHOOKSTRUCT* m = (const MSLLHOOKSTRUCT*)l;
        if (!(m->flags & LLMHF_INJECTED)) {
            g_snippetKeywords.reset();  // a click relocates the caret
            if (g_snippetPending >= 0 && g_wnd) {
                KillTimer(g_wnd, kSnippetTimer);
                g_snippetPending = -1;
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static void applySnippetKeywords(bool enabled) {
    if (enabled && !g_shotMode && !g_snippetKeyHook && g_wnd) {
        g_snippetKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, snippetKeyProc, GetModuleHandleW(nullptr), 0);
        if (g_snippetKeyHook) {
            g_snippetMouseHook = SetWindowsHookExW(WH_MOUSE_LL, snippetMouseProc, GetModuleHandleW(nullptr), 0);
            if (!g_snippetMouseHook) {
                UnhookWindowsHookEx(g_snippetKeyHook);
                g_snippetKeyHook = nullptr;
            }
        }
    }
    if (!enabled || !g_snippetKeyHook) {
        if (g_snippetKeyHook) UnhookWindowsHookEx(g_snippetKeyHook);
        if (g_snippetMouseHook) UnhookWindowsHookEx(g_snippetMouseHook);
        g_snippetKeyHook = g_snippetMouseHook = nullptr;
        g_snippetKeywords.reset();
        g_snippetLastForeground = g_snippetLastFocus = nullptr;
        if (g_uiaTouched) {
            CoFreeUnusedLibraries();
            g_uiaTouched = false;
        }
    }
}

struct UpdateCheckDone {
    bool automatic = false, answered = false, newer = false;
    updates::Release release;
};
struct UpdateInstallDone {
    bool ok = false, needsPage = false, msi = false, automatic = false;
    std::wstring error, version, releasePage, msiPath;
};

static std::wstring currentExePath() {
    wchar_t exe[MAX_PATH] = L"";
    return GetModuleFileNameW(nullptr, exe, MAX_PATH) ? std::wstring(exe) : L"";
}

static std::wstring localAppDataPath() {
    wchar_t local[MAX_PATH] = L"";
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) - 1u < MAX_PATH - 1u ? std::wstring(local) : L"";
}

static void trayBalloon(const std::wstring& title, const std::wstring& text) {
    if (g_shotMode) return;
    NOTIFYICONDATAW nid{sizeof nid};
    nid.hWnd = g_wnd;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void launchExtension(int index) {
    if (index < 0 || index >= (int)g_extCommands.size()) return;
    const extensions::Command& command = g_extCommands[(size_t)index];
    std::wstring helper = extensions::helperExePath();
    std::wstring support = extensions::supportDirFor(g_extensionDataDir, command.extensionName);
    if (command.mode == L"no-view") {
        if (IsWindowVisible(g_wnd)) {
            if (IsWindow(g_previous)) SetForegroundWindow(g_previous);
            hide();
        }
        if (!g_ext.start(helper, command.extensionDir, command.commandName, support, g_wnd, WM_EXT_EVENT))
            trayBalloon(L"Extension error", g_ext.error);
        return;
    }
    g_ext.start(helper, command.extensionDir, command.commandName, support, g_wnd, WM_EXT_EVENT);
    pushScreen(&kExtensionScreen);
}

// Picks up an MSI staged before NanoCast was killed, as long as it is still newer than this exe.
static void loadPendingMsi() {
    if (g_updateDir.empty()) return;
    std::wstring markerPath = updates::pendingMsiMarkerPath(g_updateDir);
    std::wstring msiPath = updates::stagedMsiPath(g_updateDir);
    auto version = updates::pendingMsiVersion(updates::readMarker(markerPath), updates::widen(NANOCAST_VERSION_STR),
                                              updates::fileExists(msiPath));
    if (version) {
        g_pendingMsiPath = msiPath;
        g_stagedVersion = updates::versionString(*version);
    } else if (updates::fileExists(markerPath)) {
        DeleteFileW(markerPath.c_str());
        DeleteFileW(msiPath.c_str());
    }
}

// Manual Check for Updates after an automatic check already staged a release: offer to apply it.
static void promptStagedUpdate() {
    if (!g_pendingMsiPath.empty()) {
        std::wstring text = L"NanoCast " + g_stagedVersion +
                            L" has been downloaded and will install when NanoCast quits.\n\nQuit and install now?";
        if (MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_YESNO | MB_ICONINFORMATION) == IDYES) DestroyWindow(g_wnd);
    } else {
        std::wstring text = L"NanoCast " + g_stagedVersion +
                            L" is installed. The new version starts the next time you open NanoCast.\n\nRestart now?";
        if (MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
            g_restartAfterExit = true;
            DestroyWindow(g_wnd);
        }
    }
}

// Network calls always run off the UI thread; the result comes back as a posted message.
static void startUpdateCheck(bool automatic) {
    if (g_updateBusy.exchange(true)) return;
    if (automatic && (!g_checkUpdates || !g_stagedVersion.empty() ||
                      !updates::checkDue(updates::readLastCheck(g_updateCheckPath), (long long)time(nullptr)))) {
        g_updateBusy = false;
        return;
    }
    std::wstring checkPath = g_updateCheckPath;
    bool msi = updates::isMsiInstall(currentExePath(), localAppDataPath());
    std::thread([automatic, checkPath, msi] {
        auto* done = new UpdateCheckDone;
        done->automatic = automatic;
        std::string body;
        done->answered = updates::httpFetch(updates::kApiUrl, updates::kGitHubHeaders, &body, L"");
        if (done->answered || automatic) updates::writeLastCheck(checkPath, (long long)time(nullptr));
        if (done->answered) {
            auto release = updates::parseReleaseJson(updates::widen(body), msi);
            auto running = updates::parseVersion(updates::widen(NANOCAST_VERSION_STR));
            if (release && running && updates::isNewer(*release, *running)) {
                done->newer = true;
                done->release = std::move(*release);
            }
        }
        if (!PostMessageW(g_wnd, WM_UPDATE_CHECKED, 0, (LPARAM)done)) {
            delete done;
            g_updateBusy = false;
        }
    }).detach();
}

static void checkForUpdates() {
    if (!g_stagedVersion.empty()) {
        promptStagedUpdate();
        return;
    }
    if (g_updateBusy.load()) {
        MessageBoxW(nullptr,
                    g_updateInstalling.load() ? L"NanoCast is already downloading an update."
                                               : L"NanoCast is already checking for updates.",
                    L"NanoCast", MB_ICONINFORMATION);
        return;
    }
    startUpdateCheck(false);
}

static void beginInstall(const updates::Release& release, bool automatic) {
    if (g_updateBusy.exchange(true)) return;
    std::wstring exe = currentExePath(), updateDir = g_updateDir;
    bool msi = updates::isMsiInstall(exe, localAppDataPath());
    if (exe.empty() || updateDir.empty() || (!msi && !updates::folderWritable(updates::folderOf(exe)))) {
        g_updateBusy = false;
        if (automatic) return;
        std::wstring page = updates::releasePage(release);
        MessageBoxW(nullptr,
                    L"NanoCast cannot replace its executable because its folder is not writable.\n\nOpening the "
                    L"release page instead.",
                    L"NanoCast", MB_ICONINFORMATION);
        ShellExecuteW(nullptr, L"open", page.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    g_updateInstalling = true;
    std::thread([release, exe, updateDir, msi, automatic] {
        auto* done = new UpdateInstallDone;
        done->version = release.versionText;
        done->releasePage = updates::releasePage(release);
        done->msi = msi;
        done->automatic = automatic;
        if (msi)
            done->ok = updates::prepareMsiUpdate(release, updateDir, done->msiPath, done->error);
        else
            done->ok = updates::prepareAndSwap(release, updateDir, exe, done->error, done->needsPage);
        if (!PostMessageW(g_wnd, WM_UPDATE_INSTALLED, 0, (LPARAM)done)) {
            delete done;
            g_updateBusy = false;
            g_updateInstalling = false;
        }
    }).detach();
}

// Reads settings.ini again: the hotkeys, with Alt+Space or else Ctrl+Alt+Space when none is set, and the clipboard.
static bool settingsHotkeyFree(const std::wstring& text) {
    if (hotkey::winOnly(text)) return true;
    auto key = hotkey::parse(text);
    if (!key) return false;
    auto same = [&](const std::wstring& other) {
        auto current = hotkey::parse(other);
        return current && current->mods == key->mods && current->vk == key->vk;
    };
    if (same(g_hotkey)) return true;
    if (g_clipsOn && same(setting(L"clipboardHotkey"))) return true;
    constexpr int kProbeHotkey = 0x7FF0;
    if (!RegisterHotKey(nullptr, kProbeHotkey, key->mods | MOD_NOREPEAT, key->vk)) return false;
    UnregisterHotKey(nullptr, kProbeHotkey);
    return true;
}

static void syncLocalTick() {
    if (!g_syncOn || g_syncFolder.empty()) return;
    sync::LocalState local = sync::scanLocal(g_dataDir);
    bool changed = false;
    if (!g_syncLocalPrimed) {
        g_syncLocal = std::move(local);
        g_syncLocalPrimed = true;
        g_syncDebounce.note(now());
        changed = true;
    } else if (!(local == g_syncLocal)) {
        g_syncLocal = std::move(local);
        g_syncDebounce.note(now());
        changed = true;
    }
    if (changed && g_wnd) SetTimer(g_wnd, kSyncPushTimer, (UINT)(sync::kDebounceSeconds * 1000), nullptr);
}

static bool syncPushDue() {
    if (!g_syncDebounce.pending) return false;
    if (!g_syncDebounce.due(now())) return false;
    g_syncDebounce.clear();
    if (g_wnd) KillTimer(g_wnd, kSyncPushTimer);
    return true;
}

// Acrylic behind the palette only. With the accent disabled DWM ignores client alpha, so off, high contrast and
// Transparency effects off keep today's opaque palette. The accent, not DWMWA_SYSTEMBACKDROP_TYPE: the system
// backdrop has no tint control and shows the search EDIT (alpha 0) as a lighter box.
// shortcut: Windows settings changes apply on Reload settings, not live; handle WM_SETTINGCHANGE if users notice.
// shortcut: builds before Windows 10 1803 have no acrylic accent and stay opaque; also SetWindowCompositionAttribute
// is undocumented, so move to the system backdrop if Windows drops it.
// shortcut: painted colours are added onto the blur, so icons wash out over bright desktops; make icon pixels
// opaque in a 32bpp back buffer if that shows.
static void applyBackdrop() {
    if (g_shotMode) return;  // shots always use the solid opaque palette background, never acrylic blur
    HIGHCONTRASTW contrast{sizeof contrast};
    bool highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contrast, &contrast, 0) &&
                        (contrast.dwFlags & HCF_HIGHCONTRASTON);
    DWORD transparency = 1, size = sizeof transparency;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &transparency, &size))
        transparency = 1;
    bool on = currency::settingEnabled(sectionSetting(L"Appearance", L"blur")) && transparency && !highContrast;
    struct Accent { int state, flags; DWORD tint; int animation; } accent{
        on ? 4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */ : 0, 0, (DWORD)theme::kBlurTint << 24 /* AABBGGRR black */, 0};
    struct Data { int attribute; void* value; SIZE_T size; } data{19 /* WCA_ACCENT_POLICY */, &accent, sizeof accent};
    using SetAttribute = BOOL(WINAPI*)(HWND, Data*);
    if (auto set = (SetAttribute)GetProcAddress(GetModuleHandleW(L"user32"), "SetWindowCompositionAttribute"))
        set(g_wnd, &data);
    COLORREF bg = on ? RGB(0, 0, 0) : kBg;
    if (bg != g_paletteBg || !g_bgBrush) {
        g_paletteBg = bg;
        if (g_bgBrush) DeleteObject(g_bgBrush);
        g_bgBrush = CreateSolidBrush(bg);
        InvalidateRect(g_wnd, nullptr, FALSE);
    }
}

static void applySettings() {
    static bool listening;
    applyBackdrop();
    g_aliases = userlists::parseAliases(settingSection(L"Aliases"));
    g_favorites = userlists::parseFavorites(settingSection(L"Favorites"));
    sys::setConfirm(sys::confirmEnabled(setting(L"confirmSystemCommands")));
    g_checkUpdates = updates::settingEnabled(setting(L"checkUpdates"));
    g_currencyOn = currency::settingEnabled(sectionSetting(L"Calculator", L"currency"));
    if (!g_currencyOn) {
        g_currencyRates = {};
        g_currencyLoaded = false;
        g_currencyOffline = false;
    }
    ai::Config aiConfig;
    ai::parseSettings(settingSection(L"AI"), aiConfig);
    ai::configure(aiConfig);
    ai::loadStoredKey(g_aiKeysPath);
    g_aiOn = ai::currentConfig().enabled;
    g_quickTransform = g_aiOn ? &quickTransformAi : nullptr;
    g_mcpOn = mcp::enabledFromSection(settingSection(L"MCP"));
    if (!g_mcpOn) {
        clearMcp();
        if (IsWindowVisible(g_wnd) && !g_screens.empty() && g_screens.back() == &kMcpScreen) hide();
    }
    auto dictationSettings = dictation::parseSettings(settingSection(L"Dictation"));
    g_dictationOn = dictationSettings.enabled;
    g_dictationLanguage = dictationSettings.language;
    if (!g_dictationOn && g_dictationSession) g_dictationSession->cancel();
    KillTimer(g_wnd, kUpdateTimer);
    if (g_checkUpdates && !g_shotMode) {
        SetTimer(g_wnd, kUpdateTimer, 3600000, nullptr);
        startUpdateCheck(true);
    }
    g_quicklinks.clear();
    for (auto& [name, target] : quicklinks::parse(settingSection(L"Quicklinks")))
        g_quicklinks.push_back({name, target, L"quicklink:" + name, match::text(name)});
    std::vector<fallbacks::Quicklink> fallbackLinks;
    fallbackLinks.reserve(g_quicklinks.size());
    for (const QuicklinkItem& q : g_quicklinks) fallbackLinks.push_back({q.id, quicklinks::hasQuery(q.target)});
    g_fallbackEntries = fallbacks::resolve(sectionSetting(L"Fallbacks", L"items"), g_aiOn, fallbackLinks);
    g_layouts = layouts::load(g_layoutsPath);
    g_rooms = rooms::loadRooms(g_roomsPath);
    if (!g_currentRoom.empty() && rooms::findByName(g_rooms, g_currentRoom) < 0) g_currentRoom.clear();
    g_roomMinimums = rooms::MinimumStore::load(g_roomMinimumsPath);
    g_windowGap = g_settingsPath.empty() ? 0 : GetPrivateProfileIntW(L"General", L"windowGap", 0, g_settingsPath.c_str());
    g_windowGap = (std::max)(0, (std::min)(64, g_windowGap));
    g_custom = customcommands::parseSection(settingSection(L"Commands"));
    if (!g_scriptsDir.empty()) customcommands::appendScripts(g_custom, g_scriptsDir);
    g_customText.clear();
    g_customText.reserve(g_custom.size());
    for (const auto& c : g_custom) g_customText.push_back(match::text(c.name));
    g_windowSizes = windowsizes::parseSection(settingSection(L"WindowSizes"));
    g_windowSizeText.clear();
    g_windowSizeText.reserve(g_windowSizes.size());
    for (const auto& w : g_windowSizes) g_windowSizeText.push_back(match::text(w.name));
    g_cameraOn = camera::enabledFromSection(settingSection(L"Camera"));
    g_clipsOn = _wcsicmp(setting(L"clipboardHistory").c_str(), L"off") != 0;  // on unless switched off
    if (!g_shotMode && g_clipsOn != listening)
        listening = g_clipsOn ? AddClipboardFormatListener(g_wnd) : !RemoveClipboardFormatListener(g_wnd);
    g_quickActionsOn = quickactions::enabled(sectionSetting(L"QuickActions", L"enabled"));
    if (!g_quickActionsOn) cancelQuickAction();

    std::wstring keywordSetting = setting(L"snippetKeywords");
    bool keywordsOn = _wcsicmp(keywordSetting.c_str(), L"1") == 0 || _wcsicmp(keywordSetting.c_str(), L"on") == 0 ||
                      _wcsicmp(keywordSetting.c_str(), L"true") == 0;
    applySnippetKeywords(keywordsOn);
    g_snippetsDirty = true;
    if (keywordsOn && g_snippetKeyHook) {
        loadSnippets();  // the hook matches keywords while no screen is open
    } else {
        std::vector<snippets::Snippet>().swap(g_snippets);
        std::vector<snippets::KeywordMatcher::Keyword>().swap(g_snippetKeywords.keywords);
    }

    g_extCommands.clear();
    if (!g_extensionsDir.empty()) {
        wchar_t extensionsSwitch[32] = L"";
        GetPrivateProfileStringW(L"Extensions", L"enabled", L"", extensionsSwitch, 32, g_settingsPath.c_str());
        bool extensionsOn = _wcsicmp(extensionsSwitch, L"1") == 0 || _wcsicmp(extensionsSwitch, L"on") == 0 ||
                            _wcsicmp(extensionsSwitch, L"true") == 0;
        if (extensionsOn) g_extCommands = extensions::scanExtensions(g_extensionsDir);
    }
    g_extCommandText.clear();
    g_extCommandText.reserve(g_extCommands.size());
    for (const auto& c : g_extCommands) g_extCommandText.push_back(match::text(c.name));

    updateWinHook(false);
    UnregisterHotKey(g_wnd, kLauncherHotkey);
    UnregisterHotKey(g_wnd, kClipboardHotkey);
    g_hotkey.clear();
    g_hotkeyNotice.clear();
    std::wstring problem, clipKey = setting(L"clipboardHotkey");
    if (g_clipsOn && !clipKey.empty() && !tryHotkey(clipKey, kClipboardHotkey)) problem = hotkeyProblem(clipKey.c_str());
    std::wstring saved = setting(L"hotkey");
    const wchar_t* text = saved.c_str();
    if (*text && !tryHotkey(text))
        problem += hotkey::winOnly(text) ? L"Could not listen for the Windows key.\n" : hotkeyProblem(text);
    // Alt+Space is usually held by Raycast or PowerToys Run; fall back so both can run side by side.
    bool fellBack = *text && g_hotkey.empty();
    if (g_hotkey.empty() && !tryHotkey(L"Alt+Space") && !tryHotkey(L"Ctrl+Alt+Space"))
        problem += L"Alt+Space and Ctrl+Alt+Space are taken by other apps, so there is no hotkey: click the tray icon to "
                   L"open NanoCast.";
    else if (fellBack)
        problem += L"Using " + g_hotkey + L" for now.";
    if (g_hotkey.empty())
        g_hotkeyNotice = L"Alt+Space and Ctrl+Alt+Space are taken by other apps. Pick another shortcut, or open "
                         L"NanoCast from the tray.";
    else if (*text && _wcsicmp(saved.c_str(), g_hotkey.c_str()) != 0)
        g_hotkeyNotice = L"\"" + saved + L"\" isn't available, so NanoCast is using " + g_hotkey + L" for now.";
    else if (!*text && _wcsicmp(g_hotkey.c_str(), L"Alt+Space") != 0)
        g_hotkeyNotice = L"Alt+Space is taken, so NanoCast is using " + g_hotkey + L".";
    applyBindings(problem);
    {
        wchar_t key[64] = L"Delete";  // default when the line is missing; an empty value turns it off
        if (!g_settingsPath.empty())
            GetPrivateProfileStringW(L"General", L"uninstallKey", L"Delete", key, 64, g_settingsPath.c_str());
        auto parsed = hotkey::parse(key);
        g_uninstallKey = parsed ? *parsed : hotkey::Hotkey{};
        if (*key && !parsed) problem += std::wstring(L"uninstallKey=") + key + L" is not a key, so it is off.\n";
    }
    bool wasSyncOn = g_syncOn;
    std::wstring wasSyncFolder = g_syncFolder;
    std::wstring syncValue = setting(L"syncEnabled");
    g_syncOn = _wcsicmp(syncValue.c_str(), L"1") == 0 || _wcsicmp(syncValue.c_str(), L"on") == 0 ||
               _wcsicmp(syncValue.c_str(), L"true") == 0;
    g_syncFolder = setting(L"syncFolder");
    while (g_syncFolder.size() > 3 && (g_syncFolder.back() == L'\\' || g_syncFolder.back() == L'/'))
        g_syncFolder.pop_back();
    if (g_shotMode) g_syncOn = false;  // one-shot render: no watchers, timers or sync traffic
    if (g_syncOn && !g_syncFolder.empty() && !g_dataDir.empty()) {
        if (g_syncId.id.empty()) g_syncId = sync::loadOrCreateIdentity(g_dataDir);
        sync::loadState(g_dataDir, g_syncState);
        if (!wasSyncOn || wasSyncFolder != g_syncFolder) {
            KillTimer(g_wnd, kSyncTimer);
            KillTimer(g_wnd, kSyncWatchTimer);
            KillTimer(g_wnd, kSyncPushTimer);
            g_syncDebounce.clear();
            g_syncWatcher.stop();
            g_syncWatchFolder.clear();
            backup::ensureDirectory(g_syncFolder + L"\\" + sync::kSubfolder);
            if (g_syncWatcher.start(g_syncFolder + L"\\" + sync::kSubfolder, g_dataDir, g_wnd, WM_SYNC_WAKE))
                g_syncWatchFolder = g_syncFolder;
            SetTimer(g_wnd, kSyncTimer, sync::kFallbackPollMs, nullptr);
            g_syncLocal = sync::scanLocal(g_dataDir);
            g_syncLocalPrimed = true;
            g_syncDebounce.note(now());
            SetTimer(g_wnd, kSyncPushTimer, (UINT)(sync::kDebounceSeconds * 1000), nullptr);
            startSyncPass(false, false);
        } else if (g_syncWatchFolder != g_syncFolder) {
            backup::ensureDirectory(g_syncFolder + L"\\" + sync::kSubfolder);
            if (g_syncWatcher.start(g_syncFolder + L"\\" + sync::kSubfolder, g_dataDir, g_wnd, WM_SYNC_WAKE))
                g_syncWatchFolder = g_syncFolder;
        }
    } else {
        g_syncWatcher.stop();
        g_syncWatchFolder.clear();
        KillTimer(g_wnd, kSyncTimer);
        KillTimer(g_wnd, kSyncWatchTimer);
        KillTimer(g_wnd, kSyncPushTimer);
        g_syncLocalPrimed = false;
        g_syncDebounce.clear();
    }
    trayIcon(NIM_MODIFY);
    bool suppressWarning = g_suppressStartupWarning;
    g_suppressStartupWarning = false;
    if (!problem.empty() && !g_shotMode && !suppressWarning)
        MessageBoxW(nullptr,
                    (problem + L"\n\nChange it with Settings or Open settings.ini in the tray menu.").c_str(),
                    L"NanoCast", MB_ICONWARNING);
}

static void importRaycastFrom(HWND owner) {
    auto outcome = raycastui::run(g_settingsPath, g_snippetsPath, g_clipsPath, g_clips, owner);
    if (outcome.cancelled) return;
    if (outcome.error.empty() || outcome.summary.settingsChanged || outcome.summary.snippetsChanged) applySettings();
    if (outcome.summary.clipboardChanged) {
        g_clipsDirty = true;
        saveClips();
    }
    if (!outcome.error.empty()) {
        MessageBoxW(owner, outcome.error.c_str(), L"NanoCast", MB_ICONERROR);
        return;
    }
    raycastui::showSummary(outcome.summary, owner);
}

static void importRaycast() { importRaycastFrom(nullptr); }

// Applies a shortcut picked in the onboarding wizard at once: validates it, writes [General] hotkey
// in place (comments and unknown keys stay), and re-registers through applySettings.
static std::wstring onboardingSetHotkey(const std::wstring& text) {
    auto key = hotkey::parse(text);
    if (!key) return L"Not a hotkey NanoCast can read.";
    auto same = [&](const std::wstring& other) {
        auto current = hotkey::parse(other);
        return current && current->mods == key->mods && current->vk == key->vk;
    };
    if (g_clipsOn && same(setting(L"clipboardHotkey"))) return L"Already used by Clipboard History.";
    if (!settingsHotkeyFree(text)) return L"That hotkey is taken by another app.";
    if (!g_settingsPath.empty()) {
        std::vector<BYTE> bytes;
        std::wstring existing;
        if (backup::readFileAll(g_settingsPath, bytes, 16u << 20)) existing = backup::decodeText(bytes);
        auto lines = backup::splitIniLines(existing);
        backup::iniSetSectionKey(lines, L"General", L"hotkey", text);
        if (!backup::writeFileTextAtomic(g_settingsPath, backup::joinIniLines(lines), true))
            return L"Couldn't write settings.ini.";
    }
    applySettings();
    if (_wcsicmp(g_hotkey.c_str(), text.c_str()) != 0) return L"That hotkey couldn't be registered.";
    return L"";
}

static std::optional<std::wstring> chooseBackupPath(bool save, std::wstring& error) {
    IFileDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog)))) {
        error = L"Couldn't open the file dialog.";
        return std::nullopt;
    }
    COMDLG_FILTERSPEC types[] = {{L"NanoCast Backup", L"*.nanocast"}};
    dialog->SetFileTypes(1, types);
    dialog->SetFileTypeIndex(1);
    dialog->SetDefaultExtension(L"nanocast");
    if (save) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t name[64];
        swprintf_s(name, L"NanoCast-%04u-%02u-%02u.nanocast", st.wYear, st.wMonth, st.wDay);
        dialog->SetFileName(name);
        dialog->SetOptions(FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    } else {
        dialog->SetOptions(FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
    }
    std::optional<std::wstring> result;
    if (SUCCEEDED(dialog->Show(g_wnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) result = path;
            CoTaskMemFree(path);
            item->Release();
        }
    }
    dialog->Release();
    return result;
}

static void exportBackup() {
    std::wstring error;
    auto path = chooseBackupPath(true, error);
    if (!path) {
        if (!error.empty()) MessageBoxW(nullptr, error.c_str(), L"Export Failed", MB_ICONERROR);
        return;
    }
    backup::ExportSummary summary;
    if (!backup::exportToFile(g_dataDir, *path, now(), summary, error)) {
        MessageBoxW(nullptr, error.c_str(), L"Export Failed", MB_ICONERROR);
        return;
    }
    std::wstring text = backup::exportSummaryText(summary);
    MessageBoxW(nullptr, text.c_str(), L"Backup Exported", MB_ICONINFORMATION);
}

static void restoreBackup() {
    std::wstring error;
    auto path = chooseBackupPath(false, error);
    if (!path) {
        if (!error.empty()) MessageBoxW(nullptr, error.c_str(), L"Restore Failed", MB_ICONERROR);
        return;
    }
    backup::PreparedRestore prepared;
    if (!backup::prepareRestoreFile(*path, prepared, error)) {
        MessageBoxW(nullptr, error.c_str(), L"Restore Failed", MB_ICONERROR);
        return;
    }
    const auto& m = prepared.manifest;
    std::wstring prompt = L"Restoring this backup will:\n\n";
    if (m.has("configuration"))
        prompt += L"• Replace settings, hotkeys, aliases and favorites.\n";
    if (m.has("quicklinks"))
        prompt += L"• Replace quicklinks (" + std::to_wstring(m.count("quicklinks")) + L").\n";
    if (m.has("customCommands"))
        prompt += L"• Replace custom commands (" + std::to_wstring(m.count("customCommands")) +
                  L"). Custom commands can run arbitrary programs.\n";
    if (m.has("clipboard"))
        prompt += L"• Merge clipboard history (" + std::to_wstring(m.count("clipboard")) + L" clips).\n";
    if (m.has("snippets"))
        prompt += L"• Merge snippets (" + std::to_wstring(m.count("snippets")) + L").\n";
    if (m.has("notes")) prompt += L"• Merge notes (" + std::to_wstring(m.count("notes")) + L").\n";
    if (m.has("learning"))
        prompt += L"• Replace launcher ranking (" + std::to_wstring(m.count("learning")) + L" records).\n";
    if (m.has("windowManagement") && m.count("windowManagement") > 0)
        prompt += L"• Window layouts, rooms and sizes aren't supported on Windows and will be skipped.\n";
    prompt += L"\nYour current files will first be copied to %APPDATA%\\NanoCast\\backups\\<timestamp>\\.\n\nContinue?";
    if (MessageBoxW(nullptr, prompt.c_str(), L"Restore Backup", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
    backup::ImportSummary summary;
    std::wstring backupDir;
    if (!backup::applyRestoreDisk(g_dataDir, prepared, summary, now(), backupDir, error)) {
        MessageBoxW(nullptr, error.c_str(), L"Restore Failed", MB_ICONERROR);
        return;
    }
    applySettings();
    g_visits = ranking::load(g_rankingPath, now());
    loadClips();
    g_snippetsDirty = true;
    std::wstring text = backup::restoreSummaryText(summary);
    if (!backupDir.empty()) text += L"\n\nPrevious files were copied to:\n" + backupDir;
    MessageBoxW(nullptr, text.c_str(), L"Backup Restored", MB_ICONINFORMATION);
}

static void setSyncFolder() {
    if (g_settingsPath.empty()) return;
    auto chosen = settingsui::chooseFolder(g_wnd);
    if (!chosen) return;
    std::vector<BYTE> bytes;
    std::wstring existing;
    if (backup::readFileAll(g_settingsPath, bytes, 16u << 20)) existing = backup::decodeText(bytes);
    auto lines = backup::splitIniLines(existing);
    backup::iniSetGeneralKey(lines, L"syncFolder", *chosen);
    backup::iniSetGeneralKey(lines, L"syncEnabled", L"1");
    if (!backup::writeFileTextAtomic(g_settingsPath, backup::joinIniLines(lines), true)) {
        MessageBoxW(nullptr, L"Couldn't write settings.ini.", L"NanoCast", MB_ICONERROR);
        return;
    }
    applySettings();
}

static void startSyncPass(bool push, bool manual) {
    if (!g_syncOn || g_syncFolder.empty() || !g_wnd) return;
    if (g_syncBusy.exchange(true)) return;
    std::wstring folder = g_syncFolder, dataDir = g_dataDir;
    sync::Identity identity = g_syncId;
    sync::State state = g_syncState;
    std::thread([folder, dataDir, identity, state, push, manual]() mutable {
        auto* done = new SyncDone;
        done->pushRequested = push;
        done->manual = manual;
        double t = now();
        sync::pull(dataDir, folder, t, identity, state, done->pull);
        if (push && !sync::push(dataDir, folder, NANOCAST_VERSION_STR, t, identity, state, done->push)) {
            state.lastError = done->push.error;
            sync::saveState(dataDir, state);
        }
        done->state = std::move(state);
        if (!PostMessageW(g_wnd, WM_SYNC_DONE, 0, (LPARAM)done)) {
            delete done;
            g_syncBusy.store(false);
        }
    }).detach();
}

static void syncNow() {
    if (!g_syncOn || g_syncFolder.empty()) {
        MessageBoxW(nullptr, L"Sync is off. Choose Set Sync Folder from the launcher first.", L"Sync",
                    MB_ICONINFORMATION);
        return;
    }
    if (g_syncBusy.load()) {
        MessageBoxW(nullptr, L"Sync is already running.", L"Sync", MB_ICONINFORMATION);
        return;
    }
    g_syncLocal = sync::scanLocal(g_dataDir);
    g_syncLocalPrimed = true;
    g_syncDebounce.clear();
    KillTimer(g_wnd, kSyncPushTimer);
    startSyncPass(true, true);
}

static void syncCompute(const std::wstring&, const match::SearchText&, std::vector<Row>& out) {
    if (g_syncId.id.empty() && !g_dataDir.empty()) {
        g_syncId = sync::loadOrCreateIdentity(g_dataDir);
        sync::loadState(g_dataDir, g_syncState);
    }
    g_syncRows = sync::statusRows(g_syncState, g_syncId, g_syncFolder, g_syncOn);
    for (int i = 0; i < (int)g_syncRows.size(); ++i) out.push_back({Row::Kind::Sync, i});
}

static void syncDescribe(const Row& row, RowView& view) {
    view.title.clear();
    view.detail.clear();
    view.icon = nullptr;
    view.lead = nullptr;
    if (row.kind != Row::Kind::Sync || row.index < 0 || row.index >= (int)g_syncRows.size()) return;
    view.title = g_syncRows[row.index].title;
    view.detail = g_syncRows[row.index].detail;
}

static void syncActivate(const Row&, bool) {}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbarCreated) {  // Explorer restarted and dropped our tray icon
        trayIcon(NIM_ADD);
        return 0;
    }
    switch (m) {
    case WM_HOTKEY: {
        if (w >= (WPARAM)kFirstBindingHotkey) return fireBinding((int)w - kFirstBindingHotkey), 0;
        const Screen* screen = w == kClipboardHotkey ? &kClipboardScreen : &kAppsScreen;
        bool direct = w == kClipboardHotkey;
        IsWindowVisible(h) && !g_screens.empty() && g_screens.back() == screen ? hide() : show(screen, direct);
        return 0;
    }
    case WM_CLIPBOARDUPDATE:
        captureClipboard();
        return 0;
    case WM_COPYDATA: {
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(l);
        if (data && data->dwData == kLinkCopyData && data->lpData && data->cbData >= sizeof(wchar_t) &&
            static_cast<size_t>(data->cbData) <= deeplink::kMaxLength * sizeof(wchar_t)) {
            std::wstring url(static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t));
            url.resize(wcsnlen(url.c_str(), url.size()));
            openLink(url);
            return TRUE;
        }
        return FALSE;
    }
    case WM_TIMER:
        if (w == kSaveTimer) saveClips(true);
        if (w == kRetryTimer) {
            KillTimer(h, kRetryTimer);
            captureClipboard();
        }
        if (w == kClipRestoreTimer) finishClipboardRestore();
        if (w == kSnippetTimer) {
            KillTimer(h, kSnippetTimer);
            int index = g_snippetPending;
            size_t deletes = g_snippetPendingDelete;
            HWND target = g_snippetTarget;
            g_snippetPending = -1;
            HWND foreground = nullptr, focus = nullptr;
            DWORD threadId = 0;
            if (index >= 0 && index < (int)g_snippets.size() && IsWindow(target) &&
                !foregroundBlocked(foreground, focus, threadId) && foreground == target) {
                std::wstring currentClipboard;
                std::vector<std::wstring> clipTexts;
                auto ctx = snippetContext(currentClipboard, clipTexts);
                auto expanded = snippets::expand(g_snippets[index], ctx);
                int arrows =
                    expanded.cursorOffsetFromEnd ? (int)(std::min)(*expanded.cursorOffsetFromEnd, (size_t)200) : 0;
                copyForPaste(expanded.text, true);
                pasteInto(target, arrows, (int)(std::min)(deletes, (size_t)256));
            }
        }
        if (w == kLayoutTimer) tickLayoutPending();
        if (w == kQuickTimer) tickQuickAction();
        if (w == kFilesTimer) {
            KillTimer(h, kFilesTimer);
            if (!g_screens.empty() && g_screens.back() == &kFilesScreen && filesearch::wantsSearch(g_fileQuery)) {
                uint64_t generation = g_fileGeneration.load();
                std::wstring query = g_fileQuery, profile = g_home;
                std::thread([query, profile, generation] {
                    auto* done = new FileQueryDone;
                    done->generation = generation;
                    done->hits = filesearch::queryIndex(query, profile).hits;
                    if (g_fileGeneration.load() != generation || !PostMessageW(g_wnd, WM_FILES_DONE, 0, (LPARAM)done))
                        delete done;
                }).detach();
            }
        }
        if (w == kUpdateTimer) startUpdateCheck(true);
        if (w == kSyncWatchTimer) {
            KillTimer(h, kSyncWatchTimer);
            if (!g_syncOn || g_syncFolder.empty()) return 0;
            if (g_syncBusy.load()) {
                SetTimer(h, kSyncWatchTimer, 2000, nullptr);  // retry once the current sync pass finishes
                return 0;
            }
            syncLocalTick();
            startSyncPass(syncPushDue(), false);
            return 0;
        }
        if (w == kSyncPushTimer) {
            KillTimer(h, kSyncPushTimer);
            if (!g_syncOn || g_syncFolder.empty()) return 0;
            if (g_syncBusy.load()) {
                if (g_syncDebounce.pending) SetTimer(h, kSyncPushTimer, 5000, nullptr);
                return 0;
            }
            syncLocalTick();
            if (syncPushDue()) startSyncPass(true, false);
            return 0;
        }
        if (w == kSyncTimer) {
            if (!g_syncOn || g_syncFolder.empty()) return 0;
            if (g_syncBusy.load()) return 0;
            syncLocalTick();
            bool push = syncPushDue();
            startSyncPass(push, false);
            return 0;
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && !g_shotMode) hide();
        return 0;
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE && !g_switchingScreen) {
            HWND changed = (HWND)l;
            if (g_formField >= 0 && g_formField < (int)g_ext.view.fields.size() && !g_screens.empty() &&
                g_screens.back() == &kExtensionScreen && changed == (g_editArea ? g_editArea : g_edit)) {
                std::wstring text = editText(changed);
                const extensions::FormField& field = g_ext.view.fields[(size_t)g_formField];
                if (field.type == L"textarea") text = extensions::normalizeNewlines(text);
                if (!field.handler.empty())
                    g_ext.host.send(extensions::requestAction(
                        field.handler, "[" + extensions::jsonQuote(raycastimport::toUtf8(text)) + "]"));
                return 0;
            }
            refilter();
        }
        if (LOWORD(w) == 2) DestroyWindow(h);  // tray "Quit"
        if (LOWORD(w) == 3) setStartAtLogin(!startsAtLogin());
        if (LOWORD(w) == 4) ShellExecuteW(nullptr, L"open", g_settingsPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (LOWORD(w) == 5) applySettings();
        if (LOWORD(w) == 6) {  // tray "Clear clipboard history": erased from disk at once, not on the save timer
            g_clips.clear();  // pinned entries survive, as upstream's clearAll keeps them
            g_clipsDirty = true;
            saveClips();
        }
        if (LOWORD(w) == 7) checkForUpdates();
        if (LOWORD(w) == 8) settingsui::open();
        if (LOWORD(w) == 9) onboardingui::open();
        return 0;
    case WM_APPS_INDEXED: {
        auto apps = (std::vector<App>*)l;
        bool changed = apps->size() != g_apps.size();
        for (size_t i = 0; !changed && i < apps->size(); ++i)
            if ((*apps)[i].id != g_apps[i].id || (*apps)[i].name != g_apps[i].name) changed = true;
        if (changed) g_apps = std::move(*apps);
        delete apps;
        g_indexing = false;
        g_lastIndexedMs = GetTickCount64();
        if (changed && IsWindowVisible(h) && !g_screens.empty() && g_screens.back() == &kAppsScreen) refilter();
        if (!g_pendingLink.empty()) {
            std::wstring link = std::move(g_pendingLink);
            g_pendingLink.clear();
            openLink(link);
        }
        return 0;
    }
    case WM_ICON_READY: {
        auto* ready = (IconReady*)l;
        if (ready) {
            auto& pending = ready->isFile ? g_fileIconsPending : g_iconsPending;
            pending.erase(ready->key);
            uint64_t curGen = ready->isFile ? g_fileIconGen.load() : g_iconGen.load();
            if (ready->generation == curGen) {
                auto& cache = ready->isFile ? g_fileIcons : g_icons;
                if (ready->isFile && cache.size() >= 64) {  // keep file icons from accumulating across searches
                    for (auto& [k, b] : cache) if (b) DeleteObject(b);
                    cache.clear();
                }
                if (auto it = cache.find(ready->key); it != cache.end() && it->second) DeleteObject(it->second);
                cache[ready->key] = ready->bmp;
                if (IsWindowVisible(h)) InvalidateRect(h, nullptr, FALSE);
            } else if (ready->bmp) {
                DeleteObject(ready->bmp);
            }
            delete ready;
        }
        return 0;
    }
    case WM_FILES_DONE: {
        auto* done = (FileQueryDone*)l;
        if (done->generation == g_fileGeneration.load() && !g_screens.empty() && g_screens.back() == &kFilesScreen) {
            clearFileIcons();
            g_files = std::move(done->hits);
            g_filesPending = false;
            g_rows.clear();
            for (int i = 0; i < (int)g_files.size(); ++i) g_rows.push_back({Row::Kind::File, i});
            g_sel = 0;
            g_scroll = 0;
            layout();
        }
        delete done;
        return 0;
    }
    case WM_WEATHER_DONE: {
        auto* done = (WeatherDone*)l;
        const ULONGLONG ttl = done->current.conditions.empty() ? kWeatherFailureTtlMs : kWeatherSuccessTtlMs;
        if (g_weatherCache.size() >= kWeatherCacheLimit) g_weatherCache.clear();
        g_weatherCache[done->key] = WeatherEntry{std::move(done->current), GetTickCount64() + ttl};
        delete done;
        g_weatherBusy = false;
        if (IsWindowVisible(h) && !g_screens.empty() && g_screens.back() == &kAppsScreen && weather::matches(g_query))
            refilter();
        return 0;
    }
    case WM_CURRENCY_DONE: {
        auto* done = (CurrencyFetchDone*)l;
        g_currencyBusy = false;
        if (g_currencyOn) {
            if (done->ok) {
                g_currencyRates = std::move(done->rates);
                g_currencyRates.checked = done->now;
                g_currencyOffline = false;
            } else {
                g_currencyRates.checked = done->now;
                g_currencyOffline = true;
            }
            writeCurrencyCache(g_currencyPath, g_currencyRates);
            if (IsWindowVisible(h) && !g_screens.empty() && g_screens.back() == &kAppsScreen) refilter();
        }
        delete done;
        return 0;
    }
    case WM_UPDATE_CHECKED: {
        auto* done = (UpdateCheckDone*)l;
        g_updateBusy = false;
        if (!done->automatic) {
            if (!done->answered) {
                MessageBoxW(nullptr, L"NanoCast could not reach GitHub to check for updates.", L"NanoCast",
                            MB_ICONWARNING);
            } else if (!done->newer) {
                MessageBoxW(nullptr,
                            (L"NanoCast " + updates::widen(NANOCAST_VERSION_STR) + L" is up to date.").c_str(),
                            L"NanoCast", MB_ICONINFORMATION);
            } else {
                bool msi = updates::isMsiInstall(currentExePath(), localAppDataPath());
                if (!g_stagedVersion.empty() && updates::releaseAlreadyStaged(g_stagedVersion, msi, done->release)) {
                    promptStagedUpdate();
                } else {
                    std::wstring text = L"NanoCast " + done->release.versionText + L" is available (you have " +
                                        updates::widen(NANOCAST_VERSION_STR) + L").\n\nInstall it now?";
                    if (MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_YESNO | MB_ICONINFORMATION) == IDYES)
                        beginInstall(done->release, false);
                }
            }
        } else if (g_checkUpdates && done->answered && done->newer && g_stagedVersion.empty()) {
            beginInstall(done->release, true);
        }
        delete done;
        return 0;
    }
    case WM_UPDATE_INSTALLED: {
        auto* done = (UpdateInstallDone*)l;
        g_updateBusy = false;
        g_updateInstalling = false;
        if (done->automatic) {
            if (done->ok) {
                g_stagedVersion = done->version;
                if (done->msi) {
                    g_pendingMsiPath = std::move(done->msiPath);
                    updates::writeMarker(updates::pendingMsiMarkerPath(g_updateDir), g_stagedVersion);
                    if (g_updateNotified != done->version) {
                        g_updateNotified = done->version;
                        trayBalloon(updates::kUpdateReadyTitle, updates::autoMsiBalloonText(done->version));
                    }
                } else if (g_updateNotified != done->version) {
                    g_updateNotified = done->version;
                    trayBalloon(updates::kUpdateReadyTitle, updates::autoPortableBalloonText(done->version));
                }
            }
            delete done;
            return 0;
        }
        if (done->ok) g_stagedVersion = done->version;
        if (done->ok && done->msi) {
            g_pendingMsiPath = std::move(done->msiPath);
            updates::writeMarker(updates::pendingMsiMarkerPath(g_updateDir), g_stagedVersion);
            DestroyWindow(h);  // run msiexec after the process and its single-instance mutex are gone
            delete done;
            return 0;
        }
        if (done->ok) {
            std::wstring text = L"NanoCast " + done->version +
                                L" is installed. The new version starts the next time you open NanoCast.\n\nRestart "
                                L"now?";
            if (MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
                g_restartAfterExit = true;
                DestroyWindow(h);
            }
        } else if (done->needsPage) {
            std::wstring text =
                L"NanoCast could not install the update.\n\n" + done->error + L"\n\nOpening the release page instead.";
            MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_ICONWARNING);
            ShellExecuteW(nullptr, L"open", done->releasePage.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            std::wstring text = L"The update failed.\n\n" + done->error;
            MessageBoxW(nullptr, text.c_str(), L"NanoCast", MB_ICONERROR);
        }
        delete done;
        return 0;
    }
    case WM_MENU_DONE: {
        auto* done = (MenuWalkDone*)l;
        if (done->generation == g_menuGeneration.load() && !g_screens.empty() && g_screens.back() == &kMenuScreen) {
            g_menuReading = false;
            g_menuDone = true;
            g_menuHasMenuBar = done->hasMenuBar;
            g_menuItems = std::move(done->items);
            refilter();
        }
        delete done;
        return 0;
    }
    case WM_CALENDAR_DONE: {
        auto* done = (CalendarDone*)l;
        if (done->generation == g_calendarGeneration.load() && !g_screens.empty() &&
            g_screens.back() == &kCalendarScreen) {
            g_calendarLoading = false;
            g_calendarLoaded = true;
            g_calendarAvailable = done->result.hasCalendar;
            g_calendarEvents = std::move(done->result.events);
            g_calendarNotice = std::move(done->result.notice);
            if (IsWindowVisible(h)) refilter();
        }
        delete done;
        return 0;
    }
    case WM_EXT_EVENT: {
        auto* raw = (std::string*)l;
        extensions::Event event;
        bool parsed = extensions::parseEvent(*raw, event);
        delete raw;
        if (!parsed) return 0;
        switch (event.type) {
        case extensions::Event::Type::Render: {
            int prevSel = g_sel;
            bool keepForm = g_formField >= 0 && g_ext.view.kind == extensions::RenderView::Kind::Form;
            g_ext.onRender(event.tree);
            if (g_formField >= 0 &&
                (g_ext.view.kind != extensions::RenderView::Kind::Form ||
                 g_formField >= (int)g_ext.view.fields.size()))
                stopFormEdit();
            if (IsWindowVisible(h) && !g_screens.empty() && g_screens.back() == &kExtensionScreen) refilter();
            if (keepForm && g_ext.view.kind == extensions::RenderView::Kind::Form && g_sel != prevSel && g_sel == 0 &&
                prevSel < (int)g_rows.size()) {
                g_sel = prevSel;
                layout();
            }
            break;
        }
        case extensions::Event::Type::Toast:
            if (!event.title.empty() || !event.message.empty())
                trayBalloon(event.title.empty() ? L"Extension" : event.title, event.message);
            break;
        case extensions::Event::Type::ClipboardCopy:
            copyText(event.text);
            break;
        case extensions::Event::Type::ClipboardPaste:
            pasteText(event.text, false);
            break;
        case extensions::Event::Type::Open:
            if (!event.url.empty()) ShellExecuteW(nullptr, L"open", event.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            hide();
            break;
        case extensions::Event::Type::Close:
            hide();
            break;
        case extensions::Event::Type::Error:
            g_ext.onError(event.message);
            if (!g_screens.empty() && g_screens.back() == &kExtensionScreen) {
                if (IsWindowVisible(h)) refilter();
            } else {
                trayBalloon(L"Extension error", event.message);
            }
            break;
        case extensions::Event::Type::Done:
            stopFormEdit();
            g_ext.close();
            break;
        case extensions::Event::Type::Log:
        case extensions::Event::Type::Unknown:
            break;
        }
        return 0;
    }
    case WM_QUICK_DONE: {
        auto* done = (QuickDone*)l;
        if (done->generation != g_quickGeneration) {
            delete done;
            return 0;
        }
        const quickactions::Action* action = g_quickAction;
        g_quickAction = nullptr;
        if (!done->ok) {
            g_quickBusy = false;
            g_quickPanel.close();
            std::wstring().swap(g_quickResult);
            if (action)
                MessageBoxW(nullptr, done->result.empty() ? L"The quick action failed." : done->result.c_str(),
                            L"NanoCast", MB_ICONWARNING);
        } else if (action && g_quickActionsOn) {
            deliverQuick(*action, done->result);
        } else {
            g_quickBusy = false;
        }
        delete done;
        return 0;
    }
    case WM_SCRIPT_DONE: {
        auto* done = (ScriptDone*)l;
        if (done->generation == g_scriptGen.load()) {
            g_scriptLines = std::move(done->lines);
            g_scriptTitle = std::move(done->title);
            show(&kScriptOutputScreen, true);
        }
        delete done;
        return 0;
    }
    case WM_SYNC_DONE: {
        auto* done = (SyncDone*)l;
        g_syncBusy.store(false);
        g_syncState = std::move(done->state);
        if (g_forgetSyncedClips) forgetSyncedClips();
        if (done->pushRequested && !done->push.ok) {  // often a file in use: try again in a minute
            g_syncDebounce.note(now());
            SetTimer(h, kSyncPushTimer, (UINT)(sync::kDebounceSeconds * 1000), nullptr);
        }
        if (done->pull.changed) {
            applySettings();
            g_snippetsDirty = true;
            if (done->pull.clipsChanged) {
                loadClips();
            }
            g_noteCache.clear();
        }
        syncLocalTick();
        if (g_syncOn && !g_syncFolder.empty() && !g_syncBusy.load() && syncPushDue()) startSyncPass(true, false);
        if (done->manual) {
            std::wstring report = sync::statusText(g_syncState, g_syncId, g_syncFolder, g_syncOn);
            if (!done->pull.error.empty()) report += L"\n\nPull: " + done->pull.error;
            else
                report += L"\n\nApplied " + std::to_wstring(done->pull.mergedItems) + L" change(s) from " +
                          std::to_wstring(done->pull.peersApplied) + L" peer file(s).";
            if (done->pushRequested) {
                if (!done->push.ok && !done->push.error.empty()) report += L"\nPush: " + done->push.error;
                else report += std::wstring(L"\n") + (done->push.written ? L"Pushed a new sync file." : L"Sync file unchanged.");
            }
            MessageBoxW(nullptr, report.c_str(), L"Sync", MB_ICONINFORMATION);
        }
        delete done;
        return 0;
    }
    case WM_SYNC_WAKE:
        if (!g_syncOn || g_syncFolder.empty()) return 0;
        if (w == 0) {
            SetTimer(h, kSyncWatchTimer, kSyncFolderDebounceMs, nullptr);  // reset on bursts of cloud-client writes
        } else {
            if (!g_syncBusy.load()) syncLocalTick();
        }
        return 0;
    case WM_AI_DELTA: {
        auto* msg = (quickai::DeltaMsg*)l;
        if (msg) {
            if (quickai::onDelta(g_quickAI, msg->generation, msg->text) && IsWindowVisible(h) && !g_screens.empty() &&
                g_screens.back() == &kQuickAIScreen)
                refilter();
            delete msg;
        }
        return 0;
    }
    case WM_AI_DONE: {
        auto* msg = (quickai::DoneMsg*)l;
        if (msg) {
            if (quickai::onDone(g_quickAI, msg->generation, msg->error) && IsWindowVisible(h) && !g_screens.empty() &&
                g_screens.back() == &kQuickAIScreen)
                refilter();
            delete msg;
        }
        return 0;
    }
    case WM_MCP_DONE: {
        auto* done = (McpConnectDone*)l;
        if (done->generation == g_mcpGeneration.load() && !g_screens.empty() &&
            g_screens.back() == &kMcpScreen) {
            g_mcpConnecting = false;
            if (done->client) {
                g_mcpClient = std::move(done->client);
                g_mcpTools = std::move(done->tools);
                g_mcpToolsView = true;
                std::wstring().swap(g_mcpError);
            } else {
                g_mcpToolsView = false;
                g_mcpError = std::move(done->error);
                if (g_mcpError.empty()) g_mcpError = L"The server could not connect.";
            }
            if (IsWindowVisible(h)) refilter();
        }
        delete done;  // closes a connection whose screen already closed
        return 0;
    }
    case WM_DICTATION_UPDATE:
        updateDictationPanel();
        return 0;
    case WM_DICTATION_DONE: {
        auto* done = reinterpret_cast<dictationsource::Done*>(l);
        g_dictationSession.reset();
        g_dictationPanel.close();
        HWND target = g_dictationTarget;
        g_dictationTarget = nullptr;
        if (done) {
            if (done->error == dictation::Error::None) {
                if (!done->text.empty()) {
                    if (IsWindow(target)) SetForegroundWindow(target);
                    copyForPaste(done->text, true);
                    pasteInto(target, 0);
                } else {
                    if (IsWindow(target)) SetForegroundWindow(target);
                    MessageBoxW(nullptr, L"No speech was recorded.", L"NanoCast", MB_ICONINFORMATION);
                }
            } else if (done->error != dictation::Error::Cancelled) {
                if (IsWindow(target)) SetForegroundWindow(target);
                MessageBoxW(nullptr, dictation::message(done->error).c_str(), L"NanoCast", MB_ICONWARNING);
            } else if (IsWindow(target)) {
                SetForegroundWindow(target);
            }
            delete done;
        }
        return 0;
    }
    case WM_TRAY:
        if (l == WM_LBUTTONUP) show(&kAppsScreen, false);
        if (l == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING | (startsAtLogin() ? MF_CHECKED : 0), 3, L"Start at login");
            AppendMenuW(menu, MF_STRING | (g_clips.hasUnpinned() ? 0 : MF_GRAYED), 6, L"Clear clipboard history");
            AppendMenuW(menu, MF_STRING, 8, L"Settings...");
            AppendMenuW(menu, MF_STRING, 9, L"Welcome to NanoCast");
            AppendMenuW(menu, MF_STRING | (g_settingsPath.empty() ? MF_GRAYED : 0), 4, L"Open settings.ini");
            AppendMenuW(menu, MF_STRING, 5, L"Reload settings");
            AppendMenuW(menu, MF_STRING, 7, L"Check for Updates");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 2, L"Quit NanoCast");
            POINT p;
            GetCursorPos(&p);
            SetForegroundWindow(h);
            TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr);
            DestroyMenu(menu);
        }
        return 0;
    case WM_MOUSEMOVE: {
        if (!g_trackingMouse) {
            TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, h, 0};
            g_trackingMouse = TrackMouseEvent(&track) != FALSE;
        }
        int row = -1;
        if (g_gridActive) {
            row = gridHitRow(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        } else {
            listview::Slot slots[2 * kMaxRows];
            int content = 0;
            int count = makeSlots(slots, barHeight() + S(kPad), content);
            row = listview::hitSlot(slots, count, GET_Y_LPARAM(l));
        }
        if (row != g_hover) {
            g_hover = row;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_trackingMouse = false;
        if (g_hover >= 0) {
            g_hover = -1;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        int row = -1;
        if (g_gridActive) {
            row = gridHitRow(GET_X_LPARAM(l), GET_Y_LPARAM(l));
        } else {
            listview::Slot slots[2 * kMaxRows];
            int content = 0;
            int count = makeSlots(slots, barHeight() + S(kPad), content);
            row = listview::hitSlot(slots, count, GET_Y_LPARAM(l));
        }
        if (row >= 0 && row < (int)g_rows.size() && !g_screens.empty()) g_screens.back()->activate(g_rows[row], false);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        if (delta) scrollList(delta > 0 ? -kScrollRows : kScrollRows);
        return 0;
    }
    case WM_DPICHANGED:
        if (!g_shotMode) applyDpi(HIWORD(w));
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, kText);
        SetBkColor((HDC)w, g_paletteBg);
        return (LRESULT)g_bgBrush;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            if (!g_backDc) g_backDc = CreateCompatibleDC(dc);
            if (g_backDc && (!g_backBmp || rc.right != g_backW || rc.bottom != g_backH)) {
                if (g_backBmp) {
                    if (g_backOld) SelectObject(g_backDc, g_backOld);
                    DeleteObject(g_backBmp);
                    g_backBmp = nullptr;
                    g_backOld = nullptr;
                }
                g_backBmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
                if (g_backBmp) {
                    g_backOld = SelectObject(g_backDc, g_backBmp);
                    g_backW = rc.right;
                    g_backH = rc.bottom;
                }
            }
            if (g_backDc && g_backBmp) {
                paint(g_backDc, rc);
                BitBlt(dc, 0, 0, rc.right, rc.bottom, g_backDc, 0, 0, SRCCOPY);
            } else {
                paint(dc, rc);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ENDSESSION:  // sign-out and shutdown end the process without WM_DESTROY
        if (w) {
            if (!g_roomLedger.entries.empty()) rooms::restoreLedger(g_roomLedger, g_roomLedgerPath);
            cancelQuickAction();
            finishClipboardRestore();
            saveClips();
            notesui::flush();
        }
        return 0;
    case WM_DESTROY:
        g_winCapture = nullptr;
        updateWinHook(false);
        if (!g_shotMode && !g_roomLedger.entries.empty()) rooms::restoreLedger(g_roomLedger, g_roomLedgerPath);
        g_syncWatcher.stop();
        g_ext.close();
        if (g_dictationSession) g_dictationSession->cancel();
        g_dictationPanel.close();
        if (g_snippetKeyHook) UnhookWindowsHookEx(g_snippetKeyHook);
        if (g_snippetMouseHook) UnhookWindowsHookEx(g_snippetMouseHook);
        cancelQuickAction();
        finishClipboardRestore();
        if (!g_shotMode) {
            saveClips();  // a copy from the last two seconds is still only in memory
            notesui::flush();
        }
        clearMcp();
        clearIcons();
        clearClipThumbnails();
        releaseBackBuffer();
        if (g_bgBrush) DeleteObject(g_bgBrush);
        if (g_divPen) DeleteObject(g_divPen);
        if (g_borderPen) DeleteObject(g_borderPen);
        for (HFONT f : {g_barFont, g_rowFont, g_subFont, g_smallFont, g_iconFont, g_keyIconFont, g_emptyIconFont, g_boldFont, g_codeFont, g_footerFont, g_answerFont})
            if (f) DeleteObject(f);
        if (g_logo) DestroyIcon(g_logo);
        trayIcon(NIM_DELETE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- Headless screenshot mode: --shot/--snap/--list-scenes/--scene/--tree/--settle/--dpi/--scale ----

static void shotOutput(const std::wstring& text, bool err) {
    HANDLE handle = GetStdHandle(err ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    bool closeHandle = false;
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            handle = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (handle == INVALID_HANDLE_VALUE) handle = nullptr;
            else closeHandle = true;
        } else {
            handle = nullptr;
        }
    }
    if (!handle) return;
    DWORD mode = 0;
    if (GetConsoleMode(handle, &mode)) {
        DWORD written = 0;
        WriteConsoleW(handle, text.c_str(), (DWORD)text.size(), &written, nullptr);
    } else {
        int needed = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
        if (needed > 0) {
            std::string utf8((size_t)needed, '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), utf8.data(), needed, nullptr, nullptr);
            DWORD written = 0;
            WriteFile(handle, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
        }
    }
    if (closeHandle) CloseHandle(handle);
}

static void shotPump(int milliseconds) {
    ULONGLONG end = GetTickCount64() + (milliseconds > 0 ? (ULONGLONG)milliseconds : 0);
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (GetTickCount64() >= end) break;
        Sleep(5);
    }
}

template <class F>
static bool shotWaitUntil(F done, int timeoutMs) {
    ULONGLONG end = GetTickCount64() + (ULONGLONG)timeoutMs;
    for (;;) {
        shotPump(0);
        if (done()) return true;
        if (GetTickCount64() >= end) return false;
        shotPump(10);
    }
}

static bool shotIconsSettled() {
    if (!g_iconsPending.empty() || !g_fileIconsPending.empty()) return false;
    std::lock_guard<std::mutex> lock(g_iconMu);
    return g_iconQueue.empty() && !g_iconWorkerRunning;
}

static bool shotWaitIcons(int timeoutMs) {
    return shotWaitUntil([] { return shotIconsSettled(); }, timeoutMs);
}

struct ShotSurface {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    void* bits = nullptr;
    int width = 0, height = 0;

    bool create(int w, int h) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;  // top-down rows
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr);
        bmp = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!bmp || !bits) {
            destroy();
            return false;
        }
        dc = CreateCompatibleDC(nullptr);
        if (!dc) {
            destroy();
            return false;
        }
        old = SelectObject(dc, bmp);
        width = w;
        height = h;
        return true;
    }

    void destroy() {
        if (dc) {
            if (old) SelectObject(dc, old);
            DeleteDC(dc);
            dc = nullptr;
            old = nullptr;
        }
        if (bmp) {
            DeleteObject(bmp);
            bmp = nullptr;
        }
        bits = nullptr;
        width = height = 0;
    }
};

static int runOnboardingShot() {
    UINT dpi = g_shotOpts.dpi ? g_shotOpts.dpi : 96;
    onboardingui::View view = onboardingui::sceneView(g_shotOpts.sceneName);
    int width = 0, height = 0;
    onboardingui::sceneSize(dpi, width, height);
    ShotSurface surface;
    if (!surface.create(width, height)) {
        shotOutput(L"nanocast: could not allocate the offscreen screenshot bitmap\n", true);
        return 1;
    }
    onboardingui::paintScene(surface.dc, width, height, dpi, view);
    std::wstring error;
    bool ok = true;
    if (!g_shotOpts.treePath.empty()) {
        std::string json = onboardingui::sceneTree(g_shotOpts.sceneName, width, height, dpi, view);
        if (!shot::writeBytes(g_shotOpts.treePath, json.data(), json.size(), error)) {
            shotOutput(L"nanocast: " + error + L"\n", true);
            ok = false;
        }
    }
    if (ok && !g_shotOpts.outPath.empty()) {
        if (!shot::savePng(g_shotOpts.outPath, (UINT)width, (UINT)height, surface.bits, error)) {
            shotOutput(L"nanocast: could not save \"" + g_shotOpts.outPath + L"\": " + error + L"\n", true);
            ok = false;
        }
    }
    surface.destroy();
    return ok ? 0 : 1;
}

static const wchar_t* shotRowKindName(Row::Kind kind) {
    switch (kind) {
    case Row::Kind::App: return L"App";
    case Row::Kind::Command: return L"Command";
    case Row::Kind::Answer: return L"Answer";
    case Row::Kind::Clip: return L"Clip";
    case Row::Kind::Quicklink: return L"Quicklink";
    case Row::Kind::Window: return L"Window";
    case Row::Kind::Custom: return L"Custom";
    case Row::Kind::Emoji: return L"Emoji";
    case Row::Kind::File: return L"File";
    case Row::Kind::Snippet: return L"Snippet";
    case Row::Kind::Layout: return L"Layout";
    case Row::Kind::Room: return L"Room";
    case Row::Kind::RoomPick: return L"RoomPick";
    case Row::Kind::Menu: return L"Menu";
    case Row::Kind::Calendar: return L"Calendar";
    case Row::Kind::Note: return L"Note";
    case Row::Kind::Dictionary: return L"Dictionary";
    case Row::Kind::ExtensionCommand: return L"ExtensionCommand";
    case Row::Kind::Extension: return L"Extension";
    case Row::Kind::QuickAI: return L"QuickAI";
    case Row::Kind::Mcp: return L"Mcp";
    case Row::Kind::Sync: return L"Sync";
    case Row::Kind::WindowSize: return L"WindowSize";
    case Row::Kind::ScriptOutput: return L"ScriptOutput";
    }
    return L"Row";
}

static void shotBuildTree(std::string& out, const RECT& palette, const shot::PopoverGeometry* popover,
                          const std::wstring& popTitle, const std::vector<actionmenu::Entry>& popEntries) {
    auto addStr = [](std::string& s, std::wstring_view value) {
        s += '"';
        s += shot::escapeJson(value);
        s += '"';
    };
    auto addBool = [](std::string& s, bool value) { s += value ? "true" : "false"; };
    auto addRect = [](std::string& s, const RECT& r) {
        s += '[';
        s += std::to_string(r.left) + "," + std::to_string(r.top) + "," + std::to_string(r.right) + "," +
             std::to_string(r.bottom);
        s += ']';
    };
    auto join = [](const std::vector<std::string>& items) {
        std::string s;
        for (size_t i = 0; i < items.size(); ++i) {
            if (i) s += ',';
            s += items[i];
        }
        return s;
    };

    std::wstring query = editText(g_edit);
    std::wstring scene = g_shotOpts.sceneName.empty() ? L"custom" : g_shotOpts.sceneName;
    std::wstring cue = !g_screens.empty() && g_screens.back() ? g_screens.back()->cue : L"";
    int barBottom = barHeight();
    int footerTop = palette.bottom - S(kFooter);
    std::vector<std::string> elements;

    {
        std::string e = "{\"role\":\"search\",\"key\":\"palette.search\",\"text\":";
        addStr(e, query);
        e += ",\"placeholder\":";
        addStr(e, cue);
        e += ",\"rect\":";
        addRect(e, RECT{0, 0, palette.right, barBottom});
        e += ",\"clipped\":";
        addBool(e, !shot::rectInside(RECT{0, 0, palette.right, barBottom}, palette));
        e += '}';
        elements.push_back(std::move(e));
    }

    RECT listRect{0, barBottom, palette.right, footerTop};
    std::vector<std::string> children;
    if (!g_rows.empty() && !g_screens.empty() && g_screens.back()) {
        listview::Slot slots[2 * kMaxRows];
        int content = 0;
        int count = makeSlots(slots, barBottom + S(kPad), content);
        for (int i = 0; i < count; ++i) {
            const listview::Slot& slot = slots[i];
            if (slot.row < 0 || slot.row >= (int)g_rows.size()) continue;
            int rowIndex = slot.row;
            const Row& row = g_rows[(size_t)rowIndex];
            RowView view;
            g_screens.back()->describe(row, view);
            if (slot.header) {
                RECT r{S(16), slot.top, palette.right - S(16), slot.top + slot.height};
                std::string e = "{\"role\":\"section\",\"key\":\"section.";
                e += std::to_string(rowIndex);
                e += "\",\"label\":";
                addStr(e, headerLabel(row));
                e += ",\"text\":";
                addStr(e, headerLabel(row));
                e += ",\"rect\":";
                addRect(e, r);
                e += ",\"clipped\":";
                addBool(e, !shot::rectInside(r, palette));
                e += '}';
                children.push_back(std::move(e));
                continue;
            }
            RECT r{S(kPad), slot.top, palette.right - S(kPad), slot.top + slot.height};
            std::string e = "{\"role\":\"row\",\"key\":\"row.";
            e += std::to_string(rowIndex);
            e += "\",\"index\":" + std::to_string(rowIndex) + ",\"kind\":";
            addStr(e, shotRowKindName(row.kind));
            e += ",\"label\":";
            addStr(e, view.title);
            e += ",\"title\":";
            addStr(e, view.title);
            e += ",\"subtitle\":";
            addStr(e, view.sub);
            e += ",\"detail\":";
            addStr(e, view.detail);
            e += ",\"icon\":";
            addStr(e, view.icon ? L"bitmap" : view.lead ? L"lead" : L"glyph");
            e += ",\"selected\":";
            addBool(e, rowIndex == g_sel);
            e += ",\"hover\":";
            addBool(e, rowIndex == g_hover);
            if (answerCard(rowIndex)) e += ",\"card\":true";
            e += ",\"rect\":";
            addRect(e, r);
            e += ",\"clipped\":";
            addBool(e, !shot::rectInside(r, palette));
            e += '}';
            children.push_back(std::move(e));
        }
    } else if (!g_screens.empty() && g_screens.back()) {
        EmptyState empty = emptyState();
        std::string e = "{\"role\":\"empty\",\"key\":\"empty\",\"title\":";
        addStr(e, empty.title);
        e += ",\"text\":";
        addStr(e, empty.title);
        e += ",\"hint\":";
        addStr(e, empty.hint);
        e += ",\"rect\":";
        addRect(e, listRect);
        e += ",\"clipped\":";
        addBool(e, !shot::rectInside(listRect, palette));
        e += '}';
        children.push_back(std::move(e));
    }
    {
        std::string e = "{\"role\":\"list\",\"key\":\"palette.results\",\"rect\":";
        addRect(e, listRect);
        e += ",\"clipped\":";
        addBool(e, !shot::rectInside(listRect, palette));
        e += ",\"children\":[";
        e += join(children);
        e += "]}";
        elements.push_back(std::move(e));
    }

    {
        RECT r{0, footerTop, palette.right, palette.bottom};
        std::string e = "{\"role\":\"footer\",\"key\":\"palette.footer\",\"rect\":";
        addRect(e, r);
        e += ",\"clipped\":";
        addBool(e, !shot::rectInside(r, palette));
        e += ",\"primaryAction\":";
        if (g_sel >= 0 && g_sel < (int)g_rows.size()) addStr(e, primaryLabel(g_rows[(size_t)g_sel]));
        else addStr(e, L"");
        e += ",\"actionsKeycaps\":\"Ctrl K\",\"actionsHighlighted\":";
        addBool(e, g_actionsOpen);
        e += '}';
        elements.push_back(std::move(e));
    }

    if (g_actionsOpen && popover) {
        RECT popRect = popover->rect;
        std::vector<std::string> popChildren;
        {
            RECT head{popRect.left, popRect.top, popRect.right, popRect.top + actionmenu::S(actionmenu::kHeader, g_dpi)};
            std::string e = "{\"role\":\"popover-header\",\"key\":\"actions.header\",\"text\":";
            addStr(e, popTitle);
            e += ",\"label\":";
            addStr(e, popTitle);
            e += ",\"rect\":";
            addRect(e, head);
            e += ",\"clipped\":";
            addBool(e, !shot::rectInside(head, popRect) || !shot::rectInside(head, palette));
            e += '}';
            popChildren.push_back(std::move(e));
        }
        int popRowH = actionmenu::S(actionmenu::kRow, g_dpi);
        int popListTop = popRect.top + actionmenu::S(actionmenu::kHeader, g_dpi);
        for (size_t i = 0; i < popover->shown.size(); ++i) {
            int entryIndex = popover->shown[i];
            if (entryIndex < 0 || entryIndex >= (int)popEntries.size()) continue;
            const actionmenu::Entry& entry = popEntries[(size_t)entryIndex];
            int y = popListTop + popover->layout.tops[i];
            RECT r{popRect.left + actionmenu::S(6, g_dpi), y, popRect.right - actionmenu::S(6, g_dpi), y + popRowH};
            std::string e = "{\"role\":\"action-row\",\"key\":\"actions.row.";
            e += std::to_string(i);
            e += "\",\"index\":" + std::to_string(entryIndex) + ",\"label\":";
            addStr(e, actionmenu::plain(entry.label));
            e += ",\"text\":";
            addStr(e, actionmenu::plain(entry.label));
            e += ",\"keys\":";
            addStr(e, entry.keys ? entry.keys : L"");
            e += ",\"group\":" + std::to_string(entry.group);
            e += ",\"selected\":";
            addBool(e, i == 0);
            e += ",\"hover\":false,\"rect\":";
            addRect(e, r);
            e += ",\"clipped\":";
            addBool(e, !shot::rectInside(r, popRect) || !shot::rectInside(r, palette));
            e += '}';
            popChildren.push_back(std::move(e));
        }
        {
            RECT searchRect{popRect.left, popRect.bottom - actionmenu::S(actionmenu::kSearch, g_dpi), popRect.right,
                            popRect.bottom};
            std::string e = "{\"role\":\"popover-search\",\"key\":\"actions.search\",\"text\":\"\",\"placeholder\":";
            addStr(e, L"Search for actions...");
            e += ",\"rect\":";
            addRect(e, searchRect);
            e += ",\"clipped\":";
            addBool(e, !shot::rectInside(searchRect, popRect) || !shot::rectInside(searchRect, palette));
            e += '}';
            popChildren.push_back(std::move(e));
        }
        std::string e = "{\"role\":\"popover\",\"key\":\"actions\",\"title\":";
        addStr(e, popTitle);
        e += ",\"rect\":";
        addRect(e, popRect);
        e += ",\"clipped\":";
        addBool(e, !shot::rectInside(popRect, palette));
        e += ",\"children\":[";
        e += join(popChildren);
        e += "]}";
        elements.push_back(std::move(e));
    }

    out.clear();
    out += "{\n  \"scene\": ";
    addStr(out, scene);
    out += ",\n  \"query\": ";
    addStr(out, query);
    out += ",\n  \"dpi\": " + std::to_string(g_dpi);
    out += ",\n  \"width\": " + std::to_string(palette.right);
    out += ",\n  \"height\": " + std::to_string(palette.bottom);
    out += ",\n  \"actionsOpen\": ";
    addBool(out, g_actionsOpen);
    out += ",\n  \"window\": {\"role\":\"window\",\"key\":\"palette\",\"rect\":";
    addRect(out, palette);
    out += "},\n  \"elements\": [\n";
    for (size_t i = 0; i < elements.size(); ++i) {
        if (i) out += ",\n";
        out += "    ";
        out += elements[i];
    }
    out += "\n  ]\n}\n";
}

static int runShot() {
    if (onboardingui::isShotScene(g_shotOpts.sceneName)) return runOnboardingShot();
    // The app index arrives asynchronously via WM_APPS_INDEXED; wait headlessly until it lands (bounded).
    shotWaitUntil([] { return !g_indexing.load(); }, 20000);

    g_screens.clear();
    g_screens.push_back(&kAppsScreen);
    enterScreen(&kAppsScreen);
    g_switchingScreen = true;
    SetWindowTextW(g_edit, g_shotOpts.query.c_str());
    g_switchingScreen = false;
    refilter();
    if (g_shotOpts.hasSelect) {
        if (g_shotOpts.select < 0 || g_shotOpts.select >= (int)g_rows.size()) {
            shotOutput(L"nanocast: --select " + std::to_wstring(g_shotOpts.select) + L" is out of range (rows: " +
                           std::to_wstring(g_rows.size()) + L")\n",
                       true);
            return 1;
        }
        selectRow(g_shotOpts.select);
    }
    layout();

    int width = g_winWidth > 0 ? g_winWidth : S(kWidth);
    int height = g_winHeight > 0 ? g_winHeight : S(kBar) + S(kFooter);
    RECT palette{0, 0, width, height};

    std::vector<actionmenu::Entry> actionEntries;
    std::wstring actionTitle;
    shot::PopoverGeometry popGeo;
    if (g_shotOpts.actions) {
        if (!buildShotActionEntries(g_sel, actionTitle, actionEntries) ||
            !shot::layoutActionPopover(POINT{palette.right - S(8), palette.bottom - S(kFooter) - S(8)}, g_dpi,
                                       actionEntries, popGeo)) {
            shotOutput(L"nanocast: the selected row has no Ctrl+K actions\n", true);
            return 1;
        }
    }

    ShotSurface surface;
    if (!surface.create(width, height)) {
        shotOutput(L"nanocast: could not allocate the offscreen screenshot bitmap\n", true);
        return 1;
    }
    g_actionsOpen = g_shotOpts.actions;
    auto drawQuery = [&] {
        if (g_editArea) return;  // multi-line form editor is not painted headlessly
        RECT t{S(48), 0, (LONG)width - S(150), S(kBar)};
        SetBkMode(surface.dc, TRANSPARENT);
        HGDIOBJ old = SelectObject(surface.dc, g_barFont);
        bool hasQuery = !g_shotOpts.query.empty();
        SetTextColor(surface.dc, hasQuery ? theme::kText : theme::kSub);
        DrawTextW(surface.dc, hasQuery ? g_shotOpts.query.c_str() : kAppsScreen.cue, -1, &t,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(surface.dc, old);
    };
    auto render = [&] {
        paint(surface.dc, palette);
        drawQuery();  // the search box is a child EDIT, so the offscreen surface draws its text itself
        if (g_shotOpts.actions)
            shot::drawActionPopover(surface.dc, palette, popGeo, actionTitle, actionEntries, g_dpi);
    };
    for (int attempt = 0; attempt < 3; ++attempt) {
        render();
        if (shotIconsSettled()) break;
        if (!shotWaitIcons(6000)) break;
    }
    if (g_shotOpts.settle) {
        shotWaitIcons(6000);
        shotPump(50);
        render();
    }

    std::wstring error;
    bool ok = true;
    if (!g_shotOpts.treePath.empty()) {
        std::string json;
        shotBuildTree(json, palette, g_shotOpts.actions ? &popGeo : nullptr, actionTitle,
                      g_shotOpts.actions ? actionEntries : std::vector<actionmenu::Entry>{});
        if (!shot::writeBytes(g_shotOpts.treePath, json.data(), json.size(), error)) {
            shotOutput(L"nanocast: " + error + L"\n", true);
            ok = false;
        }
    }
    if (ok && !g_shotOpts.outPath.empty()) {
        if (!shot::savePng(g_shotOpts.outPath, (UINT)width, (UINT)height, surface.bits, error)) {
            shotOutput(L"nanocast: could not save \"" + g_shotOpts.outPath + L"\": " + error + L"\n", true);
            ok = false;
        }
    }
    // If the tree's describe calls happened to enqueue anything, wait for the helper to drain and exit.
    if (!shotIconsSettled()) shotWaitIcons(6000);
    surface.destroy();
    g_actionsOpen = false;
    return ok ? 0 : 1;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int) {
    if (cmdLine) {
        while (*cmdLine == L' ' || *cmdLine == L'\t') ++cmdLine;
        if (wcscmp(cmdLine, L"--dictation-helper") == 0) return dictationworker::runHelper();
        if (wcscmp(cmdLine, L"--icon-helper") == 0) return iconworker::runHelper();
    }
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        shot::Options opts;
        std::wstring error;
        bool headless = shot::parseArgs(argc, argv, opts, error);
        if (argv) LocalFree(argv);
        if (headless) {
            if (opts.help) {
                shotOutput(shot::usage(), false);
                return 0;
            }
            if (!error.empty()) {
                shotOutput(L"nanocast: " + error + L"\n\n" + shot::usage(), true);
                return 2;
            }
            if (opts.listScenes) {
                shotOutput(shot::scenesText(), false);
                return 0;
            }
            if (!opts.scriptPath.empty()) {
                shotOutput(L"nanocast: --script replay is not implemented in this build\n", true);
                return 2;
            }
            if (opts.outPath.empty() && opts.treePath.empty()) {
                shotOutput(L"nanocast: no output requested (use --shot/--snap <out.png> or --tree <out.json>)\n", true);
                return 2;
            }
            g_shotMode = true;
            g_shotOpts = std::move(opts);
        }
    }
    if (quitRequested()) {
        quitRunningInstance();
        return 0;
    }
    HANDLE mutex = nullptr;
    std::wstring link;
    if (!g_shotMode) {
        mutex = CreateMutexW(nullptr, TRUE, L"NanoCastWin.SingleInstance");
        bool alreadyRunning = GetLastError() == ERROR_ALREADY_EXISTS;
        link = linkArgument();
        if (alreadyRunning) {
            if (!link.empty()) forwardLink(link);
            CloseHandle(mutex);
            return 0;
        }
        updates::removeOldExe(currentExePath());
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;

    // Roaming AppData, not a cache: relearning a ranking takes weeks of use.
    if (wchar_t appData[MAX_PATH]; GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH) - 1u < MAX_PATH - 1u) {
        std::wstring dir = std::wstring(appData) + L"\\NanoCast";
        CreateDirectoryW(dir.c_str(), nullptr);
        g_dataDir = dir;
        if (wchar_t profile[MAX_PATH]; GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) - 1u < MAX_PATH - 1u)
            g_home = profile;
        g_rankingPath = dir + L"\\launcher-ranking.tsv";
        g_visits = ranking::load(g_rankingPath, now());
        g_clipsPath = dir + L"\\clipboard.bin";
        g_clipsDir = dir + L"\\clips";
        CreateDirectoryW(g_clipsDir.c_str(), nullptr);
        loadClips();
        g_snippetsPath = dir + L"\\snippets.ini";
        g_layoutsPath = dir + L"\\layouts.ini";
        if (GetFileAttributesW(g_layoutsPath.c_str()) == INVALID_FILE_ATTRIBUTES) layouts::save({}, g_layoutsPath);
        g_roomsPath = dir + L"\\rooms.ini";
        if (GetFileAttributesW(g_roomsPath.c_str()) == INVALID_FILE_ATTRIBUTES) rooms::saveRooms({}, g_roomsPath);
        g_roomLedgerPath = dir + L"\\room-parking.ini";
        g_roomMinimumsPath = dir + L"\\room-minimums.ini";
        g_roomLedger = rooms::Ledger::load(g_roomLedgerPath);
        g_roomMinimums = rooms::MinimumStore::load(g_roomMinimumsPath);
        g_settingsPath = dir + L"\\settings.ini";
        g_updateCheckPath = dir + L"\\" + updates::kCheckFileName;
        g_currencyPath = dir + L"\\currency-rates.txt";
        if (wchar_t local[MAX_PATH]; GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) - 1u < MAX_PATH - 1u)
            g_updateDir = std::wstring(local) + L"\\NanoCast\\update";
        g_scriptsDir = dir + L"\\scripts";
        CreateDirectoryW(g_scriptsDir.c_str(), nullptr);
        g_extensionsDir = dir + L"\\extensions";
        CreateDirectoryW(g_extensionsDir.c_str(), nullptr);
        g_extensionDataDir = dir + L"\\extension-data";
        g_notesDir = dir + L"\\notes";
        g_notesLastPath = dir + L"\\notes-last.txt";
        notesui::configure(g_notesDir, g_notesLastPath);
        notesui::setSearchHook([] { show(&kNotesScreen, true); });
        listeditorsui::configure(
            g_settingsPath, [] { applySettings(); },
            [] {
                std::vector<std::wstring> targets = commandIds();
                for (const App& app : g_apps) {
                    targets.push_back(app.name);
                    targets.push_back(app.id);
                }
                return targets;
            });
        g_aiKeysPath = dir + L"\\ai-keys.bin";
        g_aiChatsDir = dir + L"\\chats";
        aiui::configure(g_aiChatsDir, g_aiKeysPath, g_settingsPath, dir + L"\\mcp.json");
        settingsui::configure(
            g_settingsPath, g_dataDir,
            {[] { return startsAtLogin(); }, [](bool on) { setStartAtLogin(on); }, [] { applySettings(); },
             [] { aiui::promptApiKey(); },
             [](const std::wstring& text) { return settingsHotkeyFree(text); },
             [] { onboardingui::open(); },
             [](HWND edit) {
                 g_winCapture = edit;
                 updateWinHook(hotkey::winOnly(g_hotkey));
             }});
        onboardingui::configure({
            [] { return g_hotkey; },
            [] { return g_hotkeyNotice; },
            [](const std::wstring& text) { return onboardingSetHotkey(text); },
            [] { return startsAtLogin(); },
            [](bool on) { setStartAtLogin(on); },
            [](HWND owner) { importRaycastFrom(owner); },
            [] { show(&kAppsScreen, false); },
            [] {
                if (!g_dataDir.empty()) onboarding::finishOnboarding(g_dataDir);
                if (!g_deferredLink.empty()) {
                    std::wstring deferred = g_deferredLink;
                    g_deferredLink.clear();
                    openLink(deferred);
                } else {
                    show(&kAppsScreen, false);
                }
            },
        });
        // Before the template exists: true for a brand-new profile, and for a first run whose wizard was
        // left open when the app quit (pending marker without the onboarded marker). Existing installs
        // have settings.ini and neither marker, so updates never interrupt them.
        g_freshProfile = !g_shotMode && onboarding::needsOnboarding(g_settingsPath, g_dataDir);
        if (g_freshProfile) onboarding::beginOnboarding(g_dataDir);
        // A first-run template, so Open settings.ini opens something that explains itself. Never overwrites.
        if (FILE* f; !_wfopen_s(&f, g_settingsPath.c_str(), L"wx")) {
            fputs("; NanoCast settings. After editing, choose Reload settings in the tray menu.\n"
                  "[General]\n"
                  "; The key that opens NanoCast: modifiers Ctrl, Alt, Shift, Win, then one key such as a letter,\n"
                  "; digit, F1-F24, Space, Tab, Enter, Esc, Up, or a character like `. Unset: Alt+Space, or\n"
                  "; Ctrl+Alt+Space when another app holds Alt+Space.\n"
                  "; hotkey=Ctrl+Shift+Space\n"
                  "; A key that opens Clipboard History directly. Unset: open it from the launcher.\n"
                  "; clipboardHotkey=Alt+Shift+V\n"
                  "; off stops recording copies; what was kept stays until Clear clipboard history.\n"
                  "; clipboardHistory=off\n"
                  "; Snippets live in snippets.ini beside this file: [Name], an optional keyword= line, a ---\n"
                  "; line, the text to paste, and a line of === to end it. Placeholders include {clipboard},\n"
                  "; {date}, {time}, {datetime}, {day}, {uuid}, {cursor}, and format= / offset= options.\n"
                  "; 1 turns on expanding snippet keywords while typing in other apps (off by default).\n"
                  "; snippetKeywords=1\n"
                  "; 0 skips confirmation for Shut Down, Restart, Sign Out and Empty Recycle Bin.\n"
                  "; confirmSystemCommands=0\n"
                  "; 1 turns on automatic updates (off by default): checks GitHub Releases at most twice a day,\n"
                  "; downloads and verifies a newer NanoCast in the background, then installs it when NanoCast quits\n"
                  "; (MSI) or on next launch (zip). Check for Updates in the tray menu or launcher always works.\n"
                  "; checkUpdates=1\n"
                  "; The key that uninstalls the selected app, after asking. Modifiers work (Shift+Delete); empty turns it off.\n"
                  "; uninstallKey=Delete\n"
                  "; Gap in pixels between windows in a room, 0 to 64 (0 tiles edge to edge).\n"
                  "; windowGap=0\n"
                  "; 1 turns on Sync through a synced folder such as OneDrive (off by default). Set Sync Folder in\n"
                  "; the launcher picks and enables it; Sync Now and Sync Status are in the launcher too.\n"
                  "; syncEnabled=1\n"
                  "; The synced folder. Each PC writes NanoCast\\<machine-id>.nanocast inside it.\n"
                  "; syncFolder=C:\\Users\\me\\OneDrive\n"
                  "\n"
                  "; The launcher shows the desktop blurred behind it, unless Transparency effects or high contrast\n"
                  "; say otherwise in Windows settings. 0 keeps it opaque.\n"
                  "[Appearance]\n"
                  "; blur=0\n"
                  "\n"
                  "; Calculator currency: 100 usd to eur, \u20AC20 to $, and a bare 100 usd in your regional\n"
                  "; currency. Rates are ECB daily reference rates, fetched at most once a day and cached in\n"
                  "; currency-rates.txt beside this file; offline uses the cache. 0 turns currency off.\n"
                  "[Calculator]\n"
                  "; currency=1\n"
                  "\n"
                  "; 1 turns on installed Raycast extensions in %APPDATA%\\NanoCast\\extensions (off by default).\n"
                  "[Extensions]\n"
                  "; enabled=1\n"
                  "\n"
                  "; Quick actions act on the text selected in the previous app (off by default). Fix Grammar,\n"
                  "; Rewrite, Translate and Summarize need AI chat; case changes run locally. 1 turns them on.\n"
                  "[QuickActions]\n"
                  "; enabled=1\n"
                  "\n"
                  "; Camera: live preview from the default webcam; Space or Enter takes a photo to the clipboard\n"
                  "; and saves a PNG in Pictures\\NanoCast. Off by default.\n"
                  "[Camera]\n"
                  "; enabled=1\n"
                  "\n"
                  "; Custom commands: Name=command line. {query} becomes the text typed after the name, as one\n"
                  "; quoted argument. A leading ! captures stdout/stderr (last 64 KB, 15 s timeout) and shows it\n"
                  "; in the palette; otherwise the command runs hidden.\n"
                  "; Scripts in %APPDATA%\\NanoCast\\scripts (*.cmd, *.bat, *.ps1, *.exe, *.lnk) are commands too.\n"
                  "[Commands]\n"
                  "; Say=cmd.exe /d /c echo {query}\n"
                  "\n"
                  "; Named window sizes and positions, shown as commands. Name=left,top,width,height or\n"
                  "; Name=width,height (centered). Numbers are pixels; numbers ending in % are percentages\n"
                  "; of the work area on the window's display.\n"
                  "[WindowSizes]\n"
                  "; Left 60%=0%,0%,60%,100%\n"
                  "; Editor=10%,10%,80%,80%\n"
                  "; Terminal=960,540\n"
                  "\n"
                  "; A global hotkey for any app or command, one per line: hotkey=app name, app ID or command ID.\n"
                  "[Hotkeys]\n"
                  "; Ctrl+Alt+T=Windows Terminal\n"
                  "; Ctrl+Alt+C=nanocast:clipboard\n"
                  "; Ctrl+Alt+L=layout:Office\n"
                  "\n"
                  "; Short names for an app or command: alias=app name or app ID.\n"
                  "[Aliases]\n"
                  "; vs=Visual Studio Code\n"
                  "\n"
                  "; Apps listed when the search is empty, in this order.\n"
                  "[Favorites]\n"
                  "; 1=Visual Studio Code\n"
                  "; 2=Calculator\n"
                  "\n"
                  "; Links and paths that open from the launcher, as name=URL or path.\n"
                  "; {query} takes the text typed after the name; {clipboard} pastes the clipboard, {date} today's date.\n"
                  "[Quicklinks]\n"
                  "; Search Google=https://www.google.com/search?q={query}\n"
                  "; Notes=C:\\Users\\me\\Notes\n"
                  "\n"
                  "; Rows shown after search results that run with the typed text, in this order.\n"
                  "; items is a comma list of command IDs; empty uses the defaults: Ask Quick AI when AI is\n"
                  "; on, Search Snippets, Search Files, then quicklinks that use {query}.\n"
                  "[Fallbacks]\n"
                  "; items=nanocast:quick-ai, nanocast:snippets, nanocast:files, quicklink:Search Google\n"
                  "\n"
                  "; AI is off by default. API keys are never stored here: run Set AI API Key from the\n"
                  "; launcher, which saves them encrypted with Windows DPAPI in ai-keys.bin beside this file.\n"
                  "; provider is openai-compatible (OpenAI, OpenRouter, Ollama, LM Studio) or anthropic.\n"
                  "; baseUrl defaults to OpenAI; for a local server use e.g. http://localhost:11434/v1\n"
                  "[AI]\n"
                  "; enabled=0\n"
                  "; provider=openai-compatible\n"
                  "; model=gpt-4o-mini\n"
                  "; baseUrl=https://api.openai.com/v1\n"
                  "\n"
                  "; MCP servers: %APPDATA%\\NanoCast\\mcp.json (Claude Desktop's mcpServers format).\n"
                  "; 1 turns on the MCP Servers command (off by default). Servers run only when you connect one.\n"
                  "; AI chat can offer a server's tools when you enable it with MCP Tools in the chat window or\n"
                  "; add tools.<server-slug>=1 here (off by default per server). Servers start only when needed.\n"
                  "[MCP]\n"
                  "; enabled=1\n"
                  "; tools.everything=1\n"
                  "\n"
                  "; Dictation uses Windows speech recognition (online). Off by default; 1 turns it on.\n"
                  "[Dictation]\n"
                  "; enabled=1\n"
                  "; Optional BCP-47 speech language such as en-US; unset uses the Windows speech language.\n"
                  "; language=en-US\n",
                  f);
            fclose(f);
        }
        if (FILE* f; !_wfopen_s(&f, g_snippetsPath.c_str(), L"wx")) {
            fputs("; NanoCast snippets. Each snippet starts with its name in [brackets], an optional\n"
                  "; keyword= line, then --- on its own line, the text to paste, and === to end it.\n"
                  "; Placeholders: {clipboard}, {date}, {time}, {datetime}, {day}, {uuid}, {cursor},\n"
                  "; and {date format=\"yyyy-MM-dd\"} or {time offset=\"+1h\"}. For example:\n"
                  "; [Signature]\n"
                  "; keyword=!sig\n"
                  "; ---\n"
                  "; Best,\n"
                  "; Your name\n"
                  "; ===\n",
                  f);
            fclose(f);
        }
    }

    g_bgBrush = CreateSolidBrush(g_paletteBg);
    g_divPen = CreatePen(PS_SOLID, 1, theme::kDivider);
    g_borderPen = CreatePen(PS_SOLID, 1, theme::kBorder);
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = g_shotMode ? L"NanoCastPaletteShot" : L"NanoCastPalette";  // keep shot hidden from FindWindow
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, wc.lpszClassName, L"NanoCast", WS_POPUP | WS_CLIPCHILDREN,
                            0, 0, kWidth, kBar, nullptr, nullptr, inst, nullptr);
    g_edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, g_wnd,
                             (HMENU)1, inst, nullptr);
    SetWindowSubclass(g_edit, editProc, 0, 0);
    SendMessageW(g_edit, EM_SETCUEBANNER, TRUE, (LPARAM)kAppsScreen.cue);
    SendMessageW(g_edit, EM_LIMITTEXT, 255, 0);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_wnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    DwmSetWindowAttribute(g_wnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
    COLORREF borderColor = theme::kBorder;
    g_drawBorder = FAILED(DwmSetWindowAttribute(g_wnd, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof borderColor));
    DwmSetWindowAttribute(g_wnd, DWMWA_TRANSITIONS_FORCEDISABLED, &dark, sizeof dark);  // appear instantly, no fade
    applyDpi(g_shotMode ? g_shotOpts.dpi : GetDpiForWindow(g_wnd));

    if (g_shotMode) {
        applySettings();
        startIndexing(true);
        int shotResult = runShot();
        DestroyWindow(g_wnd);
        CoUninitialize();
        return shotResult;
    }

    trayIcon(NIM_ADD);
    loadPendingMsi();
    g_suppressStartupWarning = g_freshProfile;
    applySettings();
    if (startsAtLogin()) setStartAtLogin(true);  // follow the exe if it moved
    registerProtocol();
    if (!g_roomLedger.entries.empty()) rooms::restoreLedger(g_roomLedger, g_roomLedgerPath);
    startIndexing(true);
    if (g_freshProfile) {
        g_deferredLink = link;
        onboardingui::open();
    } else if (!link.empty()) {
        openLink(link);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (onboardingui::handleMessage(&msg)) continue;
        if (settingsui::handleMessage(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    CloseHandle(mutex);
    if (g_restartAfterExit) {
        std::wstring exe = currentExePath();
        if (!exe.empty()) ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (!g_pendingMsiPath.empty()) {
        std::wstring args = L"/i \"" + g_pendingMsiPath + L"\" /passive";
        ShellExecuteW(nullptr, L"open", L"msiexec.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }
    return 0;
}
