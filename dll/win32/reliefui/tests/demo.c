/*
 * PROJECT:     ReliefUI SDK example
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Build an interactive gallery using only the public C interface
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include <reliefui.h>

static RUI_HANDLE Frame;
static HWND Notifications[4], Controls[4];
static BOOL Automatic;
static LPCWSTR Status = L"支持键盘导航、操作回调和自动关闭";
static const LPCWSTR Titles[] = { L"提示", L"操作成功", L"需要注意", L"操作失败" };
static const LPCWSTR Bodies[] = {
    L"应用可以在窗口内显示消息，同时保留你的工作。",
    L"更改已保存。你可以继续操作，或查看详细信息。",
    L"部分设置还需要确认。关闭通知不会修改设置。",
    L"未能完成操作。你可以查看详情后重试。"
};

static int Scale(int value)
{
    RUI_THEME_STATE state = { sizeof(state) };
    RuiGetTheme(Frame, &state);
    return MulDiv(value, state.Dpi, 96);
}

static RUI_NOTIFICATION_CONTENT Content(UINT severity)
{
    RUI_NOTIFICATION_CONTENT content = { sizeof(content) };
    content.Severity = severity;
    content.TimeoutMilliseconds = Automatic ? 8000 : 0;
    content.Title = Titles[severity];
    content.Text = Bodies[severity];
    content.ActionText = L"查看详情";
    content.DismissText = L"关闭";
    content.Theme = Frame;
    return content;
}

static void RefreshNotifications(void)
{
    UINT i;
    for (i = 0; i < _countof(Notifications); ++i)
    {
        RUI_NOTIFICATION_CONTENT content = Content(i);
        if (Notifications[i]) RuiUpdateNotification(Notifications[i], &content);
    }
    RuiInvalidateFrame(Frame, NULL);
}

static void ShowDialog(HWND window)
{
    RUI_DIALOG_BUTTON buttons[] = { { 1001, L"保存更改" }, { 1002, L"放弃更改" } };
    RUI_DIALOG_OPTIONS options = { sizeof(options) };
    RUI_DIALOG_RESULT result = { sizeof(result) };
    options.Owner = window;
    options.Title = L"ReliefUI 对话框";
    options.Heading = L"是否保存这些更改？";
    options.Text = L"保存后可以继续工作，也可以取消并返回当前窗口。";
    options.Details = L"保存将更新当前文档；放弃更改会保留上次保存的版本。";
    options.VerificationText = L"记住本次选择";
    options.CommonButtons = TDCBF_CANCEL_BUTTON;
    options.Flags = RUI_DIALOG_ALLOW_CANCEL | RUI_DIALOG_SHOW_ICON;
    options.Severity = RUI_SEVERITY_INFORMATION;
    options.Buttons = buttons;
    options.ButtonCount = _countof(buttons);
    options.DefaultButton = 1001;
    if (SUCCEEDED(RuiShowDialog(&options, &result)))
    {
        Status = result.Button == 1001 ? L"对话框：已选择保存" :
                 result.Button == 1002 ? L"对话框：已选择放弃" : L"对话框：已取消";
        RuiInvalidateFrame(Frame, NULL);
    }
}

static void ShowMenu(HWND window)
{
    RUI_MENU_ITEM items[] = {
        { 1, 0, L"重新显示全部通知" },
        { 2, Automatic ? RUI_MENU_CHECKED : 0, L"8 秒后自动关闭" },
        { 0, RUI_MENU_SEPARATOR, NULL },
        { 3, RUI_MENU_DISABLED, L"不可用的操作" }
    };
    RUI_POPUP_OPTIONS options = { sizeof(options) };
    RECT rect;
    UINT command;
    GetWindowRect(Controls[1], &rect);
    options.Owner = window;
    options.Position = (POINT){ rect.left, rect.bottom };
    options.Flags = RUI_POPUP_EXCLUDE_RECT;
    options.Exclude = rect;
    options.ItemCount = _countof(items);
    options.Items = items;
    options.DefaultId = 1;
    if (RuiShowPopupMenu(&options, &command) == S_OK)
    {
        if (command == 2)
        {
            Automatic = !Automatic;
            SendMessageW(Controls[3], BM_SETCHECK, Automatic ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        RefreshNotifications();
    }
}

static LRESULT CALLBACK Message(PVOID context, HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    UNREFERENCED_PARAMETER(context);
    if (message == WM_COMMAND && HIWORD(wp) == BN_CLICKED)
    {
        switch (LOWORD(wp))
        {
            case 100: ShowDialog(window); return 0;
            case 101: ShowMenu(window); return 0;
            case 102: RefreshNotifications(); return 0;
            case 103:
                Automatic = SendMessageW(Controls[3], BM_GETCHECK, 0, 0) == BST_CHECKED;
                RefreshNotifications();
                return 0;
        }
    }
    if (message == WM_DESTROY) PostQuitMessage(0);
    return RuiProcessFrameMessage(Frame, message, wp, lp);
}

static void CALLBACK Paint(PVOID context, RUI_HANDLE canvas, const RECT *client)
{
    RUI_THEME_STATE theme = { sizeof(theme) };
    RUI_DRAW draw = { sizeof(draw), RUI_DRAW_FILL };
    UNREFERENCED_PARAMETER(context);
    RuiGetTheme(Frame, &theme);
    draw.Bounds = *client;
    draw.Color = theme.Colors.Window;
    RuiDraw(canvas, &draw);
    draw.Kind = RUI_DRAW_TEXT;
    draw.Bounds = (RECT){ Scale(28), Scale(56), client->right - Scale(28), Scale(102) };
    draw.Font = theme.Fonts[RUI_TEXT_TITLE];
    draw.Color = theme.Colors.Text;
    draw.Text = L"ReliefUI 交互组件";
    draw.Format = DT_SINGLELINE | DT_VCENTER;
    RuiDraw(canvas, &draw);
    draw.Font = theme.Fonts[RUI_TEXT_BODY];
    draw.Bounds.top = Scale(108);
    draw.Bounds.bottom = Scale(140);
    draw.Text = L"对话框 · 弹出菜单 · 应用内通知";
    draw.Color = theme.Colors.TextSecondary;
    RuiDraw(canvas, &draw);
    draw.Bounds.top = Scale(612);
    draw.Bounds.bottom = Scale(650);
    draw.Text = Status;
    RuiDraw(canvas, &draw);
}

static void CALLBACK Layout(PVOID context, const RECT *client)
{
    UINT i;
    int gap = Scale(16), margin = Scale(28);
    int width = max(0L, (client->right - margin * 2 - gap) / 2);
    UNREFERENCED_PARAMETER(context);
    for (i = 0; i < 3; ++i)
        if (Controls[i]) MoveWindow(Controls[i], margin + (Scale(148) + gap) * i, Scale(158), Scale(148), Scale(36), TRUE);
    if (Controls[3]) MoveWindow(Controls[3], margin, Scale(206), Scale(300), Scale(32), TRUE);
    for (i = 0; i < _countof(Notifications); ++i)
        if (Notifications[i]) MoveWindow(Notifications[i], margin + (width + gap) * (i % 2),
                                         Scale(256) + (Scale(162) + gap) * (i / 2), width, Scale(162), TRUE);
}

static void CALLBACK Event(PVOID context, HWND window, UINT event)
{
    UNREFERENCED_PARAMETER(context);
    UNREFERENCED_PARAMETER(window);
    if (event == RUI_NOTIFICATION_ACTION) Status = L"已收到通知的操作按钮回调";
    else if (event == RUI_NOTIFICATION_DISMISSED) Status = L"通知已关闭；点击“显示通知”可重新显示";
    else if (event == RUI_NOTIFICATION_TIMED_OUT) Status = L"通知已自动关闭；悬停或聚焦会暂停关闭";
    if (event != RUI_NOTIFICATION_DESTROYED) RuiInvalidateFrame(Frame, NULL);
}

static void CALLBACK ThemeChanged(PVOID context)
{
    UINT i;
    UNREFERENCED_PARAMETER(context);
    for (i = 0; i < _countof(Controls); ++i)
        if (Controls[i]) RuiApplyControlTheme(Controls[i], Frame);
    RefreshNotifications();
}

static void CALLBACK Created(PVOID context)
{
    static const LPCWSTR labels[] = { L"打开对话框", L"打开菜单", L"显示通知", L"8 秒后自动关闭通知" };
    RUI_FRAME_STATE state = { sizeof(state) };
    RUI_CONTROL_OPTIONS control = { sizeof(control), RUI_CONTROL_BUTTON };
    RUI_NOTIFICATION_OPTIONS notification = { sizeof(notification) };
    UINT i;
    UNREFERENCED_PARAMETER(context);
    RuiGetFrame(Frame, &state);
    control.Parent = state.Window;
    control.Theme = Frame;
    control.Style = WS_VISIBLE | WS_TABSTOP;
    control.Bounds = (RECT){ 0, 0, 140, 36 };
    for (i = 0; i < _countof(Controls); ++i)
    {
        control.Id = 100 + i;
        control.Text = labels[i];
        if (i == 3) control.Kind = RUI_CONTROL_TOGGLE;
        RuiCreateControl(&control, &Controls[i]);
    }
    notification.Parent = state.Window;
    notification.Bounds = (RECT){ 0, 0, 380, 162 };
    notification.Event = Event;
    for (i = 0; i < _countof(Notifications); ++i)
    {
        notification.Id = 200 + i;
        notification.Content = Content(i);
        RuiCreateNotification(&notification, &Notifications[i]);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show)
{
    RUI_FRAME_CALLBACKS callbacks = { sizeof(callbacks), NULL, Message, Created, Layout, Paint, ThemeChanged };
    RUI_WINDOW_OPTIONS options = { sizeof(options), L"ReliefUI.Demo", L"ReliefUI SDK", NULL, 870, 720, show };
    HWND window;
    MSG message;
    UNREFERENCED_PARAMETER(instance);
    UNREFERENCED_PARAMETER(previous);
    UNREFERENCED_PARAMETER(command);
    if (FAILED(RuiInitialize(RUI_ABI_VERSION))) return 1;
    if (FAILED(RuiCreateFrame(&callbacks, &Frame))) { RuiUninitialize(); return 1; }
    if (FAILED(RuiShowFrame(Frame, &options, &window))) { RuiDestroyObject(Frame); RuiUninitialize(); return 1; }
    while (GetMessageW(&message, NULL, 0, 0) > 0)
        if (!IsDialogMessageW(window, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    RuiDestroyObject(Frame);
    RuiUninitialize();
    return 0;
}
