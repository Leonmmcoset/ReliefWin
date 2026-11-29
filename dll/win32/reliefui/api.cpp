/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     C ABI, object ownership and callbacks for shared UI services
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "private.h"
#include <reliefui.h>
#include <new>
#include <string>
#include <cmath>
#include <limits.h>

using namespace ReliefUIImpl;

namespace
{

enum class Kind { Theme, Canvas, Frame, Navigation, Tabs };
SRWLOCK ObjectsLock = SRWLOCK_INIT;
ULONG_PTR LastId;
LONG Clients;

struct Object
{
    explicit Object(Kind kind) : Type(kind), Thread(GetCurrentThreadId()), Started(Startup() != FALSE) {}
    virtual ~Object() { if (Started) Shutdown(); }
    Kind Type;
    DWORD Thread;
    bool Started;
    unsigned Busy = 0;
    RUI_HANDLE Id = NULL;
    Object *Next = NULL;
};

Object *Objects;

HRESULT Publish(Object *object, RUI_HANDLE *handle)
{
    if (!object->Started) return E_OUTOFMEMORY;
    AcquireSRWLockExclusive(&ObjectsLock);
    if (LastId == ~(ULONG_PTR)0)
    {
        ReleaseSRWLockExclusive(&ObjectsLock);
        return E_OUTOFMEMORY;
    }
    object->Id = (RUI_HANDLE)++LastId;
    object->Next = Objects;
    Objects = object;
    *handle = object->Id;
    ReleaseSRWLockExclusive(&ObjectsLock);
    return S_OK;
}

void Unpublish(Object *object)
{
    AcquireSRWLockExclusive(&ObjectsLock);
    Object **entry = &Objects;
    while (*entry && *entry != object) entry = &(*entry)->Next;
    if (*entry) *entry = object->Next;
    ReleaseSRWLockExclusive(&ObjectsLock);
}

class Reference
{
public:
    explicit Reference(RUI_HANDLE handle)
    {
        AcquireSRWLockExclusive(&ObjectsLock);
        for (Object *entry = Objects; entry; entry = entry->Next)
        {
            if (entry->Id != handle) continue;
            if (entry->Thread != GetCurrentThreadId()) Error = RPC_E_WRONG_THREAD;
            else { Value = entry; ++Value->Busy; Error = S_OK; }
            break;
        }
        ReleaseSRWLockExclusive(&ObjectsLock);
    }
    ~Reference()
    {
        if (!Value) return;
        AcquireSRWLockExclusive(&ObjectsLock);
        --Value->Busy;
        ReleaseSRWLockExclusive(&ObjectsLock);
    }
    bool Is(Kind kind) const { return Value && Value->Type == kind; }
    Object *Value = NULL;
    HRESULT Error = HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE);
};

struct BusyGuard
{
    explicit BusyGuard(Object &object) : Target(object)
    {
        AcquireSRWLockExclusive(&ObjectsLock);
        ++Target.Busy;
        ReleaseSRWLockExclusive(&ObjectsLock);
    }
    ~BusyGuard()
    {
        AcquireSRWLockExclusive(&ObjectsLock);
        --Target.Busy;
        ReleaseSRWLockExclusive(&ObjectsLock);
    }
    Object &Target;
};

struct ThemeObject : Object
{
    ThemeObject() : Object(Kind::Theme) { Data.Update(NULL); }
    Theme Data;
};

struct CanvasObject : Object
{
    CanvasObject(HDC dc, const RECT &bounds) : Object(Kind::Canvas), Data(new (std::nothrow) Canvas(dc, bounds)), Owned(true) {}
    explicit CanvasObject(Canvas &data) : Object(Kind::Canvas), Data(&data), Owned(false) {}
    ~CanvasObject() { if (Owned) delete Data; }
    Canvas *Data;
    bool Owned;
};

struct FrameObject : Object, FrameWindow
{
    explicit FrameObject(const RUI_FRAME_CALLBACKS &callbacks) : Object(Kind::Frame), Callbacks(callbacks)
    { CurrentTheme().Update(NULL); }
    ~FrameObject()
    {
        Callbacks = {};
        if (Window()) DestroyWindow(Window());
        if (!ClassName.empty()) FrameWindow::ReleaseClass(ClassName.c_str());
    }
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) override
    {
        BusyGuard guard(*this);
        return Callbacks.Message ? Callbacks.Message(Callbacks.Context, Window(), message, wParam, lParam) :
                                   FrameWindow::HandleMessage(message, wParam, lParam);
    }
    void OnCreate() override { if (Callbacks.Created) Callbacks.Created(Callbacks.Context); }
    void OnLayout(const RECT &rect) override { if (Callbacks.Layout) Callbacks.Layout(Callbacks.Context, &rect); }
    void OnThemeChanged() override { if (Callbacks.ThemeChanged) Callbacks.ThemeChanged(Callbacks.Context); }
    void OnPaint(Canvas &canvas, const RECT &rect) override
    {
        if (!Callbacks.Paint) return;
        CanvasObject borrowed(canvas);
        BusyGuard guard(borrowed);
        RUI_HANDLE handle = NULL;
        if (SUCCEEDED(Publish(&borrowed, &handle)))
        {
            Callbacks.Paint(Callbacks.Context, handle, &rect);
            Unpublish(&borrowed);
        }
    }
    BOOL IsCaptionClient(POINT point) override
    {
        return Callbacks.IsCaptionClient && Callbacks.IsCaptionClient(Callbacks.Context, point);
    }
    int Metric(UINT kind, int fallback) const
    {
        return Callbacks.Metric ? Callbacks.Metric(Callbacks.Context, kind) : fallback;
    }
    int CaptionHeight() const override { return Metric(RUI_METRIC_CAPTION_HEIGHT, m_Theme.Scale(40)); }
    int GlassWidth() const override { return Metric(RUI_METRIC_GLASS_WIDTH, 0); }
    int GlassTop() const override { return Metric(RUI_METRIC_GLASS_TOP, CaptionHeight()); }
    int CaptionButtonHeight() const override { return Metric(RUI_METRIC_CAPTION_BUTTON_HEIGHT, m_Theme.Scale(32)); }
    BOOL UsesClientCaption() const override { return Metric(RUI_METRIC_CLIENT_CAPTION, TRUE); }
    using FrameWindow::DefaultProc;
    using FrameWindow::Invalidate;
    using FrameWindow::PaintRect;
    using FrameWindow::CaptionButtonsWidth;
    using FrameWindow::ClientCaption;
    using FrameWindow::IsActive;
    using FrameWindow::Glass;
    using FrameWindow::GlassFont;
    using FrameWindow::UpdateGlassFonts;
    using FrameWindow::PaintCaptionButtons;
    using FrameWindow::CaptionButtonRect;
    LRESULT BaseMessage(UINT message, WPARAM wParam, LPARAM lParam)
    { return FrameWindow::HandleMessage(message, wParam, lParam); }
    RUI_FRAME_CALLBACKS Callbacks;
    std::wstring ClassName;
};

struct NavigationObject : Object
{
    NavigationObject() : Object(Kind::Navigation) {}
    NavigationButtons Data;
};

struct TabsObject : Object, TabBandHost
{
    explicit TabsObject(const RUI_TAB_OPTIONS &options) : Object(Kind::Tabs), Options(options), ClassName(options.ClassName) {}
    ~TabsObject()
    {
        Options.Event = NULL;
        if (Data.Window()) DestroyWindow(Data.Window());
        TabBand::ReleaseClass(ClassName.c_str());
        if (Font) DeleteObject(Font);
    }
    void Notify(UINT event, int first = -1, int second = -1, POINT point = {})
    {
        BusyGuard guard(*this);
        if (Options.Event) Options.Event(Options.Context, event, first, second, point);
    }
    void OnTabSelect(int index) override { Notify(RUI_TAB_SELECT, index); }
    void OnTabClose(int index) override { Notify(RUI_TAB_CLOSE, index); }
    void OnTabMove(int from, int to) override { Notify(RUI_TAB_MOVE, from, to); }
    void OnTabMenu(int index, POINT point) override { Notify(RUI_TAB_MENU, index, -1, point); }
    void OnNewTab() override { Notify(RUI_TAB_NEW); }
    void OnNewTabMenu(POINT point) override { Notify(RUI_TAB_NEW_MENU, -1, -1, point); }
    RUI_TAB_OPTIONS Options;
    std::wstring ClassName;
    HFONT Font = NULL;
    TabBand Data;
};

Theme *GetTheme(Reference &reference)
{
    if (reference.Is(Kind::Theme)) return &static_cast<ThemeObject *>(reference.Value)->Data;
    if (reference.Is(Kind::Frame)) return &static_cast<FrameObject *>(reference.Value)->CurrentTheme();
    return NULL;
}

HRESULT WrongKind(const Reference &reference)
{
    return FAILED(reference.Error) ? reference.Error : E_INVALIDARG;
}

template <class T>
HRESULT Complete(T *object, RUI_HANDLE *handle)
{
    if (!object) return E_OUTOFMEMORY;
    HRESULT result = Publish(object, handle);
    if (FAILED(result)) delete object;
    return result;
}

HRESULT LastFailure()
{
    DWORD error = GetLastError();
    return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
}

bool RectSize(const RECT &rect)
{
    LONGLONG width = (LONGLONG)rect.right - rect.left;
    LONGLONG height = (LONGLONG)rect.bottom - rect.top;
    return width > 0 && height > 0 && width <= LONG_MAX / 4 && height <= LONG_MAX &&
           (ULONGLONG)width * height <= (~(SIZE_T)0) / 4;
}

HFONT CopyFont(HFONT font)
{
    LOGFONTW description;
    return GetObjectW(font, sizeof(description), &description) == sizeof(description) ?
           CreateFontIndirectW(&description) : NULL;
}

}

extern "C" DWORD WINAPI RuiGetVersion() { return RUI_ABI_VERSION; }

extern "C" HRESULT WINAPI RuiInitialize(DWORD version)
{
    if (version != RUI_ABI_VERSION) return HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH);
    AcquireSRWLockExclusive(&ObjectsLock);
    HRESULT result = E_OUTOFMEMORY;
    if (Clients < LONG_MAX && Startup()) { ++Clients; result = S_OK; }
    ReleaseSRWLockExclusive(&ObjectsLock);
    return result;
}

extern "C" HRESULT WINAPI RuiUninitialize()
{
    AcquireSRWLockExclusive(&ObjectsLock);
    HRESULT result = S_FALSE;
    if (Clients) { --Clients; Shutdown(); result = S_OK; }
    ReleaseSRWLockExclusive(&ObjectsLock);
    return result;
}

extern "C" HRESULT WINAPI RuiDestroyObject(RUI_HANDLE handle)
{
    AcquireSRWLockExclusive(&ObjectsLock);
    Object **entry = &Objects;
    while (*entry && (*entry)->Id != handle) entry = &(*entry)->Next;
    Object *object = *entry;
    HRESULT result = HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE);
    if (object)
    {
        if (object->Thread != GetCurrentThreadId()) result = RPC_E_WRONG_THREAD;
        else if (object->Busy) result = HRESULT_FROM_WIN32(ERROR_BUSY);
        else { *entry = object->Next; result = S_OK; }
    }
    ReleaseSRWLockExclusive(&ObjectsLock);
    if (SUCCEEDED(result)) delete object;
    return result;
}

extern "C" HRESULT WINAPI RuiCreateTheme(RUI_HANDLE *theme)
{
    if (!theme) return E_POINTER;
    *theme = NULL;
    return Complete(new (std::nothrow) ThemeObject(), theme);
}

extern "C" HRESULT WINAPI RuiSetTheme(RUI_HANDLE handle, const RUI_THEME_OPTIONS *options)
{
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || (options->Mask & ~0x1fu) ||
        ((options->Mask & RUI_THEME_DARK_PREFERENCE) && (options->DarkPreference < -1 || options->DarkPreference > 1)) ||
        ((options->Mask & RUI_THEME_DPI) && (!options->Dpi || options->Dpi > INT_MAX))) return E_INVALIDARG;
    Reference reference(handle);
    Theme *theme = GetTheme(reference);
    if (!theme) return WrongKind(reference);
    if (options->Window && GetWindowThreadProcessId(options->Window, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    if (options->Mask & RUI_THEME_FOLLOW_SYSTEM) theme->SetFollowSystemColors(options->FollowSystem);
    if (options->Mask & RUI_THEME_DARK_PREFERENCE) theme->SetDarkPreference(options->DarkPreference);
    if (options->Mask & RUI_THEME_REFRESH) theme->Update(options->Window);
    if (options->Mask & RUI_THEME_DPI) theme->SetDpi(options->Dpi);
    if (options->Mask & RUI_THEME_MATERIAL) return theme->UpdateMaterial(options->Window) ? S_OK : S_FALSE;
    return S_OK;
}

extern "C" HRESULT WINAPI RuiGetTheme(RUI_HANDLE handle, RUI_THEME_STATE *state)
{
    if (!state) return E_POINTER;
    if (state->Size != sizeof(*state)) return E_INVALIDARG;
    Reference reference(handle);
    Theme *theme = GetTheme(reference);
    if (!theme) return WrongKind(reference);
    state->Dpi = theme->Dpi();
    state->Flags = (theme->IsDark() ? RUI_STATE_DARK : 0) | (theme->IsHighContrast() ? RUI_STATE_HIGH_CONTRAST : 0) |
                   (theme->HasMaterial() ? RUI_STATE_MATERIAL : 0);
    static_assert(sizeof(state->Colors) == sizeof(Palette), "palette layout");
    CopyMemory(&state->Colors, &theme->Colors(), sizeof(state->Colors));
    for (UINT i = 0; i < RUI_FONT_COUNT; ++i) state->Fonts[i] = theme->Font((TextStyle)i);
    return S_OK;
}

extern "C" HRESULT WINAPI RuiCreateCanvas(HDC target, const RECT *bounds, RUI_HANDLE *handle)
{
    if (!handle) return E_POINTER;
    *handle = NULL;
    if (!bounds) return E_POINTER;
    if (!GetObjectType(target) || !RectSize(*bounds)) return E_INVALIDARG;
    CanvasObject *object = new (std::nothrow) CanvasObject(target, *bounds);
    if (!object) return E_OUTOFMEMORY;
    if (!object->Data || !object->Data->Valid()) { delete object; return E_OUTOFMEMORY; }
    return Complete(object, handle);
}

extern "C" HRESULT WINAPI RuiGetCanvasDC(RUI_HANDLE handle, HDC *dc)
{
    if (!dc) return E_POINTER;
    *dc = NULL;
    Reference reference(handle);
    if (!reference.Is(Kind::Canvas)) return WrongKind(reference);
    Canvas &canvas = *static_cast<CanvasObject *>(reference.Value)->Data;
    canvas.Graphics().Flush(Gdiplus::FlushIntentionSync);
    *dc = canvas.Dc();
    return S_OK;
}

extern "C" HRESULT WINAPI RuiFlushCanvas(RUI_HANDLE handle)
{
    Reference reference(handle);
    if (!reference.Is(Kind::Canvas)) return WrongKind(reference);
    Gdiplus::Graphics &graphics = static_cast<CanvasObject *>(reference.Value)->Data->Graphics();
    graphics.Flush(Gdiplus::FlushIntentionSync);
    return graphics.GetLastStatus() == Gdiplus::Ok ? S_OK : E_FAIL;
}

extern "C" HRESULT WINAPI RuiDraw(RUI_HANDLE handle, const RUI_DRAW *draw)
{
    if (!draw) return E_POINTER;
    if (draw->Size != sizeof(*draw) || draw->Kind > RUI_DRAW_PANEL ||
        !std::isfinite(draw->Radius) || !std::isfinite(draw->Width) || draw->Radius < 0) return E_INVALIDARG;
    if ((draw->Kind == RUI_DRAW_TEXT || draw->Kind == RUI_DRAW_ICON) && !draw->Text) return E_POINTER;
    if (draw->Kind == RUI_DRAW_FRAME && draw->Width <= 0) return E_INVALIDARG;
    if (draw->Kind != RUI_DRAW_LINE && draw->Kind != RUI_DRAW_RESET_CLIP &&
        (draw->Bounds.right < draw->Bounds.left || draw->Bounds.bottom < draw->Bounds.top ||
         (LONGLONG)draw->Bounds.right - draw->Bounds.left > LONG_MAX ||
         (LONGLONG)draw->Bounds.bottom - draw->Bounds.top > LONG_MAX)) return E_INVALIDARG;
    if (draw->Kind == RUI_DRAW_LINE &&
        ((draw->Bounds.left == LONG_MAX && draw->Bounds.right == LONG_MAX) ||
         (draw->Bounds.top == LONG_MAX && draw->Bounds.bottom == LONG_MAX))) return E_INVALIDARG;
    if (draw->Kind == RUI_DRAW_TEXT && GetObjectType(draw->Font) != OBJ_FONT) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Canvas)) return WrongKind(reference);
    Canvas &canvas = *static_cast<CanvasObject *>(reference.Value)->Data;
    BOOL result = FALSE;
    switch (draw->Kind)
    {
        case RUI_DRAW_FILL: result = canvas.Fill(draw->Bounds, draw->Color); break;
        case RUI_DRAW_ROUND: result = canvas.FillRound(draw->Bounds, draw->Radius, draw->Color); break;
        case RUI_DRAW_FRAME: result = canvas.FrameRound(draw->Bounds, draw->Radius, draw->Color, draw->Width); break;
        case RUI_DRAW_ELLIPSE: result = canvas.FillEllipse(draw->Bounds, draw->Color); break;
        case RUI_DRAW_LINE: result = canvas.Line(draw->Bounds.left, draw->Bounds.top, draw->Bounds.right, draw->Bounds.bottom, draw->Color); break;
        case RUI_DRAW_TEXT: result = canvas.Text(draw->Text, draw->Bounds, draw->Font, draw->Color, draw->Format); break;
        case RUI_DRAW_ICON:
            if (!HasIcon(draw->Text)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
            result = canvas.Icon(draw->Text, draw->Bounds, draw->Color); break;
        case RUI_DRAW_CLIP:
            result = canvas.Graphics().SetClip(Gdiplus::Rect(draw->Bounds.left, draw->Bounds.top,
                draw->Bounds.right - draw->Bounds.left, draw->Bounds.bottom - draw->Bounds.top)) == Gdiplus::Ok; break;
        case RUI_DRAW_RESET_CLIP: result = canvas.Graphics().ResetClip() == Gdiplus::Ok; break;
        case RUI_DRAW_PANEL: result = canvas.Panel(draw->Bounds, draw->Radius, draw->Color); break;
    }
    return result ? S_OK : E_FAIL;
}

extern "C" HRESULT WINAPI RuiMeasureText(RUI_HANDLE handle, LPCWSTR text, HFONT font, SIZE *size)
{
    if (!size || !text) return E_POINTER;
    *size = {};
    if (GetObjectType(font) != OBJ_FONT) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Canvas)) return WrongKind(reference);
    return static_cast<CanvasObject *>(reference.Value)->Data->MeasureText(text, font, size) ? S_OK : E_FAIL;
}

extern "C" HRESULT WINAPI RuiFillRound(HDC dc, const RECT *bounds, FLOAT radius, COLORREF color)
{
    if (!bounds) return E_POINTER;
    if (!GetObjectType(dc) || !RectSize(*bounds) || !std::isfinite(radius) || radius < 0) return E_INVALIDARG;
    if (!Startup()) return E_OUTOFMEMORY;
    BOOL result = FillRoundSmooth(dc, *bounds, radius, color);
    Shutdown();
    return result ? S_OK : E_FAIL;
}

extern "C" HRESULT WINAPI RuiFillGlass(HDC dc, const RECT *bounds, FLOAT radius, COLORREF color, BYTE opacity)
{
    if (!bounds) return E_POINTER;
    if (!GetObjectType(dc) || !RectSize(*bounds) || !std::isfinite(radius) || radius < 0) return E_INVALIDARG;
    if (!Startup()) return E_OUTOFMEMORY;
    BOOL result = FillRoundGlass(dc, *bounds, radius, color, opacity);
    Shutdown();
    return result ? S_OK : E_FAIL;
}

extern "C" HRESULT WINAPI RuiCreateIcon(LPCWSTR name, INT size, COLORREF color, HICON *icon)
{
    if (!icon) return E_POINTER;
    *icon = NULL;
    if (!name) return E_POINTER;
    if (size <= 0 || (ULONGLONG)size * size > LONG_MAX / 4) return E_INVALIDARG;
    if (!HasIcon(name)) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    if (!Startup()) return E_OUTOFMEMORY;
    *icon = CreateGlyphIcon(name, size, color);
    Shutdown();
    return *icon ? S_OK : E_OUTOFMEMORY;
}

extern "C" HRESULT WINAPI RuiGetBandPalette(RUI_BAND_PALETTE *palette, DWORD size)
{
    if (!palette) return E_POINTER;
    if (size != sizeof(*palette)) return E_INVALIDARG;
    BandPalette value;
    GetBandPalette(&value);
    static_assert(sizeof(value) == sizeof(*palette), "band palette layout");
    CopyMemory(palette, &value, sizeof(value));
    return S_OK;
}

extern "C" HRESULT WINAPI RuiCreateFrame(const RUI_FRAME_CALLBACKS *callbacks, RUI_HANDLE *handle)
{
    if (!handle) return E_POINTER;
    *handle = NULL;
    if (!callbacks) return E_POINTER;
    if (callbacks->Size != sizeof(*callbacks)) return E_INVALIDARG;
    return Complete(new (std::nothrow) FrameObject(*callbacks), handle);
}

extern "C" HRESULT WINAPI RuiShowFrame(RUI_HANDLE handle, const RUI_WINDOW_OPTIONS *options, HWND *window)
{
    if (!window) return E_POINTER;
    *window = NULL;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || !options->ClassName || !*options->ClassName ||
        options->Width <= 0 || options->Height <= 0) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
    FrameObject &frame = *static_cast<FrameObject *>(reference.Value);
    if (frame.Window() || !frame.ClassName.empty()) return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    frame.ClassName = options->ClassName;
    *window = frame.Create(options->ClassName, options->Title, options->Icon, options->Width, options->Height, options->Show);
    return *window ? S_OK : LastFailure();
}

extern "C" HRESULT WINAPI RuiGetFrame(RUI_HANDLE handle, RUI_FRAME_STATE *state)
{
    if (!state) return E_POINTER;
    if (state->Size != sizeof(*state)) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
    FrameObject &frame = *static_cast<FrameObject *>(reference.Value);
    state->Window = frame.Window();
    state->PaintBounds = frame.PaintRect();
    state->Active = frame.IsActive();
    state->ClientCaption = frame.ClientCaption();
    state->CaptionButtonsWidth = frame.CaptionButtonsWidth();
    return S_OK;
}

extern "C" LRESULT WINAPI RuiProcessFrameMessage(RUI_HANDLE handle, UINT message, WPARAM wParam, LPARAM lParam)
{
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    return static_cast<FrameObject *>(reference.Value)->BaseMessage(message, wParam, lParam);
}

extern "C" LRESULT WINAPI RuiDefaultFrameProc(RUI_HANDLE handle, UINT message, WPARAM wParam, LPARAM lParam)
{
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    return static_cast<FrameObject *>(reference.Value)->DefaultProc(message, wParam, lParam);
}

extern "C" HRESULT WINAPI RuiInvalidateFrame(RUI_HANDLE handle, const RECT *bounds)
{
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
    static_cast<FrameObject *>(reference.Value)->Invalidate(bounds);
    return S_OK;
}

extern "C" HRESULT WINAPI RuiGetFrameColor(RUI_HANDLE handle, UINT tone, COLORREF *color)
{
    if (!color) return E_POINTER;
    if (tone > RUI_GLASS_CLEAR) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
    *color = static_cast<FrameObject *>(reference.Value)->Glass((GlassTone)tone);
    return S_OK;
}

extern "C" HRESULT WINAPI RuiGetFrameFont(RUI_HANDLE handle, UINT style, HFONT *font)
{
    if (!font) return E_POINTER;
    *font = NULL;
    if (style >= RUI_FONT_COUNT) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
    *font = static_cast<FrameObject *>(reference.Value)->GlassFont((TextStyle)style);
    return S_OK;
}

extern "C" HRESULT WINAPI RuiUpdateFrameFonts(RUI_HANDLE handle)
{
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
    static_cast<FrameObject *>(reference.Value)->UpdateGlassFonts();
    return S_OK;
}

extern "C" HRESULT WINAPI RuiDrawCaption(RUI_HANDLE frameHandle, RUI_HANDLE canvasHandle, const RECT *client, COLORREF background)
{
    if (!client) return E_POINTER;
    Reference frame(frameHandle), canvas(canvasHandle);
    if (!frame.Is(Kind::Frame)) return WrongKind(frame);
    if (!canvas.Is(Kind::Canvas)) return WrongKind(canvas);
#if SHELLFRAME_CUSTOM_CAPTION_BUTTONS
    static_cast<FrameObject *>(frame.Value)->PaintCaptionButtons(*static_cast<CanvasObject *>(canvas.Value)->Data, *client, background);
    return S_OK;
#else
    UNREFERENCED_PARAMETER(background);
    return S_FALSE;
#endif
}

extern "C" HRESULT WINAPI RuiGetCaptionButton(RUI_HANDLE handle, UINT button, RECT *bounds)
{
    if (!bounds) return E_POINTER;
    if (button > 3) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Frame)) return WrongKind(reference);
#if SHELLFRAME_CUSTOM_CAPTION_BUTTONS
    *bounds = static_cast<FrameObject *>(reference.Value)->CaptionButtonRect((CaptionButton)button);
#else
    *bounds = {};
    return S_FALSE;
#endif
    return S_OK;
}

extern "C" HRESULT WINAPI RuiCreateNavigation(const RUI_NAVIGATION_OPTIONS *options, RUI_HANDLE *handle)
{
    if (!handle) return E_POINTER;
    *handle = NULL;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || !IsWindow(options->Parent)) return E_INVALIDARG;
    if (GetWindowThreadProcessId(options->Parent, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    Reference reference(options->Theme);
    Theme *theme = GetTheme(reference);
    if (!theme) return WrongKind(reference);
    NavigationObject *object = new (std::nothrow) NavigationObject();
    if (!object) return E_OUTOFMEMORY;
    if (!object->Data.Create(options->Parent, *theme, options->BackId, options->ForwardId, options->BackTip,
                             options->ForwardTip, options->Glyph, options->Disabled))
    { HRESULT error = LastFailure(); delete object; return error; }
    return Complete(object, handle);
}

extern "C" HRESULT WINAPI RuiUpdateNavigation(RUI_HANDLE handle, const RUI_NAVIGATION_STATE *state)
{
    if (!state) return E_POINTER;
    if (state->Size != sizeof(*state) || (state->Mask & ~0x7u)) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Navigation)) return WrongKind(reference);
    NavigationButtons &navigation = static_cast<NavigationObject *>(reference.Value)->Data;
    if ((state->Mask & RUI_NAVIGATION_COLORS) && !navigation.SetColors(state->Glyph, state->Disabled)) return E_OUTOFMEMORY;
    if (state->Mask & RUI_NAVIGATION_POSITION) navigation.Place(state->Left, state->CenterY);
    if (state->Mask & RUI_NAVIGATION_ENABLED) navigation.Enable(state->BackEnabled, state->ForwardEnabled);
    return S_OK;
}

extern "C" HRESULT WINAPI RuiNavigationNotify(RUI_HANDLE handle, const NMHDR *header, COLORREF background, LRESULT *result)
{
    if (!header || !result) return E_POINTER;
    Reference reference(handle);
    if (!reference.Is(Kind::Navigation)) return WrongKind(reference);
    return static_cast<NavigationObject *>(reference.Value)->Data.OnNotify(header, result, background) ? S_OK : S_FALSE;
}

extern "C" HRESULT WINAPI RuiGetObjectWindow(RUI_HANDLE handle, HWND *window)
{
    if (!window) return E_POINTER;
    *window = NULL;
    Reference reference(handle);
    if (!reference.Value) return reference.Error;
    switch (reference.Value->Type)
    {
        case Kind::Frame: *window = static_cast<FrameObject *>(reference.Value)->Window(); break;
        case Kind::Navigation: *window = static_cast<NavigationObject *>(reference.Value)->Data.Window(); break;
        case Kind::Tabs: *window = static_cast<TabsObject *>(reference.Value)->Data.Window(); break;
        default: return E_INVALIDARG;
    }
    return S_OK;
}

extern "C" HRESULT WINAPI RuiCreateTabBand(const RUI_TAB_OPTIONS *options, RUI_HANDLE *handle)
{
    if (!handle) return E_POINTER;
    *handle = NULL;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || !options->ClassName || !*options->ClassName ||
        !options->Event || !IsWindow(options->Parent)) return E_INVALIDARG;
    if (GetWindowThreadProcessId(options->Parent, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    TabsObject *object = new (std::nothrow) TabsObject(*options);
    if (!object) return E_OUTOFMEMORY;
    HFONT source = options->Font ? options->Font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    if (GetObjectType(source) != OBJ_FONT) { delete object; return E_INVALIDARG; }
    object->Font = CopyFont(source);
    if (!object->Font) { delete object; return E_OUTOFMEMORY; }
    if (!object->Data.Create(options->Parent, object, object->Font, options->ClassName))
    { HRESULT error = LastFailure(); delete object; return error; }
    return Complete(object, handle);
}

extern "C" HRESULT WINAPI RuiSetTabs(RUI_HANDLE handle, const RUI_TAB_ITEM *items, UINT count, INT active)
{
    if ((count && !items) || count > 32 || active < -1 || (active >= 0 && (UINT)active >= count)) return E_INVALIDARG;
    for (UINT i = 0; i < count; ++i)
        if (!items[i].Title || lstrlenW(items[i].Title) >= MAX_PATH) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Tabs)) return WrongKind(reference);
    TabBandItem copied[32];
    for (UINT i = 0; i < count; ++i) copied[i] = { items[i].Title, items[i].IconIndex, items[i].Attention };
    static_cast<TabsObject *>(reference.Value)->Data.SetTabs(copied, count, active);
    return S_OK;
}

extern "C" HRESULT WINAPI RuiUpdateTabBand(RUI_HANDLE handle, const RUI_TAB_STATE *state)
{
    if (!state) return E_POINTER;
    if (state->Size != sizeof(*state) || (state->Mask & ~0xfu)) return E_INVALIDARG;
    Reference reference(handle);
    if (!reference.Is(Kind::Tabs)) return WrongKind(reference);
    TabsObject &object = *static_cast<TabsObject *>(reference.Value);
    TabBand &tabs = object.Data;
    if (state->Mask & RUI_TAB_FONT)
    {
        HFONT source = state->Font ? state->Font : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        if (GetObjectType(source) != OBJ_FONT) return E_INVALIDARG;
        HFONT font = CopyFont(source);
        if (!font) return E_OUTOFMEMORY;
        tabs.SetFont(font);
        if (object.Font) DeleteObject(object.Font);
        object.Font = font;
    }
    if (state->Mask & RUI_TAB_SHADE) tabs.SetShadeBottom(state->ShadeBottom);
    if (state->Mask & RUI_TAB_COLORS) tabs.SetOpaque(state->Background, state->ActiveFill);
    if (state->Mask & RUI_TAB_MENU_BUTTON) tabs.SetMenuButton(state->MenuButton);
    return S_OK;
}

extern "C" BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
