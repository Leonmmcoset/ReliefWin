/*
 * PROJECT:     ReliefWin API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     ReliefUI C ABI, ownership, painting and native control contracts
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include <reliefui.h>
#include <stdio.h>
#include <limits.h>

static unsigned Checks, Failures;
static RUI_HANDLE Frame;
static unsigned Created, Painted, Commands;
static HRESULT BusyResult, BorrowedResult;
static unsigned TabEvents;
static HRESULT ReapplyResult;

static void CALLBACK TabEvent(PVOID context, UINT event, INT first, INT second, POINT point)
{
    UNREFERENCED_PARAMETER(context);
    UNREFERENCED_PARAMETER(event);
    UNREFERENCED_PARAMETER(first);
    UNREFERENCED_PARAMETER(second);
    UNREFERENCED_PARAMETER(point);
    ++TabEvents;
}

static LRESULT CALLBACK Reenter(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    if (message == WM_SETFONT)
    {
        RemoveWindowSubclass(window, Reenter, id);
        ReapplyResult = RuiApplyControlTheme(window, (RUI_HANDLE)data);
    }
    return DefSubclassProc(window, message, wp, lp);
}

static LRESULT CALLBACK DestroyDuringUpdate(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    UNREFERENCED_PARAMETER(data);
    if (message == WM_SETFONT)
    {
        RemoveWindowSubclass(window, DestroyDuringUpdate, id);
        DestroyWindow(window);
        return 0;
    }
    return DefSubclassProc(window, message, wp, lp);
}

static void Check(BOOL condition, const char *name)
{
    ++Checks;
    if (!condition) ++Failures;
    printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
    fflush(stdout);
}

static LRESULT CALLBACK Message(PVOID context, HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    UNREFERENCED_PARAMETER(context);
    UNREFERENCED_PARAMETER(window);
    if (message == WM_APP + 1) { BusyResult = RuiDestroyObject(Frame); return 0; }
    if (message == WM_COMMAND) ++Commands;
    return RuiProcessFrameMessage(Frame, message, wp, lp);
}

static void CALLBACK OnCreate(PVOID context) { UNREFERENCED_PARAMETER(context); ++Created; }

static void CALLBACK OnPaint(PVOID context, RUI_HANDLE canvas, const RECT *rect)
{
    RUI_DRAW draw = { sizeof(draw), RUI_DRAW_FILL };
    UNREFERENCED_PARAMETER(context);
    draw.Bounds = *rect;
    draw.Color = RGB(230, 240, 250);
    RuiDraw(canvas, &draw);
    BorrowedResult = RuiDestroyObject(canvas);
    ++Painted;
}

static DWORD WINAPI WrongThread(PVOID context)
{
    RUI_HANDLE handle = (RUI_HANDLE)context;
    RUI_THEME_STATE state = { sizeof(state) };
    return RuiGetTheme(handle, &state) == RPC_E_WRONG_THREAD &&
           RuiDestroyObject(handle) == RPC_E_WRONG_THREAD ? 0 : 1;
}

static void ThemeTests(void)
{
    RUI_HANDLE theme = NULL, next = NULL;
    RUI_THEME_STATE state = { sizeof(state) };
    RUI_THEME_OPTIONS options = { sizeof(options), RUI_THEME_DARK_PREFERENCE | RUI_THEME_REFRESH, NULL, 0, FALSE, 1 };
    HANDLE worker;
    DWORD exitCode = 1;
    Check(RuiGetVersion() == RUI_ABI_VERSION, "ABI version");
    Check(FAILED(RuiInitialize(RUI_ABI_VERSION + 1)), "unsupported ABI is rejected");
    Check(RuiInitialize(RUI_ABI_VERSION) == S_OK, "initialize shared runtime");
    Check(RuiCreateTheme(NULL) == E_POINTER, "missing theme output");
    Check(RuiCreateTheme(&theme) == S_OK && theme != NULL, "create opaque theme");
    Check(RuiSetTheme(theme, &options) == S_OK && RuiGetTheme(theme, &state) == S_OK &&
          (state.Flags & RUI_STATE_DARK), "explicit dark palette");
    options.DarkPreference = 0;
    Check(RuiSetTheme(theme, &options) == S_OK && RuiGetTheme(theme, &state) == S_OK &&
          !(state.Flags & RUI_STATE_DARK), "explicit light palette");
    options.Mask = RUI_THEME_DPI;
    options.Dpi = 144;
    Check(RuiSetTheme(theme, &options) == S_OK && RuiGetTheme(theme, &state) == S_OK && state.Dpi == 144,
          "DPI update and font creation");
    Check(GetObjectType(state.Fonts[RUI_TEXT_BODY]) == OBJ_FONT, "font belongs to live theme");
    state.Size--;
    Check(RuiGetTheme(theme, &state) == E_INVALIDARG, "structure size validation");
    state.Size = sizeof(state);
    options.Mask = 0x80000000;
    Check(RuiSetTheme(theme, &options) == E_INVALIDARG, "unknown flags rejected");
    worker = CreateThread(NULL, 0, WrongThread, theme, 0, NULL);
    Check(worker != NULL, "start ownership test thread");
    if (worker)
    {
        WaitForSingleObject(worker, INFINITE);
        GetExitCodeThread(worker, &exitCode);
        CloseHandle(worker);
    }
    Check(exitCode == 0 && RuiGetTheme(theme, &state) == S_OK, "cross-thread calls fail without damaging theme");
    Check(RuiDestroyObject(theme) == S_OK, "destroy theme");
    Check(FAILED(RuiGetTheme(theme, &state)) && FAILED(RuiDestroyObject(theme)), "stale handle rejected");
    Check(RuiCreateTheme(&next) == S_OK && next != theme, "new object does not reuse a stale token");
    RuiDestroyObject(next);
}

static void PaintTests(void)
{
    HDC target = CreateCompatibleDC(NULL), dc = NULL;
    BITMAPINFO info = { { sizeof(BITMAPINFOHEADER), 64, -64, 1, 32, BI_RGB } };
    void *bits = NULL;
    HBITMAP bitmap = CreateDIBSection(target, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ old = SelectObject(target, bitmap);
    RECT rect = { 0, 0, 64, 64 }, bad = { 10, 10, 0, 0 };
    RUI_HANDLE canvas = NULL;
    RUI_DRAW draw = { sizeof(draw), RUI_DRAW_FILL, { 0, 0, 64, 64 }, RGB(20, 40, 60) };
    HICON icon = NULL;
    RECT overflow = { LONG_MAX, 0, LONG_MIN, 64 };
    Check(RuiCreateCanvas(target, &bad, &canvas) == E_INVALIDARG && !canvas, "negative canvas size rejected");
    Check(RuiCreateCanvas(target, &rect, &canvas) == S_OK, "create canvas");
    Check(RuiDraw(canvas, &draw) == S_OK && RuiGetCanvasDC(canvas, &dc) == S_OK &&
          GetPixel(dc, 32, 32) == draw.Color, "drawing changes actual pixels");
    draw.Kind = RUI_DRAW_PANEL;
    draw.Color = RGB(80, 100, 120);
    draw.Radius = 8;
    Check(RuiDraw(canvas, &draw) == S_OK && RuiFlushCanvas(canvas) == S_OK &&
          GetPixel(dc, 32, 32) == draw.Color, "rounded panel drawing");
    draw.Bounds = overflow;
    Check(RuiDraw(canvas, &draw) == E_INVALIDARG, "inverted drawing range cannot overflow");
    draw.Bounds = rect;
    draw.Kind = RUI_DRAW_LINE;
    draw.Bounds = (RECT){ 8, 8, 48, 48 };
    draw.Color = RGB(220, 10, 20);
    Check(RuiDraw(canvas, &draw) == S_OK && RuiFlushCanvas(canvas) == S_OK &&
          GetPixel(dc, 28, 28) != RGB(80, 100, 120) && GetPixel(dc, 12, 40) == RGB(80, 100, 120),
          "diagonal line draws a stroke instead of filling its bounds");
    draw.Kind = RUI_DRAW_PANEL;
    draw.Bounds = rect;
    draw.Color = RGB(80, 100, 120);
    RuiDraw(canvas, &draw);
    draw.Kind = 0xffffffff;
    Check(RuiDraw(canvas, &draw) == E_INVALIDARG, "unknown drawing operation rejected");
    Check(RuiDestroyObject(canvas) == S_OK && GetPixel(target, 32, 32) == RGB(80, 100, 120),
          "canvas completion presents pixels");
    Check(RuiCreateIcon(L"settings_20_regular", 20, RGB(0, 0, 0), &icon) == S_OK && icon,
          "genuine Fluent icon available");
    if (icon) DestroyIcon(icon);
    Check(FAILED(RuiCreateIcon(L"no-such-icon", 20, 0, &icon)) && !icon, "missing icon fails explicitly");
    Check(RuiCreateIcon(L"settings_20_regular", INT_MAX, 0, &icon) == E_INVALIDARG, "icon arithmetic limit");
    SelectObject(target, old);
    DeleteObject(bitmap);
    DeleteDC(target);
}

static void WindowTests(void)
{
    RUI_FRAME_CALLBACKS callbacks = { sizeof(callbacks), NULL, Message, OnCreate, NULL, OnPaint };
    RUI_WINDOW_OPTIONS window = { sizeof(window), L"ReliefUI.Runtime.Test", L"ReliefUI test", NULL, 500, 400, SW_HIDE };
    RUI_CONTROL_OPTIONS options = { sizeof(options), RUI_CONTROL_TOGGLE };
    RUI_THEME_STATE state = { sizeof(state) };
    RUI_THEME_OPTIONS change = { sizeof(change), RUI_THEME_DPI, NULL, 144 };
    RUI_HANDLE theme = NULL;
    HWND hwnd = NULL, control = NULL;
    HWND tabWindow = NULL, navigationWindow = NULL, doomed = NULL;
    RUI_HANDLE tabs = NULL, navigation = NULL;
    RUI_TAB_OPTIONS tabOptions = { sizeof(tabOptions) };
    RUI_TAB_ITEM items[] = { { L"First", -1, FALSE }, { L"Second", -1, FALSE } };
    RUI_NAVIGATION_OPTIONS navOptions = { sizeof(navOptions) };
    RUI_NAVIGATION_STATE navState = { sizeof(navState), RUI_NAVIGATION_POSITION | RUI_NAVIGATION_ENABLED,
                                     0, 0, 10, 30, TRUE, FALSE };
    LOGFONTW font;
    HFONT handle;
    Check(RuiCreateFrame(&callbacks, &Frame) == S_OK, "create C callback window object");
    Check(RuiShowFrame(Frame, &window, &hwnd) == S_OK && Created == 1 && IsWindow(hwnd), "create actual window");
    SendMessageW(hwnd, WM_APP + 1, 0, 0);
    Check(BusyResult == HRESULT_FROM_WIN32(ERROR_BUSY), "reentrant destruction rejected during callback");
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    InvalidateRect(hwnd, NULL, TRUE);
    UpdateWindow(hwnd);
    Check(Painted > 0 && BorrowedResult == HRESULT_FROM_WIN32(ERROR_BUSY), "borrowed paint canvas cannot be destroyed");
    Check(RuiCreateTheme(&theme) == S_OK && RuiGetTheme(theme, &state) == S_OK, "control theme");
    options.Parent = hwnd;
    options.Id = 100;
    options.Text = L"Toggle";
    options.Bounds = (RECT){ 20, 80, 220, 112 };
    options.Style = WS_VISIBLE | WS_TABSTOP;
    options.Theme = theme;
    Check(RuiCreateControl(&options, &control) == S_OK && IsWindow(control), "create native toggle");
    SendMessageW(control, BM_CLICK, 0, 0);
    Check(SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED && Commands == 1, "toggle uses native state and command notification");
    handle = (HFONT)SendMessageW(control, WM_GETFONT, 0, 0);
    Check(handle && handle != state.Fonts[RUI_TEXT_BODY], "control owns its font copy");
    Check(RuiSetTheme(theme, &change) == S_OK && RuiApplyControlTheme(control, theme) == S_OK,
          "apply updated DPI to live control");
    SetWindowSubclass(control, Reenter, 1, (DWORD_PTR)theme);
    Check(RuiApplyControlTheme(control, theme) == S_OK && ReapplyResult == HRESULT_FROM_WIN32(ERROR_BUSY),
          "nested font updates are rejected without replacing the live font");
    options.Style |= BS_CHECKBOX;
    Check(RuiCreateControl(&options, &doomed) == S_OK, "create manual checkbox");
    SendMessageW(doomed, BM_CLICK, 0, 0);
    Check(SendMessageW(doomed, BM_GETCHECK, 0, 0) == BST_UNCHECKED,
          "explicit manual checkbox semantics are preserved");
    SetWindowSubclass(doomed, DestroyDuringUpdate, 1, 0);
    Check(RuiApplyControlTheme(doomed, theme) == HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) && !IsWindow(doomed),
          "window destruction during font callback is safe");
    RuiGetTheme(theme, &state);
    tabOptions.Parent = hwnd;
    tabOptions.Font = state.Fonts[RUI_TEXT_BODY];
    tabOptions.ClassName = L"ReliefUI.Runtime.Tabs";
    tabOptions.Event = TabEvent;
    Check(RuiCreateTabBand(&tabOptions, &tabs) == S_OK && RuiGetObjectWindow(tabs, &tabWindow) == S_OK,
          "create shared tab band");
    {
        RUI_TAB_STATE defaultFont = { sizeof(defaultFont), RUI_TAB_FONT };
        Check(RuiUpdateTabBand(tabs, &defaultFont) == S_OK, "NULL tab font selects the system default");
    }
    Check(RuiSetTabs(tabs, items, 2, 0) == S_OK && RuiSetTabs(tabs, items, 2, 2) == E_INVALIDARG,
          "tab selection validates its range");
    MoveWindow(tabWindow, 20, 150, 360, 40, TRUE);
    SendMessageW(tabWindow, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(210, 20));
    SendMessageW(tabWindow, WM_LBUTTONUP, 0, MAKELPARAM(210, 20));
    Check(TabEvents > 0, "tab input reaches the public callback");
    navOptions.Parent = hwnd;
    navOptions.Theme = theme;
    navOptions.BackId = 201;
    navOptions.ForwardId = 202;
    navOptions.BackTip = L"Back";
    navOptions.ForwardTip = L"Forward";
    navOptions.Glyph = RGB(0, 0, 0);
    navOptions.Disabled = RGB(128, 128, 128);
    Check(RuiCreateNavigation(&navOptions, &navigation) == S_OK &&
          RuiGetObjectWindow(navigation, &navigationWindow) == S_OK, "create shared navigation");
    Check(RuiUpdateNavigation(navigation, &navState) == S_OK &&
          SendMessageW(navigationWindow, TB_ISBUTTONENABLED, 201, 0) &&
          !SendMessageW(navigationWindow, TB_ISBUTTONENABLED, 202, 0), "navigation state reaches toolbar buttons");
    RuiDestroyObject(theme);
    handle = (HFONT)SendMessageW(control, WM_GETFONT, 0, 0);
    Check(GetObjectW(handle, sizeof(font), &font) == sizeof(font), "control font survives theme destruction");
    InvalidateRect(tabWindow, NULL, TRUE);
    UpdateWindow(tabWindow);
    Check(IsWindow(tabWindow), "tab band paints after original font destruction");
    Check(RuiDestroyObject(Frame) == S_OK && !IsWindow(hwnd) && !IsWindow(control), "frame destruction removes child windows");
    Frame = NULL;
    Check(GetObjectType(handle) == 0, "control-owned font released on destruction");
    Check(RuiGetObjectWindow(navigation, &navigationWindow) == S_OK && !navigationWindow &&
          RuiGetObjectWindow(tabs, &tabWindow) == S_OK && !tabWindow,
          "child object window handles clear after parent destruction");
    Check(RuiDestroyObject(tabs) == S_OK && RuiDestroyObject(navigation) == S_OK,
          "release child objects after the parent closes");
}

int wmain(void)
{
    ThemeTests();
    PaintTests();
    WindowTests();
    Check(RuiUninitialize() == S_OK && RuiUninitialize() == S_FALSE, "balanced runtime shutdown");
    printf("ReliefUI: %u checks, %u failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
