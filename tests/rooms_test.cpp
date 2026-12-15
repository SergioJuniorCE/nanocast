#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/rooms.h"

using namespace rooms;
using windowlayout::Rect;

static Rect at(int l, int t, int r, int b) { return {l, t, r, b}; }
static Size size(int w, int h) { return {w, h}; }

static bool overlapping(const Rects& frames) {
    for (size_t i = 0; i < frames.size(); ++i)
        for (size_t j = i + 1; j < frames.size(); ++j) {
            Rect shared = windowlayout::intersect(frames[i], frames[j]);
            if (shared.right - shared.left > 0 && shared.bottom - shared.top > 0) return true;
        }
    return false;
}

static bool inside(const Rects& frames, Rect box) {
    for (const Rect& r : frames)
        if (r.left < box.left - 1 || r.top < box.top - 1 || r.right > box.right + 1 || r.bottom > box.bottom + 1)
            return false;
    return true;
}

static Window roomWindow(const std::wstring& app, const std::wstring& title = L"", unsigned long long hwnd = 0) {
    Window w;
    w.app = app;
    w.appName = app;
    w.title = title;
    w.hwnd = hwnd;
    return w;
}

static LiveWindow live(unsigned long long hwnd, const std::wstring& app, const std::wstring& title = L"",
                       Rect frame = at(100, 100, 900, 700), bool minimized = false) {
    LiveWindow w;
    w.hwnd = hwnd;
    w.app = app;
    w.appName = app;
    w.title = title;
    w.frame = frame;
    w.minimized = minimized;
    return w;
}

int main() {
    const double gap = 16;
    const Rect area = at(0, 37, 1728, 1117);
    const Rect laptop = at(0, 33, 1728, 1033);
    const Rect monitor = at(0, 25, 2560, 1415);
    const Display monitorDisplay{L"MONITOR", monitor, monitor};
    const Display areaDisplay{L"DISPLAY-A", area, area};

    // ---- Tiling ----
    assert((frames(1, LayoutKind::Auto, area, gap) == Rects{areaFor(area, gap).canvas}));
    Rects focus = frames(3, LayoutKind::Focus, area, gap);
    Rect box = areaFor(area, gap).canvas;
    assert(focus.size() == 3 && focus[0].left == box.left && focus[0].bottom == box.bottom);
    assert(focus[0].right - focus[0].left > focus[1].right - focus[1].left);
    assert(focus[1].left == focus[2].left && focus[2].top - focus[1].bottom == gap);
    assert(focus[1].left - focus[0].right == gap);
    assert(!overlapping(focus) && inside(focus, box));

    for (LayoutKind kind : {LayoutKind::Focus, LayoutKind::Columns, LayoutKind::Grid})
        for (int count = 1; count <= 8; ++count) {
            Rects placed = frames(count, kind, area, gap);
            assert((int)placed.size() == count);
            assert(!overlapping(placed) && inside(placed, box));
        }

    Rects grid = frames(3, LayoutKind::Grid, area, gap);
    assert(grid[2].right - grid[2].left > grid[0].right - grid[0].left && grid[2].left == grid[0].left);

    for (LayoutKind kind : allKinds()) {
        assert(frames(0, kind, area, gap).empty());
        assert(!fits(0, kind, area, gap));
    }

    std::vector<int> splitThirds = distribute(1000, 16, {0, 0, 0}, {1, 1, 1});
    assert(splitThirds.size() == 3 && splitThirds[0] + splitThirds[1] + splitThirds[2] == 968);
    assert((distribute(1016, 16, {0, 0}, {0.6, 0.4}) == std::vector<int>{600, 400}));
    assert((distribute(1000, 16, {0, 600}, {0.6, 0.4}) == std::vector<int>{384, 600}));

    // Minimum sizes widen slots instead of squeezing windows.
    Rects wide = frames(3, LayoutKind::Focus, area, gap, {{0, 0}, {0, 0}, {900, 600}});
    assert(wide[2].right - wide[2].left >= 900 && wide[1].right - wide[1].left >= 900);
    assert(wide[0].right + gap == wide[1].left);
    assert(!overlapping(wide) && inside(wide, box));
    Rects tall = frames(3, LayoutKind::Focus, area, gap, {{0, 0}, {0, 684}, {0, 0}});
    assert(tall[1].bottom - tall[1].top >= 684 && tall[2].top - tall[1].bottom == gap);
    Rects columns = frames(3, LayoutKind::Columns, area, gap, {{900, 0}, {0, 0}, {0, 0}});
    assert(columns[0].right - columns[0].left >= 900 &&
           std::abs((columns[1].right - columns[1].left) - (columns[2].right - columns[2].left)) <= 1);

    // Overflowing minimums clamp inside the canvas instead of leaving the screen.
    Rect tinyBox = at(0, 0, 1000, 600);
    for (LayoutKind kind : {LayoutKind::Focus, LayoutKind::Columns, LayoutKind::Grid}) {
        Rects squeezed = frames(4, kind, tinyBox, gap, std::vector<Size>(4, size(800, 500)));
        assert(inside(squeezed, areaFor(tinyBox, gap).canvas));
    }

    // Auto picks the layout for the display and window count; Stack only when nothing tidy fits.
    assert(autoKind(3, area, gap) == LayoutKind::Focus);
    assert(autoKind(4, area, gap) == LayoutKind::Grid);
    assert(autoKind(4, monitor, gap) == LayoutKind::Focus);
    assert(autoKind(6, monitor, gap) == LayoutKind::Grid);
    assert(autoKind(2, laptop, gap) == LayoutKind::Focus);
    assert(frames(6, LayoutKind::Auto, monitor, gap) == frames(6, LayoutKind::Grid, monitor, gap));
    assert(autoKind(3, laptop, gap, {{600, 400}, {480, 721}, {360, 360}}) == LayoutKind::Columns);
    assert(autoKind(3, laptop, gap, std::vector<Size>(3, size(900, 600))) == LayoutKind::Stack);
    assert(!fits(2, LayoutKind::Columns, laptop, gap, std::vector<Size>(2, size(900, 600))));

    // Stack fans side windows with title-bar peeks.
    Rects stack = frames(4, LayoutKind::Stack, laptop, gap,
                         {{0, 0}, {360, 360}, {606, 454}, {600, 400}});
    Rect stackBox = areaFor(laptop, gap).canvas;
    assert(inside(stack, stackBox));
    assert(stack[0].right - stack[0].left >= (stackBox.right - stackBox.left - gap) * 0.6 - 1);
    assert(stack[1].bottom - stack[1].top == stack[2].bottom - stack[2].top);
    assert(stack[1].top - stack[2].top == 32 && stack[2].top > stack[3].top);

    // Gaps: zero touches edges and neighbours; 24 insets and separates by one gap; absurd gaps cap.
    Rects noGap = frames(2, LayoutKind::Columns, area, 0);
    assert(noGap[0].left == area.left && noGap[1].right == area.right && noGap[1].left == noGap[0].right);
    Rects gapped = frames(2, LayoutKind::Columns, area, 24);
    assert(gapped[0].left - area.left == 24 && area.right - gapped[1].right == 24 &&
           gapped[1].left - gapped[0].right == 24);
    Rects absurd = frames(2, LayoutKind::Columns, area, 10000);
    assert(inside(absurd, areaFor(area, 10000).canvas));

    // ---- Grid ----
    std::vector<Cell> handMade = {{0, 4, 0, 6}, {4, 4, 0, 6}, {8, 4, 0, 6}, {0, 8, 6, 6}, {8, 4, 6, 6}};
    int x = monitor.left, y = monitor.top, w = monitor.right - monitor.left, h = monitor.bottom - monitor.top;
    std::vector<Rect> byHand = {
        at(x + 10, y + 12, x + 10 + w / 3 - 22, y + 12 + h / 2 - 20),
        at(x + w / 3 + 4, y + 8, x + w / 3 + 4 + w / 3 - 14, y + 8 + h / 2 - 14),
        at(x + 2 * w / 3 + 6, y + 14, x + 2 * w / 3 + 6 + w / 3 - 20, y + 14 + h / 2 - 22),
        at(x + 12, y + h / 2 + 6, x + 12 + 2 * w / 3 - 24, y + h / 2 + 6 + h / 2 - 18),
        at(x + 2 * w / 3 + 8, y + h / 2 + 10, x + 2 * w / 3 + 8 + w / 3 - 20, y + h / 2 + 10 + h / 2 - 22),
    };
    Reading reading = readArrangement(byHand, monitor, gap);
    assert(reading.kind == LayoutKind::Custom && reading.cells && *reading.cells == handMade);
    auto customFrames = gridFrames(handMade, monitor, gap);
    assert(customFrames);
    assert((*customFrames)[1].left - (*customFrames)[0].right == gap);
    assert((*customFrames)[2].left - (*customFrames)[1].right == gap);
    assert((*customFrames)[4].left - (*customFrames)[3].right == gap);
    assert((*customFrames)[3].top - (*customFrames)[0].bottom == gap);
    assert((*customFrames)[3].left == (*customFrames)[0].left &&
           (*customFrames)[3].right == (*customFrames)[1].right);
    assert((*customFrames)[4].right == (*customFrames)[2].right);
    auto moved = gridFrames(handMade, laptop, gap);
    assert(moved && moved->size() == 5 && inside(*moved, laptop));

    std::vector<Cell> thirds = {{0, 4, 0, 12}, {4, 4, 0, 12}, {8, 4, 0, 12}};
    auto widened = gridFrames(thirds, at(0, 0, 2366, 1331), gap,
                              {size(400, 300), size(900, 600), size(600, 400)});
    assert(widened);
    assert((*widened)[1].right - (*widened)[1].left >= 900 &&
           (*widened)[2].right - (*widened)[2].left >= 600 &&
           (*widened)[0].right - (*widened)[0].left >= 400);
    assert((*widened)[1].left - (*widened)[0].right == gap &&
           (*widened)[2].left - (*widened)[1].right == gap);

    std::vector<Cell> holey = {{7, 5, 0, 12}, {0, 7, 6, 6}, {0, 7, 0, 5}};
    auto filled = fillingHoles(holey);
    int cellsArea = 0;
    for (const Cell& c : filled) cellsArea += c.columns * c.rows;
    assert(cellsArea == 144 && filled[0] == holey[0]);
    std::vector<Cell> diagonal = {{1, 1, 1, 1}, {0, 1, 0, 1}};
    auto diagonalFilled = fillingHoles(diagonal);
    assert(!cellOverlaps(diagonalFilled[0], diagonalFilled[1]));

    Cell malformed{-1, 4, 0, 12};
    assert(fillingHoles({malformed}) == std::vector<Cell>{malformed});
    assert(!gridFrames({malformed}, area, gap));
    assert(gridValid({Cell{0, 12, 0, 12}}));
    assert(!gridValid({Cell{0, 13, 0, 1}}));
    assert(!cellsFor({at(100, 100, 900, 700), at(200, 200, 800, 600)}, monitor, gap));  // overlap is no grid

    // ---- Reading an arrangement ----
    Rects exact = frames(3, LayoutKind::Columns, monitor, gap);
    Rects rough;
    for (const Rect& r : exact) rough.push_back({r.left + 12, r.top - 9, r.right - 6, r.bottom - 4});
    Reading roughReading = readArrangement(rough, monitor, gap);
    assert(roughReading.kind == LayoutKind::Columns &&
           (roughReading.order == std::vector<int>{0, 1, 2}));

    Rects focusFrames = frames(3, LayoutKind::Focus, monitor, gap);
    Reading focusReading =
        readArrangement({focusFrames[1], focusFrames[2], focusFrames[0]}, monitor, gap);
    assert(focusReading.kind == LayoutKind::Focus && focusReading.order[0] == 2);
    assert((std::set<int>(focusReading.order.begin(), focusReading.order.end()) ==
            std::set<int>{0, 1, 2}));

    std::vector<Rect> loose = {at(100, 200, 800, 700), at(900, 120, 2000, 1320), at(300, 800, 800, 1200)};
    Reading looseReading = readArrangement(loose, monitor, gap);
    assert(looseReading.kind == LayoutKind::Custom && looseReading.cells && looseReading.cells->size() == 3);

    Rects stackFrames = frames(4, LayoutKind::Stack, monitor, gap);
    assert(readArrangement(stackFrames, monitor, gap).kind == LayoutKind::Stack);
    std::vector<Rect> cascade = {at(100, 100, 1000, 800), at(140, 140, 1040, 840), at(180, 180, 1080, 880)};
    assert(readArrangement(cascade, monitor, gap).kind == LayoutKind::Saved);
    assert(readArrangement({area}, area, gap).kind == LayoutKind::Focus);
    assert(readArrangement({}, area, gap).kind == LayoutKind::Saved);

    // ---- Learning rooms ----
    Rects twoColumns = frames(2, LayoutKind::Columns, monitor, gap);
    std::vector<LiveWindow> sideBySide = {
        live(101, L"app.a", L"A", twoColumns[1]),
        live(102, L"app.b", L"B", twoColumns[0]),
    };
    Room build;
    build.name = L"Build";
    build.windows = {roomWindow(L"app.gone", L"Closed", 99)};
    auto remembered = learnRoom(build, sideBySide, build.windows, monitorDisplay, false, gap,
                                std::vector<Size>(2), false);
    assert(remembered.second.kind == LayoutKind::Columns);
    assert(remembered.first.windows.size() == 3);
    assert(remembered.first.windows[0].app == L"app.b" && remembered.first.windows[1].app == L"app.a" &&
           remembered.first.windows[2].app == L"app.gone");
    assert(remembered.first.layoutOn(L"monitor") == LayoutKind::Columns);
    assert(remembered.first.layoutOn(L"laptop") == LayoutKind::Auto);
    auto reordered = learnRoom(build, sideBySide, {}, monitorDisplay, false, gap, std::vector<Size>(2), true);
    assert(reordered.second.kind == LayoutKind::Columns);  // picker order wins
    assert(reordered.first.windows[0].app == L"app.a");
    std::vector<LiveWindow> pickedCascade = {live(1, L"app.0", L"", at(100, 100, 1000, 800)),
                                             live(2, L"app.1", L"", at(140, 100, 1040, 800))};
    assert(learnRoom(build, pickedCascade, {}, monitorDisplay, false, gap, {}, true).second.kind ==
           LayoutKind::Auto);
    assert(remembered.first.windows[0].unitFrame.x >= 0);

    std::vector<LiveWindow> looseLive;
    for (size_t i = 0; i < loose.size(); ++i) looseLive.push_back(live(i + 1, L"app." + std::to_wstring(i), L"", loose[i]));
    auto customLearned = learnRoom(build, looseLive, {}, monitorDisplay, false, gap, {}, false);
    assert(customLearned.first.windows.size() == 3 && customLearned.first.windows[0].cell);
    assert(frameIn(customLearned.first.windows[0].unitFrame, monitor) == loose[0]);
    auto span = learnRoom(build, sideBySide, {}, monitorDisplay, true, gap, {}, false);
    assert(span.second.kind == LayoutKind::Auto);

    // ---- Matching ----
    Window chrome42 = roomWindow(L"chrome", L"Old title", 42);
    std::vector<LiveWindow> chromeLive = {live(7, L"chrome", L"Old title"), live(42, L"chrome", L"Other")};
    assert(matchWindows({chrome42}, chromeLive)[0] == 1);  // window handle wins over title

    Window figma1 = roomWindow(L"figma", L"Design \u2014 Flows v3", 1);
    Window figma2 = roomWindow(L"figma", L"Portfolio \u2014 Case studies", 2);
    std::vector<LiveWindow> figmaLive = {live(90, L"figma", L"Portfolio \u2014 Case studies"),
                                         live(91, L"figma", L"Design \u2014 Flows v4")};
    auto figmaAssigned = matchWindows({figma1, figma2}, figmaLive);
    assert(figmaAssigned[0] == 1 && figmaAssigned[1] == 0);  // titles find them after relaunch

    Window chromeA = roomWindow(L"chrome", L"A", 0), chromeB = roomWindow(L"chrome", L"B", 0),
           chromeC = roomWindow(L"chrome", L"C", 0);
    auto partial = matchWindows({chromeA, chromeB, chromeC},
                                {live(1, L"chrome", L"Z"), live(2, L"chrome", L"B")});
    assert(partial[1] == 1 && partial[2] == -1 && partial[0] == 0);  // no window is used twice
    assert(matchWindows({roomWindow(L"teams", L"Chat")}, {live(1, L"chrome", L"Chat")})[0] == -1);
    Window claimedSaved = roomWindow(L"chrome", L"Project A", 1);
    std::vector<LiveWindow> claimedLive = {live(20, L"chrome", L"Project B"), live(30, L"chrome", L"New Tab")};
    assert(matchWindows({claimedSaved}, claimedLive, {20})[0] == 1);
    assert(matchWindows({claimedSaved}, {claimedLive[0]}, {20})[0] == 0);

    // An app picked from the launcher has no exe path yet, so its launched window matches by name.
    Window appOnly;
    appOnly.appId = L"Installed!App";
    appOnly.appName = L"Thing";
    LiveWindow launched = live(70, L"C:\\Apps\\Thing.exe", L"Thing");
    launched.appName = L"Thing";
    assert(matchWindows({appOnly}, {launched})[0] == 0);
    assert(appKey(appOnly.app, appOnly.appId, appOnly.appName) ==
           appKey(launched.app, launched.appId, launched.appName));
    assert(layouts::similarTitle(L"Report \u2014 draft 3", L"Report \u2014 draft 4"));
    assert(layouts::similarTitle(L"Caf\u00e9 Notes", L"cafe notes"));
    assert(!layouts::similarTitle(L"abc", L"abc"));
    assert(!layouts::similarTitle(L"Inbox", L"Calendar"));

    // ---- Parking ----
    Rect screen = at(0, 25, 1728, 1117);
    assert((parkingOrigin(size(800, 600), screen, {}) == Point{1727, 1116}));
    assert((parkingOrigin(size(800, 600), screen, {at(1728, 0, 4288, 1440)}) == Point{-799, 1116}));
    Rect laptopScreen = at(0, 0, 1728, 1117);
    for (const Rect& other : {at(-823, -1418, 2537, 0), at(1728, 0, 4288, 1440), at(0, 1117, 2560, 2557),
                              at(-2560, 0, 0, 1440)}) {
        Point p = parkingOrigin(size(1000, 700), laptopScreen, {other});
        Rect parked{p.x, p.y, p.x + 1000, p.y + 700};
        assert(overlapArea(parked, other) == 0 && overlapArea(laptopScreen, parked) > 0);
    }
    Rect boxedIn1 = at(1728, -2000, 4728, 3000), boxedIn2 = at(-3000, -2000, 0, 3000);
    Point corneredPoint = parkingOrigin(size(1000, 700), laptopScreen, {boxedIn1, boxedIn2});
    Rect cornered{corneredPoint.x, corneredPoint.y, corneredPoint.x + 1000, corneredPoint.y + 700};
    assert(overlapArea(laptopScreen, cornered) > 0);
    Rect gone = at(500, -1200, 2500, -300);
    Rect home = returnFrame(gone, {laptopScreen});
    assert(home.left >= laptopScreen.left && home.top >= laptopScreen.top && home.right <= laptopScreen.right &&
           home.bottom <= laptopScreen.bottom);
    Rect onLaptop = at(100, 100, 900, 700);
    assert(returnFrame(onLaptop, {laptopScreen}) == onLaptop);

    // ---- Plan ----
    Room buildRoom;
    buildRoom.name = L"Build";
    buildRoom.windows = {roomWindow(L"editor", L"main.swift", 11), roomWindow(L"browser", L"Docs", 12),
                         roomWindow(L"gone", L"")};
    std::vector<LiveWindow> desktop = {
        live(12, L"browser", L"Docs"),
        live(13, L"browser", L"Mail"),
        live(11, L"editor", L"main.swift"),
        live(14, L"chat", L"Team"),
        live(15, L"browser", L"Old", at(100, 100, 900, 700), true),
    };
    Plan buildPlan = makePlan(buildRoom, desktop, areaDisplay, gap, {});
    assert(buildPlan.placements.size() == 2);
    assert(buildPlan.placements[0].index == 0 && buildPlan.placements[0].hwnd == 11);
    assert(buildPlan.placements[1].index == 1 && buildPlan.placements[1].hwnd == 12);
    assert(buildPlan.missing == std::vector<int>{2});
    assert(buildPlan.parks == std::vector<unsigned long long>{13});
    assert(buildPlan.keeps == (std::set<std::wstring>{L"editor", L"browser", L"gone"}));
    Rects planAuto = frames(2, LayoutKind::Auto, area, gap);
    assert(buildPlan.placements[0].frame == planAuto[0] && buildPlan.placements[1].frame == planAuto[1]);

    Room columnsRoom = buildRoom;
    columnsRoom.layoutsByDisplay[L"display-a"] = LayoutKind::Columns;
    assert(makePlan(columnsRoom, desktop, areaDisplay, gap, {}).placements[0].frame ==
           frames(2, LayoutKind::Columns, area, gap)[0]);
    assert(makePlan(columnsRoom, desktop, Display{L"other", area, area}, gap, {}).placements[0].frame ==
           planAuto[0]);

    Room savedRoom;
    savedRoom.name = L"Saved";
    savedRoom.layout = LayoutKind::Saved;
    Window savedWindow = roomWindow(L"editor", L"", 11);
    savedWindow.unitFrame = {0.25, 0.25, 0.5, 0.5};
    savedRoom.windows = {savedWindow};
    std::vector<LiveWindow> editorLive = {live(11, L"editor")};
    assert(makePlan(savedRoom, editorLive, areaDisplay, gap, {}).placements[0].frame ==
           frameIn(savedWindow.unitFrame, area));
    savedRoom.windows[0].unitFrame = {0, 0, 2, 2};
    assert(makePlan(savedRoom, editorLive, areaDisplay, gap, {}).placements[0].frame ==
           areaFor(area, gap).canvas);

    Room customRoom;
    customRoom.name = L"Custom";
    customRoom.layout = LayoutKind::Custom;
    customRoom.windows = {roomWindow(L"editor", L"", 11), roomWindow(L"gone", L"")};
    customRoom.windows[0].cell = Cell{0, 6, 0, 12};
    customRoom.windows[1].cell = Cell{6, 6, 0, 12};
    assert(makePlan(customRoom, editorLive, areaDisplay, gap, {}).placements[0].frame ==
           areaFor(area, gap).canvas);

    Room bigRoom = buildRoom;
    bigRoom.layout = LayoutKind::Columns;
    Size big = size(1500, 900);
    assert(makePlan(bigRoom, desktop, areaDisplay, gap, {{L"editor", big}, {L"browser", big}})
               .placements[0].frame ==
           frames(2, LayoutKind::Auto, area, gap, {big, big})[0]);

    // ---- Tab's choices ----
    Room three;
    three.name = L"Three";
    three.windows = {roomWindow(L"app.0", L"", 1), roomWindow(L"app.1", L"", 2),
                     roomWindow(L"app.2", L"", 3)};
    std::vector<LiveWindow> threeLive = {live(1, L"app.0"), live(2, L"app.1"), live(3, L"app.2")};
    auto choices = layoutChoices(three, threeLive, monitorDisplay, gap, {});
    assert(!choices.empty() && choices[0] == LayoutKind::Auto && choices.size() > 1);
    assert(std::find(choices.begin(), choices.end(), LayoutKind::Focus) == choices.end());
    assert(std::find(choices.begin(), choices.end(), LayoutKind::Stack) == choices.end());
    assert(std::find(choices.begin(), choices.end(), LayoutKind::Saved) == choices.end());
    assert(std::find(choices.begin(), choices.end(), LayoutKind::Custom) == choices.end());
    std::vector<Rects> seen;
    for (LayoutKind kind : choices)
        if (kind != LayoutKind::Auto) {
            Rects rects = planFrames(three, {0, 1, 2}, kind, monitor, gap, {});
            assert(std::find(seen.begin(), seen.end(), rects) == seen.end());
            seen.push_back(rects);
        }
    Room one = three;
    one.windows.resize(1);
    assert((layoutChoices(one, {threeLive[0]}, monitorDisplay, gap, {}) ==
            std::vector<LayoutKind>{LayoutKind::Auto}));
    Room stacked = three;
    stacked.layout = LayoutKind::Stack;
    auto stackedChoices = layoutChoices(stacked, threeLive, monitorDisplay, gap, {});
    assert(std::find(stackedChoices.begin(), stackedChoices.end(), LayoutKind::Stack) != stackedChoices.end());
    assert(nextLayout(LayoutKind::Auto, {LayoutKind::Auto, LayoutKind::Focus, LayoutKind::Grid}, false) ==
           LayoutKind::Focus);
    assert(nextLayout(LayoutKind::Auto, {LayoutKind::Auto, LayoutKind::Focus, LayoutKind::Grid}, true) ==
           LayoutKind::Grid);
    assert(nextLayout(LayoutKind::Columns, {LayoutKind::Auto, LayoutKind::Focus}, false) == LayoutKind::Focus);
    assert(!nextLayout(LayoutKind::Auto, {LayoutKind::Auto}, false));
    (void)twoColumns;

    // ---- rooms.ini, validation, lookup and ordering ----
    Room design;
    design.name = L"Design";
    design.layout = LayoutKind::Grid;
    design.layoutsByDisplay[L"abc"] = LayoutKind::Stack;
    design.lastEntered = 30;
    Window designWindow = roomWindow(L"figma", L"Flows");
    designWindow.cell = Cell{0, 12, 0, 12};
    designWindow.unitFrame = {0.1, 0.2, 0.5, 0.25};
    design.windows = {designWindow};
    std::vector<Room> source = {design};
    std::wstring text = writeRooms(source);
    auto parsed = parseRooms(text);
    assert(parsed.size() == 1 && parsed[0] == design);
    assert(design.layoutOn(L"ABC") == LayoutKind::Stack);
    assert(design.layoutOn(L"none") == LayoutKind::Grid);
    assert(id(design.name) == L"room:Design");
    assert(findByName(parsed, L" design ") == 0 && findByName(parsed, L"missing") == -1);
    assert(findById(parsed, L"room:DESIGN") == 0 && findById(parsed, L"layout:Design") == -1);
    assert(summary(design) == L"1 windows");

    const wchar_t raw[] = L"\uFEFF; comment\r\n"
                          L"  [ Zeta ]  \r\n"
                          L"layout=columns\r\n"
                          L"entered=20\r\n"
                          L"display.DISPLAY1=grid\r\n"
                          L"display.BAD=nonsense\r\n"
                          L"1.app=C:\\B.exe\r\n"
                          L"1.appName=Beta\r\n"
                          L"1.frame=0.1,0.2,0.5,0.5\r\n"
                          L"1.cell=0,6,0,12\r\n"
                          L"2.app=\r\n"
                          L"3.app=C:\\Bad.exe\r\n"
                          L"3.frame=2,0,0,0\r\n"
                          L"3.cell=-1,4,0,12\r\n"
                          L"\r\n"
                          L"[alpha]\r\n"
                          L"layout=bogus\r\n"
                          L"1.appId=Some!App\r\n"
                          L"1.frame=bad\r\n"
                          L"\r\n"
                          L"[ALPHA]\r\n"
                          L"1.app=C:\\Dup.exe\r\n"
                          L"[Empty]\r\n";
    auto hand = parseRooms(raw);
    assert(hand.size() == 2);
    assert(hand[0].name == L"alpha" && hand[0].layout == LayoutKind::Auto);
    assert(hand[0].windows.size() == 1 && hand[0].windows[0].appId == L"Some!App");
    assert(hand[0].windows[0].appName == L"Some!App");
    assert(hand[0].windows[0].unitFrame == UnitFrame{});
    assert(hand[1].name == L"Zeta" && hand[1].layout == LayoutKind::Columns && hand[1].lastEntered == 20);
    assert(hand[1].layoutOn(L"display1") == LayoutKind::Grid);
    assert(hand[1].windows.size() == 2);
    assert(hand[1].windows[0].app == L"C:\\B.exe" && (hand[1].windows[0].cell == Cell{0, 6, 0, 12}));
    assert(hand[1].windows[1].unitFrame == UnitFrame{});
    assert(hand[1].windows[1].cell == std::nullopt);
    assert(parseRooms(L"").empty());
    assert(parseRooms(L"; only comments\n[NoWindows]\n").empty());

    // Validation trims names, drops empty windows, rejects empty, duplicate and NUL names.
    Room draft;
    draft.name = L" Design ";
    draft.windows = {roomWindow(L"figma", L"", 1), roomWindow(L" ")};
    auto others = std::vector<Room>{design};
    assert(validateRoom(others, draft, L"Design") == Validation::Ok);
    assert(draft.name == L"Design" && draft.windows.size() == 1);
    Room duplicate;
    duplicate.name = L"design";
    duplicate.windows = {roomWindow(L"a")};
    assert(validateRoom(others, duplicate) == Validation::DuplicateName);
    Room blank;
    blank.name = L"  ";
    blank.windows = {roomWindow(L"a")};
    assert(validateRoom({}, blank) == Validation::EmptyName);
    Room empty;
    empty.name = L"X";
    assert(validateRoom({}, empty) == Validation::NoWindows);
    Room nul;
    nul.name = std::wstring(L"A\0B", 3);
    nul.windows = {roomWindow(L"a")};
    assert(validateRoom({}, nul) == Validation::InvalidCharacter);

    // Recency, previous room, search by name or app, claimed handles.
    Room older, newer, never;
    older.name = L"B";
    older.lastEntered = 10;
    older.windows = {roomWindow(L"mail", L"", 5)};
    newer.name = L"A";
    newer.lastEntered = 20;
    newer.windows = {roomWindow(L"editor", L"", 6)};
    never.name = L"0";
    never.windows = {roomWindow(L"notes", L"", 7)};
    std::vector<Room> library = {older, never, newer};
    auto byRecent = search(library, L"");
    assert(byRecent.size() == 3 && byRecent[0] == 2 && byRecent[1] == 0 && byRecent[2] == 1);
    assert(previous(library, L"A") == 0);
    assert(previous(library, L"") == 2);
    assert(previous({never, newer}, L"A") == -1);
    auto byApp = search(library, L"mail");
    assert(byApp.size() == 1 && byApp[0] == 0);
    auto byName = search(library, L"0");
    assert(!byName.empty() && byName[0] == 1);
    assert(claimedHwnds(library, L"A") == (std::set<unsigned long long>{5, 7}));
    assert(claimedHwnds(library).size() == 3);

    // ---- Parking ledger and minimum sizes ----
    LedgerEntry parked;
    parked.hwnd = 5;
    parked.app = L"chrome";
    parked.appName = L"chrome";
    parked.title = L"X";
    parked.frame = at(1, 2, 4, 6);
    const std::wstring ledgerText = writeLedger({parked});
    auto ledgerParsed = parseLedger(ledgerText);
    assert(ledgerParsed.size() == 1 && ledgerParsed[0] == parked);

    wchar_t temp[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, temp);
    std::wstring ledgerPath = std::wstring(temp) + L"nanocast-rooms-ledger-test.ini";
    DeleteFileW(ledgerPath.c_str());
    Ledger ledger;
    assert(ledger.entries.empty());
    assert(ledger.record(parked, ledgerPath));
    LedgerEntry again = parked;
    again.frame = at(5000, 5000, 5003, 5004);
    assert(ledger.record(again, ledgerPath));
    assert(ledger.find(5, false) && ledger.find(5, false)->frame == parked.frame);
    Ledger reloaded = Ledger::load(ledgerPath);
    assert(reloaded.entries.size() == 1 && reloaded.entries[0] == parked);
    ledger.forget({5}, ledgerPath);
    assert(Ledger::load(ledgerPath).entries.empty());
    std::wstring badPath = std::wstring(temp) + L"nanocast-no-such-dir\\ledger.ini";
    Ledger unwritable;
    assert(!unwritable.record(parked, badPath));
    DeleteFileW(ledgerPath.c_str());

    MinimumStore minimums;
    assert(minimums.sizeFor(L"app").width == 0);
    assert(minimums.learn(size(900, 0), L"app"));
    assert(!minimums.learn(size(800, 0), L"app"));
    assert(minimums.learn(size(0, 600), L"app"));
    assert(!minimums.learn(size(0, 0), L"app"));
    MinimumStore minimumsReloaded = MinimumStore::parse(minimums.serialize());
    assert(minimumsReloaded.sizeFor(L"app") == size(900, 600));

    std::puts("rooms_test: all passed");
}
