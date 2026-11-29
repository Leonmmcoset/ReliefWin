/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Header-only C++ conveniences over the ReliefUI C ABI
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#pragma once
#include <reliefui.h>
#include <windowsx.h>
#include <gdiplus.h>
#include <dwmapi.h>

#define SHELLFRAME_CUSTOM_CAPTION_BUTTONS 0

namespace ReliefUI
{

enum class TextStyle { Caption, Body, BodyStrong, Subtitle, Title, Count };
enum class GlassTone { Text, TextSecondary, TextDisabled, Hover, Selected, Stroke, Clear };
enum class CaptionButton { None, Minimize, Maximize, Close };
using Palette = RUI_PALETTE;
using BandPalette = RUI_BAND_PALETTE;
using TabBandItem = RUI_TAB_ITEM;

inline BOOL Startup() { return SUCCEEDED(RuiInitialize(RUI_ABI_VERSION)); }
inline void Shutdown() { RuiUninitialize(); }

class Theme
{
public:
    Theme() : m_Owned(true) { RuiCreateTheme(&m_Handle); }
    explicit Theme(RUI_HANDLE handle) : m_Handle(handle), m_Owned(false) {}
    ~Theme() { if (m_Owned && m_Handle) RuiDestroyObject(m_Handle); }
    Theme(const Theme &) = delete;
    Theme &operator=(const Theme &) = delete;
    RUI_HANDLE Handle() const { return m_Handle; }
    void Update(HWND hwnd) { Set(RUI_THEME_REFRESH, hwnd); }
    void SetDpi(UINT dpi) { Set(RUI_THEME_DPI, NULL, dpi ? dpi : 96); }
    void SetFollowSystemColors(BOOL value) { Set(RUI_THEME_FOLLOW_SYSTEM, NULL, 0, value); }
    void SetDarkPreference(int value) { Set(RUI_THEME_DARK_PREFERENCE, NULL, 0, FALSE, value); }
    BOOL UpdateMaterial(HWND hwnd) { return Set(RUI_THEME_MATERIAL, hwnd) == S_OK; }
    BOOL IsDark() const { return (State().Flags & RUI_STATE_DARK) != 0; }
    BOOL HasMaterial() const { return (State().Flags & RUI_STATE_MATERIAL) != 0; }
    BOOL IsHighContrast() const { return (State().Flags & RUI_STATE_HIGH_CONTRAST) != 0; }
    UINT Dpi() const { return State().Dpi; }
    int Scale(int value) const { return MulDiv(value, Dpi(), 96); }
    float ScaleF(float value) const { return value * Dpi() / 96.0f; }
    const Palette &Colors() const { return State().Colors; }
    HFONT Font(TextStyle style) const { return (UINT)style < RUI_FONT_COUNT ? State().Fonts[(UINT)style] : NULL; }
private:
    HRESULT Set(DWORD mask, HWND hwnd = NULL, UINT dpi = 0, BOOL follow = FALSE, int dark = -1)
    {
        RUI_THEME_OPTIONS options = { sizeof(options), mask, hwnd, dpi, follow, dark };
        return RuiSetTheme(m_Handle, &options);
    }
    const RUI_THEME_STATE &State() const
    {
        RuiGetTheme(m_Handle, &m_State);
        return m_State;
    }
    RUI_HANDLE m_Handle = NULL;
    bool m_Owned;
    mutable RUI_THEME_STATE m_State = { sizeof(RUI_THEME_STATE), 0, 96 };
};

class Canvas
{
public:
    Canvas(HDC target, const RECT &bounds) : m_Owned(true) { RuiCreateCanvas(target, &bounds, &m_Handle); }
    explicit Canvas(RUI_HANDLE handle) : m_Handle(handle), m_Owned(false) {}
    ~Canvas() { if (m_Owned && m_Handle) RuiDestroyObject(m_Handle); }
    Canvas(const Canvas &) = delete;
    Canvas &operator=(const Canvas &) = delete;
    RUI_HANDLE Handle() const { return m_Handle; }
    HDC Dc() const { HDC dc = NULL; RuiGetCanvasDC(m_Handle, &dc); return dc; }
    void Flush() { RuiFlushCanvas(m_Handle); }
    void Fill(const RECT &rc, COLORREF color) { Draw(RUI_DRAW_FILL, rc, color); }
    void FillRound(const RECT &rc, float radius, COLORREF color) { Draw(RUI_DRAW_ROUND, rc, color, radius); }
    void FrameRound(const RECT &rc, float radius, COLORREF color, float width = 1.0f)
    { Draw(RUI_DRAW_FRAME, rc, color, radius, width); }
    void FillEllipse(const RECT &rc, COLORREF color) { Draw(RUI_DRAW_ELLIPSE, rc, color); }
    void FillPanel(const RECT &rc, float radius, COLORREF color) { Draw(RUI_DRAW_PANEL, rc, color, radius); }
    void Line(int x1, int y1, int x2, int y2, COLORREF color) { RECT rc = { x1, y1, x2, y2 }; Draw(RUI_DRAW_LINE, rc, color); }
    void Text(LPCWSTR text, const RECT &rc, HFONT font, COLORREF color, UINT format)
    { Draw(RUI_DRAW_TEXT, rc, color, 0, 0, text, font, format); }
    void Icon(LPCWSTR name, const RECT &rc, COLORREF color) { Draw(RUI_DRAW_ICON, rc, color, 0, 0, name); }
    void SetClip(const RECT &rc) { Draw(RUI_DRAW_CLIP, rc, 0); }
    void ResetClip() { RECT rc = {}; Draw(RUI_DRAW_RESET_CLIP, rc, 0); }
    SIZE MeasureText(LPCWSTR text, HFONT font) { SIZE size = {}; RuiMeasureText(m_Handle, text, font, &size); return size; }
private:
    void Draw(UINT kind, const RECT &rc, COLORREF color, float radius = 0, float width = 1,
              LPCWSTR text = NULL, HFONT font = NULL, UINT format = 0)
    {
        RUI_DRAW draw = { sizeof(draw), kind, rc, color, radius, width, font, text, format };
        RuiDraw(m_Handle, &draw);
    }
    RUI_HANDLE m_Handle = NULL;
    bool m_Owned;
};

inline HICON CreateGlyphIcon(LPCWSTR name, int size, COLORREF color)
{ HICON icon = NULL; RuiCreateIcon(name, size, color, &icon); return icon; }
inline void FillRoundSmooth(HDC dc, const RECT &rc, float radius, COLORREF color)
{ RuiFillRound(dc, &rc, radius, color); }
inline void FillRoundGlass(HDC dc, const RECT &rc, float radius, COLORREF color, BYTE opacity)
{ RuiFillGlass(dc, &rc, radius, color, opacity); }
inline void GetBandPalette(BandPalette *palette) { RuiGetBandPalette(palette, sizeof(*palette)); }
inline void FillIcon(Gdiplus::Graphics &graphics, LPCWSTR name, const Gdiplus::RectF &rc, COLORREF color)
{
    int size = (int)(rc.Width < rc.Height ? rc.Width : rc.Height);
    HICON icon = CreateGlyphIcon(name, size, color);
    if (!icon) return;
    Gdiplus::Bitmap *bitmap = Gdiplus::Bitmap::FromHICON(icon);
    if (bitmap) { graphics.DrawImage(bitmap, rc); delete bitmap; }
    DestroyIcon(icon);
}

class NavigationButtons
{
public:
    NavigationButtons() = default;
    ~NavigationButtons() { Destroy(); }
    NavigationButtons(const NavigationButtons &) = delete;
    NavigationButtons &operator=(const NavigationButtons &) = delete;
    BOOL Create(HWND parent, const Theme &theme, UINT back, UINT forward, LPCWSTR backTip, LPCWSTR forwardTip,
                COLORREF glyph, COLORREF disabled)
    {
        Destroy();
        RUI_NAVIGATION_OPTIONS options = { sizeof(options), parent, theme.Handle(), back, forward, backTip, forwardTip, glyph, disabled };
        return SUCCEEDED(RuiCreateNavigation(&options, &m_Handle));
    }
    void Destroy() { if (m_Handle && SUCCEEDED(RuiDestroyObject(m_Handle))) m_Handle = NULL; }
    void SetColors(COLORREF glyph, COLORREF disabled)
    { RUI_NAVIGATION_STATE state = { sizeof(state), RUI_NAVIGATION_COLORS, glyph, disabled }; RuiUpdateNavigation(m_Handle, &state); }
    void Place(int left, int centerY)
    { RUI_NAVIGATION_STATE state = { sizeof(state), RUI_NAVIGATION_POSITION, 0, 0, left, centerY }; RuiUpdateNavigation(m_Handle, &state); }
    void Enable(BOOL back, BOOL forward)
    { RUI_NAVIGATION_STATE state = { sizeof(state), RUI_NAVIGATION_ENABLED, 0, 0, 0, 0, back, forward }; RuiUpdateNavigation(m_Handle, &state); }
    BOOL OnNotify(const NMHDR *header, LRESULT *result, COLORREF background)
    { return RuiNavigationNotify(m_Handle, header, background, result) == S_OK; }
    HWND Window() const { HWND hwnd = NULL; RuiGetObjectWindow(m_Handle, &hwnd); return hwnd; }
private:
    RUI_HANDLE m_Handle = NULL;
};

class FrameWindow
{
private:
    static RUI_HANDLE Make(FrameWindow *self)
    {
        RUI_FRAME_CALLBACKS callbacks = { sizeof(callbacks), self, Message, Created, Layout, Paint, Changed, Caption, Metric };
        RUI_HANDLE handle = NULL;
        RuiCreateFrame(&callbacks, &handle);
        return handle;
    }
    static LRESULT CALLBACK Message(PVOID context, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        FrameWindow *self = (FrameWindow *)context;
        self->m_hwnd = hwnd;
        LRESULT result = self->HandleMessage(msg, wp, lp);
        if (msg == WM_NCDESTROY) self->m_hwnd = NULL;
        return result;
    }
    static void CALLBACK Created(PVOID context) { ((FrameWindow *)context)->OnCreate(); }
    static void CALLBACK Layout(PVOID context, const RECT *rc) { ((FrameWindow *)context)->OnLayout(*rc); }
    static void CALLBACK Paint(PVOID context, RUI_HANDLE handle, const RECT *rc)
    { Canvas canvas(handle); ((FrameWindow *)context)->OnPaint(canvas, *rc); }
    static void CALLBACK Changed(PVOID context) { ((FrameWindow *)context)->OnThemeChanged(); }
    static BOOL CALLBACK Caption(PVOID context, POINT point) { return ((FrameWindow *)context)->IsCaptionClient(point); }
    static INT CALLBACK Metric(PVOID context, UINT metric)
    {
        FrameWindow *self = (FrameWindow *)context;
        switch (metric)
        {
            case RUI_METRIC_CAPTION_HEIGHT: return self->CaptionHeight();
            case RUI_METRIC_GLASS_WIDTH: return self->GlassWidth();
            case RUI_METRIC_GLASS_TOP: return self->GlassTop();
            case RUI_METRIC_CAPTION_BUTTON_HEIGHT: return self->CaptionButtonHeight();
            case RUI_METRIC_CLIENT_CAPTION: return self->UsesClientCaption();
        }
        return 0;
    }
    RUI_FRAME_STATE State() const { RUI_FRAME_STATE state = { sizeof(state) }; RuiGetFrame(m_Handle, &state); return state; }
    RUI_HANDLE m_Handle;
public:
    FrameWindow() : m_Handle(Make(this)), m_Theme(m_Handle) {}
    virtual ~FrameWindow() { if (m_Handle) RuiDestroyObject(m_Handle); }
    FrameWindow(const FrameWindow &) = delete;
    FrameWindow &operator=(const FrameWindow &) = delete;
    HWND Create(LPCWSTR className, LPCWSTR title, HICON icon, int width, int height, int show)
    {
        RUI_WINDOW_OPTIONS options = { sizeof(options), className, title, icon, width, height, show };
        RuiShowFrame(m_Handle, &options, &m_hwnd);
        return m_hwnd;
    }
    HWND Window() const { return m_hwnd; }
    Theme &CurrentTheme() { return m_Theme; }
protected:
    virtual LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp) { return RuiProcessFrameMessage(m_Handle, msg, wp, lp); }
    virtual void OnCreate() {}
    virtual void OnLayout(const RECT &) {}
    virtual void OnPaint(Canvas &canvas, const RECT &client) = 0;
    virtual void OnThemeChanged() {}
    virtual BOOL IsCaptionClient(POINT) { return FALSE; }
    virtual int CaptionHeight() const = 0;
    virtual int GlassWidth() const { return 0; }
    virtual int GlassTop() const { return CaptionHeight(); }
    virtual int CaptionButtonHeight() const { return m_Theme.Scale(32); }
    virtual BOOL UsesClientCaption() const { return TRUE; }
    LRESULT DefaultProc(UINT msg, WPARAM wp, LPARAM lp) { return RuiDefaultFrameProc(m_Handle, msg, wp, lp); }
    void Invalidate(const RECT *rc = NULL) { RuiInvalidateFrame(m_Handle, rc); }
    const RECT &PaintRect() const { m_Paint = State().PaintBounds; return m_Paint; }
    void PaintCaptionButtons(Canvas &canvas, const RECT &client, COLORREF background)
    { RuiDrawCaption(m_Handle, canvas.Handle(), &client, background); }
    RECT CaptionButtonRect(CaptionButton button) const { RECT rc = {}; RuiGetCaptionButton(m_Handle, (UINT)button, &rc); return rc; }
    int CaptionButtonsWidth() const { return State().CaptionButtonsWidth; }
    BOOL ClientCaption() const { return State().ClientCaption; }
    BOOL IsActive() const { return State().Active; }
    COLORREF Glass(GlassTone tone) const { COLORREF color = 0; RuiGetFrameColor(m_Handle, (UINT)tone, &color); return color; }
    COLORREF GlassTint(BYTE opacity) const
    {
        COLORREF back = Glass(GlassTone::Clear), ink = Glass(GlassTone::Text);
        return RGB((GetRValue(ink) * opacity + GetRValue(back) * (255 - opacity)) / 255,
                   (GetGValue(ink) * opacity + GetGValue(back) * (255 - opacity)) / 255,
                   (GetBValue(ink) * opacity + GetBValue(back) * (255 - opacity)) / 255);
    }
    HFONT GlassFont(TextStyle style) const { HFONT font = NULL; RuiGetFrameFont(m_Handle, (UINT)style, &font); return font; }
    void UpdateGlassFonts() { RuiUpdateFrameFonts(m_Handle); }
    HWND m_hwnd = NULL;
    Theme m_Theme;
private:
    mutable RECT m_Paint = {};
};

class TabBandHost
{
public:
    virtual ~TabBandHost() {}
    virtual void OnTabSelect(int) = 0;
    virtual void OnTabClose(int) = 0;
    virtual void OnTabMove(int, int) = 0;
    virtual void OnTabMenu(int, POINT) = 0;
    virtual void OnNewTab() = 0;
    virtual void OnNewTabMenu(POINT) {}
};

class TabBand
{
public:
    TabBand() = default;
    ~TabBand() { if (m_Handle) RuiDestroyObject(m_Handle); }
    TabBand(const TabBand &) = delete;
    TabBand &operator=(const TabBand &) = delete;
    BOOL Create(HWND parent, TabBandHost *host, HFONT font, LPCWSTR className)
    {
        if (m_Handle) return FALSE;
        RUI_TAB_OPTIONS options = { sizeof(options), parent, font, className, host, Event };
        return SUCCEEDED(RuiCreateTabBand(&options, &m_Handle));
    }
    HWND Window() const { HWND hwnd = NULL; RuiGetObjectWindow(m_Handle, &hwnd); return hwnd; }
    void SetTabs(const TabBandItem *items, int count, int active) { RuiSetTabs(m_Handle, items, count, active); }
    void SetShadeBottom(int bottom) { RUI_TAB_STATE state = { sizeof(state), RUI_TAB_SHADE, bottom }; RuiUpdateTabBand(m_Handle, &state); }
    void SetOpaque(COLORREF background, COLORREF active)
    { RUI_TAB_STATE state = { sizeof(state), RUI_TAB_COLORS, 0, background, active }; RuiUpdateTabBand(m_Handle, &state); }
    void SetMenuButton(BOOL show)
    { RUI_TAB_STATE state = { sizeof(state), RUI_TAB_MENU_BUTTON, 0, 0, 0, show }; RuiUpdateTabBand(m_Handle, &state); }
    void SetFont(HFONT font)
    { RUI_TAB_STATE state = { sizeof(state), RUI_TAB_FONT, 0, 0, 0, FALSE, font }; RuiUpdateTabBand(m_Handle, &state); }
private:
    static void CALLBACK Event(PVOID context, UINT event, INT first, INT second, POINT point)
    {
        TabBandHost *host = (TabBandHost *)context;
        switch (event)
        {
            case RUI_TAB_SELECT: host->OnTabSelect(first); break;
            case RUI_TAB_CLOSE: host->OnTabClose(first); break;
            case RUI_TAB_MOVE: host->OnTabMove(first, second); break;
            case RUI_TAB_MENU: host->OnTabMenu(first, point); break;
            case RUI_TAB_NEW: host->OnNewTab(); break;
            case RUI_TAB_NEW_MENU: host->OnNewTabMenu(point); break;
        }
    }
    RUI_HANDLE m_Handle = NULL;
};

}
