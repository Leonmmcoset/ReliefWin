/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Accessible in-app notifications with native actions and safe lifetimes
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "private.h"
#include <reliefui.h>
#include <uxtheme.h>
#include <new>
#include <limits.h>

namespace
{

constexpr UINT_PTR TimerId = 1;
constexpr UINT DismissString = 100;

HMODULE Module()
{
    HMODULE module = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&RuiCreateNotification, &module);
    return module;
}

struct Appearance
{
    ~Appearance()
    {
        if (TitleFont) DeleteObject(TitleFont);
        if (BodyFont) DeleteObject(BodyFont);
        if (Background) DeleteObject(Background);
        if (Icon) DestroyIcon(Icon);
    }

    RUI_THEME_STATE Theme = { sizeof(Theme) };
    HFONT TitleFont = NULL, BodyFont = NULL;
    HBRUSH Background = NULL;
    HICON Icon = NULL;
};

struct Notification
{
    ~Notification() { delete Look; ReliefUIImpl::Shutdown(); }
    void Retain() { ++References; }
    void Release() { if (!--References) delete this; }
    UINT References = 1;
    HWND Window = NULL;
    HWND Children[5] = {};
    Appearance *Look = NULL;
    bool Ready = false, Updating = false, Closing = false;
    ULONGLONG Deadline = 0;
    UINT Timeout = 0;
    PVOID Context = NULL;
    VOID (CALLBACK *Event)(PVOID, HWND, UINT) = NULL;
};

struct Hold
{
    explicit Hold(Notification *value) : Value(value) { Value->Retain(); }
    ~Hold() { Value->Release(); }
    Notification *Value;
};

LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

LRESULT CALLBACK ChildProc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    Notification &item = *(Notification *)data;
    Hold hold(&item);
    if (message == WM_NCDESTROY)
    {
        item.Children[id - 1] = NULL;
        RemoveWindowSubclass(window, ChildProc, id);
        LRESULT result = DefSubclassProc(window, message, wp, lp);
        item.Release();
        return result;
    }
    return DefSubclassProc(window, message, wp, lp);
}

HRESULT Failure()
{
    DWORD error = GetLastError();
    return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
}

HRESULT Find(HWND window, Notification **notification)
{
    *notification = NULL;
    if (!IsWindow(window)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (GetWindowThreadProcessId(window, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    DWORD_PTR data;
    if (!GetWindowSubclass(window, WindowProc, 1, &data)) return E_INVALIDARG;
    *notification = (Notification *)data;
    return S_OK;
}

HRESULT Validate(const RUI_NOTIFICATION_CONTENT *content)
{
    if (!content) return E_POINTER;
    if (content->Size != sizeof(*content) || content->Severity > RUI_SEVERITY_ERROR ||
        content->TimeoutMilliseconds > USER_TIMER_MAXIMUM ||
        (content->TimeoutMilliseconds && content->TimeoutMilliseconds < USER_TIMER_MINIMUM)) return E_INVALIDARG;
    if (!content->Title || !*content->Title || !content->Text) return E_INVALIDARG;
    return S_OK;
}

HFONT CopyFont(HFONT font)
{
    LOGFONTW description;
    return GetObjectW(font, sizeof(description), &description) == sizeof(description) ?
           CreateFontIndirectW(&description) : NULL;
}

HRESULT Prepare(const RUI_NOTIFICATION_CONTENT &content, HWND parent, Appearance **result)
{
    *result = NULL;
    Appearance *look = new (std::nothrow) Appearance();
    if (!look) return E_OUTOFMEMORY;
    RUI_HANDLE theme = content.Theme;
    HRESULT status = theme ? S_OK : RuiCreateTheme(&theme);
    if (SUCCEEDED(status) && !content.Theme)
    {
        RUI_THEME_OPTIONS options = { sizeof(options), RUI_THEME_REFRESH, parent };
        status = RuiSetTheme(theme, &options);
    }
    if (SUCCEEDED(status)) status = RuiGetTheme(theme, &look->Theme);
    if (SUCCEEDED(status))
    {
        look->TitleFont = CopyFont(look->Theme.Fonts[RUI_TEXT_BODY_STRONG]);
        look->BodyFont = CopyFont(look->Theme.Fonts[RUI_TEXT_BODY]);
        look->Background = CreateSolidBrush(look->Theme.Colors.Card);
        static const LPCWSTR Names[] = { L"info_20_regular", L"checkmark_circle_20_regular",
                                        L"alert_20_regular", L"alert_20_regular" };
        INT size = MulDiv(20, look->Theme.Dpi, 96);
        status = RuiCreateIcon(Names[content.Severity], size, look->Theme.Colors.Text, &look->Icon);
        if (!look->TitleFont || !look->BodyFont || !look->Background) status = E_OUTOFMEMORY;
    }
    if (!content.Theme && theme) RuiDestroyObject(theme);
    if (FAILED(status)) { delete look; return status; }
    *result = look;
    return S_OK;
}

INT Scale(const Notification &item, INT value)
{
    return (INT)min((LONGLONG)INT_MAX, ((LONGLONG)value * item.Look->Theme.Dpi + 48) / 96);
}

bool HasChildren(const Notification &item)
{
    if (!item.Window) return false;
    for (HWND child : item.Children) if (!child) return false;
    return true;
}

HRESULT Layout(Notification &item)
{
    if (!item.Look) return S_OK;
    if (!HasChildren(item)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    RECT client;
    GetClientRect(item.Window, &client);
    const INT width = max(0L, client.right), height = max(0L, client.bottom);
    const INT padding = min(Scale(item, 16), width / 2);
    INT gap = min(Scale(item, 12), width / 8);
    INT icon = min(Scale(item, 20), max(0, height - padding * 2));
    INT x = min(width, padding + icon + gap);
    INT textWidth = max(0, width - x - padding);
    INT titleHeight = min(Scale(item, 26), max(0, height - padding));
    INT buttonHeight = min(Scale(item, 30), max(0, height - padding));
    INT buttonWidth = min(Scale(item, 112), max(0, (textWidth - gap) / 2));
    INT bottom = max(0, height - padding - buttonHeight);
    INT bodyTop = min(height, padding + titleHeight);
    const RECT bounds[] = {
        { x, bottom, x + buttonWidth, bottom + buttonHeight },
        { max(0, width - padding - buttonWidth), bottom, max(0, width - padding), bottom + buttonHeight },
        { x, padding, x + textWidth, min(height, padding + titleHeight) },
        { x, bodyTop, x + textWidth, max(bodyTop, bottom - gap) },
        { padding, padding, padding + icon, padding + icon }
    };
    for (UINT i = 0; i < _countof(bounds); ++i)
    {
        if (!HasChildren(item)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
        if (!SetWindowPos(item.Children[i], NULL, bounds[i].left, bounds[i].top,
                          bounds[i].right - bounds[i].left, bounds[i].bottom - bounds[i].top,
                          SWP_NOZORDER | SWP_NOACTIVATE)) return Failure();
    }
    return HasChildren(item) ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
}

void Notify(Notification &item, UINT event, HWND window)
{
    if (item.Event) item.Event(item.Context, window, event);
}

HRESULT Dismiss(Notification &item, UINT event)
{
    if (!item.Ready || item.Updating || item.Closing) return HRESULT_FROM_WIN32(ERROR_BUSY);
    if (!(GetWindowLongPtrW(item.Window, GWL_STYLE) & WS_VISIBLE)) return S_FALSE;
    item.Closing = true;
    HWND window = item.Window;
    item.Deadline = 0;
    KillTimer(window, TimerId);
    HWND focus = GetFocus();
    if (focus == window || IsChild(window, focus)) SetFocus(GetParent(window));
    if (item.Window) ShowWindow(window, SW_HIDE);
    item.Closing = false;
    if (!item.Window) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    Notify(item, event, window);
    return S_OK;
}

HRESULT Update(Notification &item, const RUI_NOTIFICATION_CONTENT &content)
{
    if (item.Updating || item.Closing) return HRESULT_FROM_WIN32(ERROR_BUSY);
    if (!HasChildren(item)) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    item.Updating = true;
    Appearance *look = NULL;
    HRESULT status = Prepare(content, GetParent(item.Window), &look);
    if (FAILED(status)) { item.Updating = false; return status; }
    if (!HasChildren(item))
    {
        delete look;
        item.Updating = false;
        return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    }
    if (content.TimeoutMilliseconds && !SetTimer(item.Window, TimerId, content.TimeoutMilliseconds, NULL))
    {
        delete look;
        item.Updating = false;
        return Failure();
    }
    if (!content.TimeoutMilliseconds) KillTimer(item.Window, TimerId);
    item.Timeout = content.TimeoutMilliseconds;
    item.Deadline = item.Timeout ? GetTickCount64() + item.Timeout : 0;
    Appearance *old = item.Look;
    item.Look = look;
    WCHAR dismiss[64] = {};
    LoadStringW(Module(), DismissString, dismiss, _countof(dismiss));
    LPCWSTR texts[] = { content.ActionText ? content.ActionText : L"",
                       content.DismissText ? content.DismissText : dismiss, content.Title, content.Text };
    bool light = IsThemeActive() && !(look->Theme.Flags & (RUI_STATE_DARK | RUI_STATE_HIGH_CONTRAST));
    for (UINT i = 0; i < _countof(texts); ++i)
    {
        if (!HasChildren(item)) { status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE); break; }
        HWND child = item.Children[i];
        if (!SetWindowTextW(child, texts[i])) { status = Failure(); break; }
        if (!HasChildren(item)) { status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE); break; }
        SendMessageW(child, WM_SETFONT, (WPARAM)(i == 2 ? look->TitleFont : look->BodyFont), FALSE);
        if (!HasChildren(item)) { status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE); break; }
        status = SetWindowTheme(child, light ? L"ContentLight" : NULL, NULL);
        if (FAILED(status)) break;
    }
    if (!HasChildren(item)) status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (SUCCEEDED(status))
    {
        SendMessageW(item.Children[4], STM_SETICON, (WPARAM)look->Icon, 0);
        if (HasChildren(item) && !SetWindowTextW(item.Window, content.Title)) status = Failure();
        if (HasChildren(item)) ShowWindow(item.Children[0], content.ActionText && *content.ActionText ? SW_SHOWNA : SW_HIDE);
        if (SUCCEEDED(status)) status = Layout(item);
        if (SUCCEEDED(status))
        {
            InvalidateRect(item.Window, NULL, TRUE);
            ShowWindow(item.Window, SW_SHOWNA);
        }
    }
    if (!HasChildren(item)) status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (FAILED(status) && item.Window) DestroyWindow(item.Window);
    delete old;
    item.Updating = false;
    if (FAILED(status)) return status;
    if (!item.Window) return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    if (SUCCEEDED(status)) NotifyWinEvent(EVENT_SYSTEM_ALERT, item.Window, OBJID_CLIENT, CHILDID_SELF);
    return item.Window ? status : HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    Notification &item = *(Notification *)data;
    Hold hold(&item);
    switch (message)
    {
        case WM_NCDESTROY:
        {
            bool notify = item.Ready;
            item.Ready = false;
            item.Window = NULL;
            item.Deadline = 0;
            KillTimer(window, TimerId);
            RemoveWindowSubclass(window, WindowProc, id);
            LRESULT result = DefSubclassProc(window, message, wp, lp);
            if (notify) Notify(item, RUI_NOTIFICATION_DESTROYED, window);
            item.Release();
            return result;
        }
        case WM_SIZE:
            Layout(item);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
        {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(window, &paint);
            RECT client;
            GetClientRect(window, &client);
            if (item.Look)
            {
                ReliefUIImpl::Canvas canvas(dc, client);
                if (canvas.Valid())
                {
                    const RUI_PALETTE &colors = item.Look->Theme.Colors;
                    canvas.Fill(client, colors.Window);
                    canvas.FillRound(client, (FLOAT)Scale(item, 8), colors.Card);
                    canvas.FrameRound(client, (FLOAT)Scale(item, 8), colors.CardBorder);
                }
            }
            EndPaint(window, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            if (item.Look)
            {
                HDC dc = (HDC)wp;
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, (HWND)lp == item.Children[3] ? item.Look->Theme.Colors.TextSecondary : item.Look->Theme.Colors.Text);
                SetBkColor(dc, item.Look->Theme.Colors.Card);
                return (LRESULT)item.Look->Background;
            }
            break;
        case WM_COMMAND:
            if (item.Ready && !item.Updating && !item.Closing &&
                (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE) && HIWORD(wp) == BN_CLICKED)
            {
                if ((HWND)lp == item.Children[0] && item.Children[0] && IsWindowVisible(item.Children[0]))
                    Notify(item, RUI_NOTIFICATION_ACTION, window);
                else if ((HWND)lp == item.Children[1]) Dismiss(item, RUI_NOTIFICATION_DISMISSED);
            }
            return 0;
        case WM_TIMER:
            if (wp == TimerId && item.Ready && !item.Updating && item.Deadline && GetTickCount64() >= item.Deadline)
            {
                POINT point;
                RECT rect;
                HWND focus = GetFocus();
                bool interacting = focus == window || IsChild(window, focus);
                if (GetCursorPos(&point) && GetWindowRect(window, &rect) && PtInRect(&rect, point)) interacting = true;
                if (interacting) item.Deadline = GetTickCount64() + item.Timeout;
                else Dismiss(item, RUI_NOTIFICATION_TIMED_OUT);
            }
            return 0;
    }
    return DefSubclassProc(window, message, wp, lp);
}

}

extern "C" HRESULT WINAPI RuiCreateNotification(const RUI_NOTIFICATION_OPTIONS *options, HWND *window)
{
    if (!window) return E_POINTER;
    *window = NULL;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || !IsWindow(options->Parent)) return E_INVALIDARG;
    if (GetWindowThreadProcessId(options->Parent, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    LONGLONG width = (LONGLONG)options->Bounds.right - options->Bounds.left;
    LONGLONG height = (LONGLONG)options->Bounds.bottom - options->Bounds.top;
    if (width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX) return E_INVALIDARG;
    HRESULT status = Validate(&options->Content);
    if (FAILED(status)) return status;
    if (!ReliefUIImpl::Startup()) return E_OUTOFMEMORY;
    Notification *item = new (std::nothrow) Notification();
    if (!item) { ReliefUIImpl::Shutdown(); return E_OUTOFMEMORY; }
    item->Context = options->Context;
    item->Event = options->Event;
    HWND created = CreateWindowExW(WS_EX_CONTROLPARENT, WC_STATICW, NULL,
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, options->Bounds.left, options->Bounds.top,
        (INT)width, (INT)height, options->Parent, (HMENU)options->Id, Module(), NULL);
    if (!created) { status = Failure(); item->Release(); return status; }
    item->Window = created;
    if (!SetWindowSubclass(created, WindowProc, 1, (DWORD_PTR)item))
    {
        status = Failure();
        DestroyWindow(created);
        item->Release();
        return status;
    }
    item->Retain();
    for (UINT i = 0; i < _countof(item->Children); ++i)
    {
        if (!item->Window) { status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE); break; }
        DWORD style = WS_CHILD | WS_VISIBLE;
        if (i < 2) style |= WS_TABSTOP | BS_PUSHBUTTON;
        else if (i == 2) style |= SS_LEFT | SS_ENDELLIPSIS;
        else if (i == 4) style |= SS_ICON | SS_CENTERIMAGE;
        HWND child = CreateWindowExW(0, i < 2 ? WC_BUTTONW : WC_STATICW, L"", style,
            0, 0, 0, 0, created, (HMENU)(UINT_PTR)(i + 1), Module(), NULL);
        if (!child) { status = Failure(); break; }
        if (!item->Window) { status = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE); break; }
        item->Children[i] = child;
        if (!SetWindowSubclass(child, ChildProc, i + 1, (DWORD_PTR)item)) { status = Failure(); break; }
        item->Retain();
    }
    if (SUCCEEDED(status)) status = Update(*item, options->Content);
    if (SUCCEEDED(status) && item->Window)
    {
        item->Ready = true;
        *window = created;
    }
    else if (item->Window) DestroyWindow(created);
    item->Release();
    return status;
}

extern "C" HRESULT WINAPI RuiUpdateNotification(HWND window, const RUI_NOTIFICATION_CONTENT *content)
{
    HRESULT status = Validate(content);
    if (FAILED(status)) return status;
    Notification *item;
    status = Find(window, &item);
    if (FAILED(status)) return status;
    Hold hold(item);
    if (!item->Ready) return HRESULT_FROM_WIN32(ERROR_BUSY);
    return Update(*item, *content);
}

extern "C" HRESULT WINAPI RuiDismissNotification(HWND window)
{
    Notification *item;
    HRESULT status = Find(window, &item);
    if (FAILED(status)) return status;
    Hold hold(item);
    return Dismiss(*item, RUI_NOTIFICATION_DISMISSED);
}
