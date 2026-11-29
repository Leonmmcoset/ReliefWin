/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Validated native popup menus
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "private.h"
#include <reliefui.h>
#include <limits.h>

namespace
{

HRESULT OwnerStatus(HWND owner)
{
    if (!IsWindow(owner)) return E_INVALIDARG;
    return GetWindowThreadProcessId(owner, NULL) == GetCurrentThreadId() ? S_OK : RPC_E_WRONG_THREAD;
}

}

extern "C" HRESULT WINAPI RuiShowPopupMenu(const RUI_POPUP_OPTIONS *options, UINT *command)
{
    if (!command) return E_POINTER;
    *command = 0;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || (options->Flags & ~0x7u) ||
        !options->ItemCount || options->ItemCount > 64 || !options->Items) return E_INVALIDARG;
    HRESULT status = OwnerStatus(options->Owner);
    if (FAILED(status)) return status;
    if ((options->Flags & RUI_POPUP_EXCLUDE_RECT) &&
        (options->Exclude.right < options->Exclude.left || options->Exclude.bottom < options->Exclude.top)) return E_INVALIDARG;
    bool defaultFound = options->DefaultId == 0;
    for (UINT i = 0; i < options->ItemCount; ++i)
    {
        const RUI_MENU_ITEM &item = options->Items[i];
        if (item.Flags & ~0x0fu) return E_INVALIDARG;
        if (item.Flags & RUI_MENU_SEPARATOR)
        {
            if (item.Id || item.Text || item.Flags != RUI_MENU_SEPARATOR) return E_INVALIDARG;
            continue;
        }
        if (!item.Id || item.Id > INT_MAX || !item.Text || !*item.Text) return E_INVALIDARG;
        for (UINT j = 0; j < i; ++j) if (item.Id == options->Items[j].Id) return E_INVALIDARG;
        if (item.Id == options->DefaultId) defaultFound = true;
    }
    if (!defaultFound) return E_INVALIDARG;
    HMENU menu = CreatePopupMenu();
    if (!menu) return E_OUTOFMEMORY;
    for (UINT i = 0; i < options->ItemCount; ++i)
    {
        const RUI_MENU_ITEM &item = options->Items[i];
        MENUITEMINFOW info = { sizeof(info) };
        info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_STRING;
        info.fType = (item.Flags & RUI_MENU_SEPARATOR) ? MFT_SEPARATOR : MFT_STRING;
        if (item.Flags & RUI_MENU_RADIO) info.fType |= MFT_RADIOCHECK;
        info.fState = ((item.Flags & RUI_MENU_DISABLED) ? MFS_DISABLED : MFS_ENABLED) |
                      ((item.Flags & RUI_MENU_CHECKED) ? MFS_CHECKED : 0) |
                      ((item.Id && item.Id == options->DefaultId) ? MFS_DEFAULT : 0);
        info.wID = item.Id;
        info.dwTypeData = (LPWSTR)item.Text;
        if (!InsertMenuItemW(menu, i, TRUE, &info))
        {
            DWORD error = GetLastError();
            DestroyMenu(menu);
            return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
        }
    }
    TPMPARAMS params = { sizeof(params), options->Exclude };
    UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
    if (options->Flags & RUI_POPUP_RIGHT_ALIGN) flags |= TPM_RIGHTALIGN;
    if (options->Flags & RUI_POPUP_RTL) flags |= TPM_LAYOUTRTL;
    *command = TrackPopupMenuEx(menu, flags, options->Position.x, options->Position.y, options->Owner,
                               (options->Flags & RUI_POPUP_EXCLUDE_RECT) ? &params : NULL);
    DestroyMenu(menu);
    return *command ? S_OK : S_FALSE;
}
