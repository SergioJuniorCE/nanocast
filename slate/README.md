# Slate

Slate is a header-only Win32 + GDI control layer for small native Windows apps: a dark, accessible look with no framework, runtime or DLL. It was extracted from [NanoCast for Windows](https://github.com/SergioJuniorCE/nanocast-win) (a port of Tinycast) and lives in the [Slate](https://github.com/SergioJuniorCE/slate) repository.

## Headers

- **`theme.h`** — dark palette colors, font helpers (`theme::font`, `theme::iconFont`, `uiFace`, `iconFace`), `mix`, `roundRect`, `tile` and `keycap`.
- **`ui.h`** — `ui::Canvas` (double-buffered anti-aliased rounded shapes, strokes and text into a DIB), dark `frame`/`darkScrollbars`, `setTone`/`setDescription`, framed fields (`field`, `placeField`, `paintFields`), owner-drawn buttons/toggles/segments (`paintButton`, `customDraw`), `keycapField`/`placeKeycap`, `combo`/`placeCombo`, `darkListView`, `paintListItem`, the window-proc tail `handle()` and `enterPressesFocusedButton`.
- **`gridtile.h`** — grid tile sizing and painting (`tileSize`, `cellHeight`, `contentBox`, `fitImage`, `paintGridTile`): placeholder glyph, image contain/fill, inset, labels, hover/selection ring.
- **`gridview.h`** — grid layout and 2D selection arithmetic (`build`, `firstCell`, `move`).
- **`listview.h`** — pure scrolling and section layout math (`groupBySection`, `clampScroll`, `reveal`, `wrap`, `layoutSlots`, `hitSlot`, ...).
- **`shot.h`** — offscreen screenshots: `shot::Surface` (32bpp top-down DIB section + memory DC, `pixel()`, `flush()`) and `shot::save`/`savePng`/`saveBmp` through Windows Imaging Component (WIC).
- **`elements.h`** — flat `Element { key, role, label, text, rect, state }` list, `contains`/`overlaps`/`clipped` rect helpers and `toJson`/`writeJson`.

All headers are header-only, `/W4` clean and allocate nothing while idle: canvases and temporary fonts live only for the paint that needs them.

## Minimal usage

Compile with `/std:c++20 /utf-8 /DUNICODE /D_UNICODE /W4` and an include path to `slate/` (`/Ipath\to\slate`). `ui.h` and `theme.h` carry the `user32`, `gdi32`, `comctl32`, `dwmapi`, `uxtheme` link pragmas, `gridtile.h` adds `msimg32`, and `shot.h` adds `windowscodecs` + `ole32`. Include the Common Controls v6 manifest dependency when you use combo boxes or list views.

```cpp
// Create ordinary Win32 child controls, then attach the Slate paint behaviour.
ui::field(edit);                       // parent paints the rounded frame
ui::keycapField(hotkey, ui::kBg);      // self-painted keycap field
ui::combo(combo, ui::kBg);             // CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS
ui::setDescription(toggle, L"Second line");
ui::frame(hwnd);

LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(h, &ps);
        {
            ui::Canvas c(dc, ps.rcPaint, ui::kBg);
            c.shape(...); c.line(...); c.text(...);
            gridtile::paintGridTile(c.dc, tileRect, nullptr, L"Title", L"Sub",
                                    false, false, dpi, fonts);
            ui::paintFields(c, h, dpi);   // frames the ui::field edits
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE: layout(); return 0;     // ui::placeField/placeKeycap/placeCombo
    }
    if (LRESULT out = 0; ui::handle(h, m, w, l, out, dpi, ui::kBg)) return out;
    return DefWindowProcW(h, m, w, l);
}
```

In the message loop, call `ui::enterPressesFocusedButton(&msg)` before `IsDialogMessageW` so Enter activates the focused button. Apps own their fonts and window state; `ui::handle` covers the common `WM_PAINT`/`WM_NOTIFY`/`WM_DRAWITEM`/`WM_CTLCOLOR*` tail.

## Agent tooling / headless

`shot.h` renders the same paint code with no visible window:

```cpp
shot::Surface img;
img.create(720, 480, theme::kBg);
paintScene(img.dc(), RECT{0, 0, 720, 480});  // shared with WM_PAINT
img.flush();
COLORREF p = img.pixel(x, y);                // self-check pixels
shot::save(img, L"out.png");                 // WIC PNG; a .bmp path saves BMP
```

Controls that need an HWND for text/font/state can live in a hidden owner window (never shown) and be painted with `ui::paintButton`, `ui::paintKeycaps`, `ui::paintCombo` into the memory DC — see the demo. `elements.h` turns the same paint rects into an agent-readable tree:

```cpp
std::vector<elements::Element> items;
items.push_back({L"save", L"button", L"Save", L"Save", saveRect, L"enabled primary"});
elements::writeJson(L"out.json", items);
```

`examples/slate-demo` shows the CLI convention: `--list-scenes`, `--scene NAME`, `--snap out.png` (alias `--render`), `--tree out.json`, `--scale N`, `--settle`, `--self-test`. Every headless run renders offscreen, runs pixel checks and returns non-zero on failure; no flag shows a window.

## What stays app-side

NanoCast's command/search/extension/clipboard logic, the borderless acrylic palette shell, tray icon, global hotkeys, Ctrl+K actions popover and extension protocol stay in NanoCast's `src/`. Apps bring their own state, layout, fonts, window classes, event handling and persistence; Slate only paints and wires the standard Win32 controls.

## Demo

`examples/slate-demo/` has its own `main.cpp` and `build.bat`, includes only `slate/` headers and builds a standalone windowed app:

```bat
cmd /c examples\slate-demo\build.bat
examples\slate-demo\build\slate-demo.exe --snap out.png --tree out.json
```
