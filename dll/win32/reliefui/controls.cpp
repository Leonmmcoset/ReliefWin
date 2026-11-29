/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Native controls with shared theme and independent font ownership
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "private.h"
#include <reliefui.h>
#include <uxtheme.h>
#include <new>
#include <limits.h>

namespace
{

struct Control
{
    HFONT Font = NULL;
    UINT References = 1;
    bool Attached = true;
    bool Applying = false;

    void Release()
    {
        if (--References) return;
        if (Font) DeleteObject(Font);
        delete this;
        ReliefUIImpl::Shutdown();
    }
};

LRESULT CALLBACK ControlProc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    Control *control = (Control *)data;
    if (message == WM_NCDESTROY)
    {
        control->Attached = false;
        RemoveWindowSubclass(window, ControlProc, id);
        LRESULT result = DefSubclassProc(window, message, wp, lp);
        control->Release();
        return result;
    }
    return DefSubclassProc(window, message, wp, lp);
}

HRESULT Error()
{
    DWORD code = GetLastError();
    return HRESULT_FROM_WIN32(code ? code : ERROR_GEN_FAILURE);
}

}

extern "C" HRESULT WINAPI RuiApplyControlTheme(HWND window, RUI_HANDLE theme)
{
    if (!IsWindow(window)) return E_INVALIDARG;
    if (GetWindowThreadProcessId(window, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    RUI_THEME_STATE state = { sizeof(state) };
    HRESULT result = RuiGetTheme(theme, &state);
    if (FAILED(result)) return result;
    LOGFONTW description;
    if (!GetObjectW(state.Fonts[RUI_TEXT_BODY], sizeof(description), &description)) return Error();
    HFONT font = CreateFontIndirectW(&description);
    if (!font) return E_OUTOFMEMORY;
    DWORD_PTR data = 0;
    Control *control;
    if (GetWindowSubclass(window, ControlProc, 1, &data)) control = (Control *)data;
    else
    {
        control = new (std::nothrow) Control();
        if (!control) { DeleteObject(font); return E_OUTOFMEMORY; }
        if (!ReliefUIImpl::Startup()) { delete control; DeleteObject(font); return E_OUTOFMEMORY; }
        if (!SetWindowSubclass(window, ControlProc, 1, (DWORD_PTR)control))
        {
            result = Error();
            ReliefUIImpl::Shutdown();
            delete control;
            DeleteObject(font);
            return result;
        }
    }
    if (control->Applying)
    {
        DeleteObject(font);
        return HRESULT_FROM_WIN32(ERROR_BUSY);
    }
    control->Applying = true;
    ++control->References;
    HFONT previous = control->Font;
    control->Font = font;
    SendMessageW(window, WM_SETFONT, (WPARAM)font, FALSE);
    if (previous) DeleteObject(previous);
    if (control->Attached)
    {
        bool light = IsThemeActive() && !(state.Flags & (RUI_STATE_DARK | RUI_STATE_HIGH_CONTRAST));
        result = SetWindowTheme(window, light ? L"ContentLight" : NULL, NULL);
    }
    if (control->Attached)
        InvalidateRect(window, NULL, TRUE);
    else
        result = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
    control->Applying = false;
    control->Release();
    return result;
}

extern "C" HRESULT WINAPI RuiCreateControl(const RUI_CONTROL_OPTIONS *options, HWND *window)
{
    if (!window) return E_POINTER;
    *window = NULL;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || options->Kind > RUI_CONTROL_TABS || !IsWindow(options->Parent)) return E_INVALIDARG;
    if (GetWindowThreadProcessId(options->Parent, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    LONGLONG width = (LONGLONG)options->Bounds.right - options->Bounds.left;
    LONGLONG height = (LONGLONG)options->Bounds.bottom - options->Bounds.top;
    if (width < 0 || width > INT_MAX || height < 0 || height > INT_MAX) return E_INVALIDARG;
    static LPCWSTR classes[] = { WC_BUTTONW, WC_BUTTONW, WC_BUTTONW, WC_COMBOBOXW, TRACKBAR_CLASSW,
                                WC_EDITW, WC_STATICW, PROGRESS_CLASSW, WC_LISTVIEWW, WC_TABCONTROLW };
    INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_WIN95_CLASSES };
    if (!InitCommonControlsEx(&controls)) return Error();
    DWORD style = options->Style | WS_CHILD;
    if ((options->Kind == RUI_CONTROL_TOGGLE || options->Kind == RUI_CONTROL_CHECKBOX) && !(style & BS_TYPEMASK))
        style |= BS_AUTOCHECKBOX;
    HWND created = CreateWindowExW(options->ExStyle, classes[options->Kind], options->Text, style,
                                   options->Bounds.left, options->Bounds.top, (int)width, (int)height, options->Parent,
                                   (HMENU)options->Id, (HINSTANCE)GetWindowLongPtrW(options->Parent, GWLP_HINSTANCE), NULL);
    if (!created) return Error();
    RUI_HANDLE theme = options->Theme;
    bool owned = false;
    HRESULT result = S_OK;
    if (!theme) { result = RuiCreateTheme(&theme); owned = SUCCEEDED(result); }
    if (SUCCEEDED(result)) result = RuiApplyControlTheme(created, theme);
    if (owned) RuiDestroyObject(theme);
    if (FAILED(result))
    {
        if (result != HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE)) DestroyWindow(created);
        return result;
    }
    *window = created;
    return S_OK;
}
