/*
 * PROJECT:     ReliefWin API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Exercise modal selection, notification events and reentrant teardown
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include <reliefui.h>
#include <stdio.h>
#include <limits.h>

static unsigned Checks, Failures;
static HWND Owner;
static BOOL CancelMenu, MenuInspected;
static UINT Events[5];
static BOOL DestroyOnAction, DestroyOnDismiss;
static HRESULT NestedUpdate, NestedDismiss;
static RUI_NOTIFICATION_CONTENT Content;

static void Check(BOOL condition, const char *name)
{
    ++Checks;
    if (!condition) ++Failures;
    printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
    fflush(stdout);
}

static void Pump(DWORD duration)
{
    ULONGLONG end = GetTickCount64() + duration;
    MSG message;
    while (GetTickCount64() < end)
    {
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 10, QS_ALLINPUT);
    }
}

static LRESULT CALLBACK OwnerProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_INITMENUPOPUP)
    {
        HMENU menu = (HMENU)wp;
        MENUITEMINFOW info = { sizeof(info), MIIM_STATE | MIIM_FTYPE };
        BOOL valid = GetMenuItemCount(menu) == 4;
        valid = valid && GetMenuItemInfoW(menu, 51, FALSE, &info) &&
                (info.fState & (MFS_CHECKED | MFS_DEFAULT)) == (MFS_CHECKED | MFS_DEFAULT) &&
                (info.fType & MFT_RADIOCHECK);
        valid = valid && GetMenuItemInfoW(menu, 52, FALSE, &info) && (info.fState & MFS_DISABLED);
        valid = valid && GetMenuItemInfoW(menu, 1, TRUE, &info) && (info.fType & MFT_SEPARATOR);
        MenuInspected = valid;
        PostMessageW(window, WM_APP + 1, 0, 0);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }
    if (message == WM_APP + 1)
    {
        if (CancelMenu) EndMenu();
        else
        {
            PostMessageW(window, WM_KEYDOWN, VK_HOME, 0);
            PostMessageW(window, WM_KEYDOWN, VK_RETURN, 0);
        }
        return 0;
    }
    if (message == WM_TIMER && wp == 77) { EndMenu(); return 0; }
    return DefWindowProcW(window, message, wp, lp);
}

typedef struct DIALOG_STATE
{
    INT Button;
    UINT Created, Clicked, Destroyed;
    BOOL Veto;
} DIALOG_STATE;

static HRESULT CALLBACK DialogEvent(PVOID context, HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    DIALOG_STATE *state = context;
    UNREFERENCED_PARAMETER(wp);
    UNREFERENCED_PARAMETER(lp);
    if (message == TDN_CREATED)
    {
        ++state->Created;
        PostMessageW(window, TDM_CLICK_BUTTON, state->Button, 0);
    }
    if (message == TDN_BUTTON_CLICKED)
    {
        ++state->Clicked;
        if (state->Veto && state->Clicked == 1)
        {
            PostMessageW(window, TDM_CLICK_BUTTON, state->Button, 0);
            return S_FALSE;
        }
    }
    if (message == TDN_DESTROYED) ++state->Destroyed;
    return S_OK;
}

static HRESULT CALLBACK FluentDialogEvent(PVOID context, HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    UNREFERENCED_PARAMETER(context);
    UNREFERENCED_PARAMETER(wp);
    UNREFERENCED_PARAMETER(lp);
    if (message == TDN_CREATED)
    {
        RECT first = {0}, second = {0}, cancel = {0};
        WCHAR text[64];
        HWND heading = GetDlgItem(window, RUI_DIALOG_HEADING_CONTROL);
        Check(!(GetWindowLongW(window, GWL_STYLE) & WS_CAPTION), "Fluent dialog has no classic caption bar");
        GetWindowRect(GetDlgItem(window, 101), &first);
        GetWindowRect(GetDlgItem(window, 102), &second);
        GetWindowRect(GetDlgItem(window, IDCANCEL), &cancel);
        Check(first.top && first.top == second.top && second.top == cancel.top &&
              first.right <= second.left && second.right <= cancel.left,
              "Fluent dialog actions form one horizontal row");
        GetWindowTextW(heading, text, _countof(text));
        Check(heading && !lstrcmpW(text, L"Choose an action"), "Fluent heading remains available as native text");
        Check(!IsWindowEnabled(Owner), "Fluent dialog blocks its owner while open");
        {
            RUI_HANDLE theme = NULL;
            RUI_THEME_STATE state = { sizeof(state) };
            HDC dc = CreateCompatibleDC(NULL);
            BITMAPINFO info = { { sizeof(BITMAPINFOHEADER), first.right - first.left, first.bottom - first.top,
                                 1, 32, BI_RGB } };
            void *bits;
            HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
            HGDIOBJ old = bitmap ? SelectObject(dc, bitmap) : NULL;
            COLORREF color;
            RuiCreateTheme(&theme);
            RuiGetTheme(theme, &state);
            SendMessageW(GetDlgItem(window, 101), WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT);
            color = GetPixel(dc, 10, (first.bottom - first.top) / 2);
            Check(bitmap && color == state.Colors.Accent, "primary action paints the current theme accent");
            RuiDestroyObject(theme);
            if (old) SelectObject(dc, old);
            if (bitmap) DeleteObject(bitmap);
            if (dc) DeleteDC(dc);
        }
        {
            RECT before, after;
            GetWindowRect(window, &before);
            SendMessageW(GetDlgItem(window, RUI_DIALOG_EXPAND_CONTROL), BM_CLICK, 0, 0);
            GetWindowRect(window, &after);
            Check((GetWindowLongW(GetDlgItem(window, RUI_DIALOG_DETAILS_CONTROL), GWL_STYLE) & WS_VISIBLE) &&
                  after.bottom - after.top > before.bottom - before.top, "expanding details grows the Fluent dialog");
            SendMessageW(GetDlgItem(window, RUI_DIALOG_EXPAND_CONTROL), BM_CLICK, 0, 0);
            GetWindowRect(window, &after);
            Check(!(GetWindowLongW(GetDlgItem(window, RUI_DIALOG_DETAILS_CONTROL), GWL_STYLE) & WS_VISIBLE) &&
                  after.bottom - after.top == before.bottom - before.top, "collapsing details restores the dialog height");
        }
        SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)L"Updated content");
        GetDlgItemTextW(window, RUI_DIALOG_TEXT_CONTROL, text, _countof(text));
        Check(!lstrcmpW(text, L"Updated content"), "dialog content updates through the existing message contract");
        SendMessageW(window, TDM_CLICK_VERIFICATION, TRUE, FALSE);
        PostMessageW(window, TDM_CLICK_BUTTON, 101, 0);
    }
    return S_OK;
}

static HRESULT CALLBACK KeyboardDialogEvent(PVOID context, HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    UINT mode = (UINT)(UINT_PTR)context;
    UNREFERENCED_PARAMETER(wp);
    UNREFERENCED_PARAMETER(lp);
    if (message == TDN_CREATED)
    {
        if (mode == 1)
        {
            SendMessageW(window, TDM_ENABLE_BUTTON, 101, FALSE);
            Check(!IsWindowEnabled(GetDlgItem(window, 101)), "disable message updates the native action state");
            SendMessageW(window, TDM_CLICK_BUTTON, 101, 0);
            Check(IsWindow(window), "disabled action does not dismiss the dialog");
            SendMessageW(window, TDM_ENABLE_BUTTON, 101, TRUE);
            PostMessageW(window, WM_KEYDOWN, VK_RETURN, 0);
        }
        else if (mode == 2) PostMessageW(window, WM_KEYDOWN, VK_ESCAPE, 0);
        else
        {
            RECT work, bounds;
            MONITORINFO monitor = { sizeof(monitor) };
            GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
            work = monitor.rcWork;
            GetWindowRect(window, &bounds);
            Check((GetWindowLongW(window, GWL_STYLE) & WS_VSCROLL) && bounds.top >= work.top && bounds.bottom <= work.bottom,
                  "long dialog content scrolls within the monitor work area");
            SendMessageW(window, WM_VSCROLL, SB_BOTTOM, 0);
            PostMessageW(window, TDM_CLICK_BUTTON, 101, 0);
        }
    }
    return S_OK;
}

static void DialogTests(void)
{
    DIALOG_STATE state = { 101, 0, 0, 0, TRUE };
    RUI_DIALOG_BUTTON buttons[] = { { 101, L"Continue" }, { 102, L"Keep open" } };
    RUI_DIALOG_OPTIONS options = { sizeof(options) };
    RUI_DIALOG_RESULT result = { sizeof(result) };
    options.Owner = Owner;
    options.Title = L"ReliefUI dialog test";
    options.Heading = L"Choose an action";
    options.Text = L"A callback may keep the dialog open.";
    options.Details = L"Additional details are available.";
    options.VerificationText = L"Remember this choice";
    options.Flags = RUI_DIALOG_SHOW_ICON | RUI_DIALOG_VERIFICATION_CHECKED | RUI_DIALOG_COMMAND_LINKS;
    options.Buttons = buttons;
    options.ButtonCount = _countof(buttons);
    options.DefaultButton = 101;
    options.Context = &state;
    options.Callback = DialogEvent;
    Check(RuiShowDialog(&options, &result) == S_OK && result.Button == 101 && result.VerificationChecked,
          "dialog returns custom button and verification state");
    Check(state.Created == 1 && state.Clicked == 2 && state.Destroyed == 1,
          "dialog forwards creation, veto and destruction callbacks");
    Check(IsWindowEnabled(Owner), "modal dialog restores owner input");
    buttons[1].Id = 101;
    Check(RuiShowDialog(&options, &result) == E_INVALIDARG && !result.Button && !result.VerificationChecked,
          "duplicate dialog IDs fail with cleared output");
    buttons[1].Id = 102;
    options.DefaultButton = 999;
    Check(RuiShowDialog(&options, &result) == E_INVALIDARG, "missing dialog default is rejected");
    options.DefaultButton = 0;
    options.ButtonCount = 0;
    options.Buttons = NULL;
    options.CommonButtons = TDCBF_CANCEL_BUTTON;
    options.Flags = RUI_DIALOG_ALLOW_CANCEL;
    state.Button = IDCANCEL;
    state.Veto = FALSE;
    Check(RuiShowDialog(&options, &result) == S_OK && result.Button == IDCANCEL && !result.VerificationChecked,
          "dialog supports cancel and unchecked verification");
    options.CommonButtons = 0;
    options.DefaultButton = IDOK;
    state.Button = IDOK;
    Check(RuiShowDialog(&options, &result) == S_OK && result.Button == IDOK,
          "empty button list uses native default OK button");
    options.Flags = 0x80000000;
    Check(RuiShowDialog(&options, &result) == E_INVALIDARG, "unknown dialog flags fail");
    Check(RuiShowDialog(NULL, &result) == E_POINTER && RuiShowDialog(&options, NULL) == E_POINTER,
          "null dialog arguments fail");
    options.Flags = RUI_DIALOG_ALLOW_CANCEL | RUI_DIALOG_SHOW_ICON;
    options.Buttons = buttons;
    options.ButtonCount = _countof(buttons);
    options.CommonButtons = TDCBF_CANCEL_BUTTON;
    options.DefaultButton = 101;
    options.Callback = FluentDialogEvent;
    Check(RuiShowDialog(&options, &result) == S_OK && result.Button == 101 && result.VerificationChecked,
          "Fluent dialog preserves selected action and verification result");
    options.Callback = KeyboardDialogEvent;
    options.Context = (PVOID)(UINT_PTR)1;
    Check(RuiShowDialog(&options, &result) == S_OK && result.Button == 101,
          "Enter activates the configured default action");
    options.Context = (PVOID)(UINT_PTR)2;
    Check(RuiShowDialog(&options, &result) == S_OK && result.Button == IDCANCEL,
          "Escape cancels a Fluent dialog");
    {
        WCHAR longText[4096];
        UINT i;
        for (i = 0; i < _countof(longText) - 1; ++i) longText[i] = (i % 32 == 31) ? L'\n' : L'x';
        longText[i] = 0;
        options.Text = longText;
        options.Context = (PVOID)(UINT_PTR)3;
        Check(RuiShowDialog(&options, &result) == S_OK && result.Button == 101,
              "scrollable dialog returns its action result");
    }
}

static void MenuTests(void)
{
    RUI_MENU_ITEM items[] = {
        { 51, RUI_MENU_CHECKED | RUI_MENU_RADIO, L"Selected item" },
        { 0, RUI_MENU_SEPARATOR, NULL },
        { 52, RUI_MENU_DISABLED, L"Unavailable item" },
        { 53, 0, L"Another item" }
    };
    RUI_POPUP_OPTIONS options = { sizeof(options) };
    UINT command = 999;
    options.Owner = Owner;
    options.Position = (POINT){ 180, 180 };
    options.Items = items;
    options.ItemCount = _countof(items);
    options.DefaultId = 51;
    CancelMenu = FALSE;
    SetTimer(Owner, 77, 2000, NULL);
    Check(RuiShowPopupMenu(&options, &command) == S_OK && command == 51,
          "menu returns the command selected with keyboard input");
    KillTimer(Owner, 77);
    Check(MenuInspected, "menu retains native checked, radio, disabled, separator and default state");
    CancelMenu = TRUE;
    options.Flags = RUI_POPUP_RIGHT_ALIGN | RUI_POPUP_RTL | RUI_POPUP_EXCLUDE_RECT;
    options.Exclude = (RECT){ 170, 150, 190, 175 };
    Check(RuiShowPopupMenu(&options, &command) == S_FALSE && !command,
          "menu cancellation clears output despite callback last-error changes");
    items[3].Id = 51;
    Check(RuiShowPopupMenu(&options, &command) == E_INVALIDARG && !command, "duplicate menu IDs fail");
    items[3].Id = 53;
    options.DefaultId = 99;
    Check(RuiShowPopupMenu(&options, &command) == E_INVALIDARG, "missing menu default fails");
    options.DefaultId = 51;
    options.ItemCount = 0;
    Check(RuiShowPopupMenu(&options, &command) == E_INVALIDARG, "empty menu fails");
    Check(RuiShowPopupMenu(NULL, &command) == E_POINTER && RuiShowPopupMenu(&options, NULL) == E_POINTER,
          "null menu arguments fail");
}

static void CALLBACK NotificationEvent(PVOID context, HWND window, UINT event)
{
    Check(context == Events, "notification retains callback context");
    if (event < _countof(Events)) ++Events[event];
    if ((event == RUI_NOTIFICATION_ACTION && DestroyOnAction) ||
        (event == RUI_NOTIFICATION_DISMISSED && DestroyOnDismiss)) DestroyWindow(window);
}

static LRESULT CALLBACK Reenter(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    if (message == WM_SETFONT)
    {
        RemoveWindowSubclass(window, Reenter, id);
        NestedUpdate = RuiUpdateNotification((HWND)data, &Content);
        NestedDismiss = RuiDismissNotification((HWND)data);
    }
    return DefSubclassProc(window, message, wp, lp);
}

static LRESULT CALLBACK DestroyDuringUpdate(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    if (message == WM_SETFONT)
    {
        RemoveWindowSubclass(window, DestroyDuringUpdate, id);
        DestroyWindow((HWND)data);
        return 0;
    }
    return DefSubclassProc(window, message, wp, lp);
}

static DWORD WINAPI WrongThread(PVOID context)
{
    HWND window = context;
    RUI_DIALOG_OPTIONS dialog = { sizeof(dialog) };
    RUI_DIALOG_RESULT result = { sizeof(result) };
    RUI_MENU_ITEM item = { 1, 0, L"Item" };
    RUI_POPUP_OPTIONS menu = { sizeof(menu) };
    UINT command;
    dialog.Owner = Owner;
    menu.Owner = Owner;
    menu.ItemCount = 1;
    menu.Items = &item;
    return RuiUpdateNotification(window, &Content) == RPC_E_WRONG_THREAD &&
           RuiDismissNotification(window) == RPC_E_WRONG_THREAD &&
           RuiShowDialog(&dialog, &result) == RPC_E_WRONG_THREAD &&
           RuiShowPopupMenu(&menu, &command) == RPC_E_WRONG_THREAD;
}

static void NotificationTests(void)
{
    RUI_NOTIFICATION_OPTIONS options = { sizeof(options) };
    HWND window = NULL, action, title, doomed;
    RUI_HANDLE theme;
    WCHAR text[128];
    HFONT font;
    HICON icon;
    LOGFONTW description;
    HANDLE thread;
    DWORD threadResult = 0;
    RECT rect;
    POINT cursor;
    options.Parent = Owner;
    options.Id = 200;
    options.Bounds = (RECT){ 20, 20, 480, 210 };
    options.Content = (RUI_NOTIFICATION_CONTENT){ sizeof(Content), RUI_SEVERITY_SUCCESS, 0,
        L"Saved successfully", L"Your changes are available.", L"Open", NULL, NULL };
    options.Context = Events;
    options.Event = NotificationEvent;
    Check(RuiCreateTheme(&theme) == S_OK, "create notification theme");
    options.Content.Theme = theme;
    Check(RuiCreateNotification(&options, &window) == S_OK && IsWindowVisible(window),
          "create visible notification");
    if (!IsWindow(window)) { RuiDestroyObject(theme); return; }
    action = GetDlgItem(window, RUI_NOTIFICATION_ACTION_BUTTON);
    title = GetDlgItem(window, RUI_NOTIFICATION_TITLE);
    font = (HFONT)SendMessageW(title, WM_GETFONT, 0, 0);
    icon = (HICON)SendDlgItemMessageW(window, RUI_NOTIFICATION_ICON, STM_GETICON, 0, 0);
    Check(action && title && icon && (GetWindowLongW(action, GWL_STYLE) & WS_TABSTOP),
          "notification exposes keyboard-accessible native children and icon");
    RuiDestroyObject(theme);
    Check(GetObjectW(font, sizeof(description), &description) == sizeof(description),
          "notification font survives destruction of source theme");
    GetWindowTextW(title, text, _countof(text));
    Check(!lstrcmpW(text, L"Saved successfully"), "notification title is available to native accessibility");
    GetWindowTextW(GetDlgItem(window, RUI_NOTIFICATION_DISMISS_BUTTON), text, _countof(text));
    Check(*text != 0, "notification has a localized default dismiss caption");
    SendMessageW(action, BM_CLICK, 0, 0);
    Check(Events[RUI_NOTIFICATION_ACTION] == 1 && IsWindowVisible(window), "action invokes callback without implicit dismissal");
    Check(RuiDismissNotification(window) == S_OK && !IsWindowVisible(window) && Events[RUI_NOTIFICATION_DISMISSED] == 1,
          "dismiss hides notification and emits one event");
    Check(RuiDismissNotification(window) == S_FALSE && Events[RUI_NOTIFICATION_DISMISSED] == 1,
          "repeated dismiss is a no-op");
    SendMessageW(action, BM_CLICK, 0, 0);
    Check(Events[RUI_NOTIFICATION_ACTION] == 1, "hidden notification ignores action clicks");
    Content = options.Content;
    Content.Theme = NULL;
    Content.Title = L"Updated notification";
    Content.Severity = RUI_SEVERITY_WARNING;
    Check(RuiUpdateNotification(window, &Content) == S_OK && IsWindowVisible(window), "update reopens a dismissed notification");
    GetWindowTextW(title, text, _countof(text));
    Check(!lstrcmpW(text, Content.Title), "update replaces displayed content");
    SetWindowSubclass(title, Reenter, 1, (DWORD_PTR)window);
    Check(RuiUpdateNotification(window, &Content) == S_OK &&
          NestedUpdate == HRESULT_FROM_WIN32(ERROR_BUSY) && NestedDismiss == HRESULT_FROM_WIN32(ERROR_BUSY),
          "reentrant updates and dismissals are rejected while applying content");
    thread = CreateThread(NULL, 0, WrongThread, window, 0, NULL);
    if (thread) { WaitForSingleObject(thread, INFINITE); GetExitCodeThread(thread, &threadResult); CloseHandle(thread); }
    Check(threadResult == 1, "interaction APIs reject cross-thread window access");
    Content.Title = NULL;
    Check(RuiUpdateNotification(window, &Content) == E_INVALIDARG && IsWindowVisible(window),
          "invalid updates preserve an existing notification");
    Content.Title = L"Timed notification";
    Content.TimeoutMilliseconds = USER_TIMER_MINIMUM - 1;
    Check(RuiUpdateNotification(window, &Content) == E_INVALIDARG, "invalid notification timeout fails");
    Content.TimeoutMilliseconds = 100;
    GetCursorPos(&cursor);
    GetWindowRect(window, &rect);
    SetCursorPos(rect.left + 4, rect.top + 4);
    SetFocus(Owner);
    Check(RuiUpdateNotification(window, &Content) == S_OK, "start notification timer");
    Pump(180);
    Check(IsWindowVisible(window) && !Events[RUI_NOTIFICATION_TIMED_OUT], "pointer hover pauses automatic dismissal");
    SetCursorPos(0, 0);
    SetFocus(action);
    Pump(180);
    Check(IsWindowVisible(window) && !Events[RUI_NOTIFICATION_TIMED_OUT], "keyboard interaction pauses automatic dismissal");
    SetFocus(Owner);
    Pump(300);
    Check(!IsWindowVisible(window) && Events[RUI_NOTIFICATION_TIMED_OUT] == 1,
          "notification expires once after interaction ends");
    Content.TimeoutMilliseconds = 0;
    Content.ActionText = NULL;
    RuiUpdateNotification(window, &Content);
    Check(!IsWindowVisible(action), "empty action text hides the action button");
    Content.ActionText = L"Open";
    RuiUpdateNotification(window, &Content);
    font = (HFONT)SendMessageW(title, WM_GETFONT, 0, 0);
    DestroyOnAction = TRUE;
    SendMessageW(action, BM_CLICK, 0, 0);
    DestroyOnAction = FALSE;
    Check(!IsWindow(window) && Events[RUI_NOTIFICATION_DESTROYED] == 1, "action callback can safely destroy the notification");
    Check(GetObjectType(font) == 0, "destruction releases the last notification font");
    options.Content = Content;
    Check(RuiCreateNotification(&options, &doomed) == S_OK, "create notification for reentrant teardown");
    title = GetDlgItem(doomed, RUI_NOTIFICATION_TITLE);
    SetWindowSubclass(title, DestroyDuringUpdate, 1, (DWORD_PTR)doomed);
    Check(RuiUpdateNotification(doomed, &Content) == HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) && !IsWindow(doomed),
          "notification destruction during font update is safe");
    RuiCreateNotification(&options, &doomed);
    title = GetDlgItem(doomed, RUI_NOTIFICATION_TITLE);
    SetWindowSubclass(title, DestroyDuringUpdate, 1, (DWORD_PTR)title);
    Check(RuiUpdateNotification(doomed, &Content) == HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE) && !IsWindow(doomed),
          "partial child destruction closes the incomplete notification safely");
    RuiCreateNotification(&options, &doomed);
    DestroyOnDismiss = TRUE;
    Check(RuiDismissNotification(doomed) == S_OK && !IsWindow(doomed), "dismiss callback can destroy its window");
    DestroyOnDismiss = FALSE;
    options.Bounds.right = options.Bounds.left;
    window = (HWND)1;
    Check(RuiCreateNotification(&options, &window) == E_INVALIDARG && !window, "empty notification bounds clear output");
    options.Bounds = (RECT){ INT_MIN, 0, INT_MAX, 100 };
    Check(RuiCreateNotification(&options, &window) == E_INVALIDARG, "overflowing notification bounds fail");
    options.Bounds = (RECT){ 20, 20, 480, 210 };
    RuiCreateNotification(&options, &window);
    font = (HFONT)SendDlgItemMessageW(window, RUI_NOTIFICATION_TITLE, WM_GETFONT, 0, 0);
    DestroyWindow(Owner);
    Owner = NULL;
    Check(!IsWindow(window) && !GetObjectType(font), "parent teardown releases notification and owned fonts");
    SetCursorPos(cursor.x, cursor.y);
}

int wmain(void)
{
    WNDCLASSW type = { 0 };
    type.lpfnWndProc = OwnerProc;
    type.hInstance = GetModuleHandleW(NULL);
    type.lpszClassName = L"ReliefUI.Interactions.Test";
    type.hCursor = LoadCursorW(NULL, IDC_ARROW);
    RegisterClassW(&type);
    Check(RuiInitialize(RUI_ABI_VERSION) == S_OK, "initialize interaction runtime");
    Owner = CreateWindowW(type.lpszClassName, L"ReliefUI interactions", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                          100, 100, 540, 310, NULL, NULL, type.hInstance, NULL);
    Check(Owner != NULL, "create interactive owner window");
    if (Owner) { SetForegroundWindow(Owner); DialogTests(); MenuTests(); NotificationTests(); }
    if (Owner) DestroyWindow(Owner);
    UnregisterClassW(type.lpszClassName, type.hInstance);
    Check(RuiUninitialize() == S_OK, "release interaction runtime");
    printf("ReliefUI interactions: %u checks, %u failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
