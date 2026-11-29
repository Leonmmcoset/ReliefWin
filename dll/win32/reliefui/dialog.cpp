/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Theme-aware Fluent content dialogs with native keyboard and accessibility controls
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "private.h"
#include <reliefui.h>
#include <new>
#include <limits.h>

namespace
{

const UINT CommonFlags[] = { TDCBF_OK_BUTTON, TDCBF_YES_BUTTON, TDCBF_NO_BUTTON,
                            TDCBF_CANCEL_BUTTON, TDCBF_RETRY_BUTTON, TDCBF_CLOSE_BUTTON };
const INT CommonIds[] = { IDOK, IDYES, IDNO, IDCANCEL, IDRETRY, IDCLOSE };
const LPCWSTR CommonText[] = { L"OK", L"Yes", L"No", L"Cancel", L"Retry", L"Close" };

HRESULT LastError()
{
    DWORD error = GetLastError();
    return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
}

HMODULE Module()
{
    HMODULE module = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&RuiShowDialog, &module);
    return module;
}

void LoadText(UINT id, LPCWSTR fallback, WCHAR (&text)[96])
{
    if (!LoadStringW(Module(), id, text, _countof(text))) lstrcpynW(text, fallback, _countof(text));
}

struct WindowText
{
    explicit WindowText(HWND window)
    {
        INT length = GetWindowTextLengthW(window);
        if (length < 0 || length == INT_MAX) return;
        Data = (LPWSTR)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ((SIZE_T)length + 1) * sizeof(WCHAR));
        if (Data) GetWindowTextW(window, Data, length + 1);
    }
    ~WindowText() { if (Data) HeapFree(GetProcessHeap(), 0, Data); }
    LPWSTR Data = NULL;
};

struct Dialog;
enum class Kind { Heading, Body, Details, Verification, Expand, Action, CommandLink };

struct Widget
{
    Dialog *Owner = NULL;
    HWND Window = NULL;
    RECT Bounds = {};
    Kind Type = Kind::Body;
    INT Id = 0;
    bool Visible = false, Hot = false;
};

LRESULT CALLBACK WidgetProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);

struct Dialog
{
    explicit Dialog(const RUI_DIALOG_OPTIONS &options) : Options(options) {}
    ~Dialog()
    {
        if (Background) DeleteObject(Background);
    }

    INT Scale(INT value) const { return Theme.Scale(value); }
    bool Alive() const { return Window && !Completed; }
    Widget *Find(INT id)
    {
        for (UINT i = 0; i < Count; ++i) if (Widgets[i].Id == id) return &Widgets[i];
        return NULL;
    }
    HRESULT Notify(UINT message, WPARAM wp = 0, LPARAM lp = 0)
    { return Options.Callback ? Options.Callback(Options.Context, Window, message, wp, lp) : S_OK; }
    void Fail(HRESULT status)
    {
        Status = status;
        if (Window) EndDialog(Window, 0);
    }
    HFONT Font(const Widget &widget) const
    { return Theme.Font(widget.Type == Kind::Heading ? ReliefUIImpl::TextStyle::Subtitle : ReliefUIImpl::TextStyle::Body); }

    bool Add(Kind kind, INT id, LPCWSTR text)
    {
        if (!Alive() || Count == _countof(Widgets)) return false;
        Widget &widget = Widgets[Count++];
        widget.Owner = this;
        widget.Type = kind;
        widget.Id = id;
        bool button = kind == Kind::Verification || kind == Kind::Expand || kind == Kind::Action || kind == Kind::CommandLink;
        DWORD style = WS_CHILD | WS_VISIBLE;
        style |= button ? WS_TABSTOP | (kind == Kind::Verification ? BS_AUTOCHECKBOX : BS_PUSHBUTTON) : SS_LEFT | SS_NOPREFIX | SS_EDITCONTROL;
        widget.Window = CreateWindowExW(0, button ? WC_BUTTONW : WC_STATICW, text ? text : L"", style,
            0, 0, 0, 0, Window, (HMENU)(INT_PTR)id, Module(), NULL);
        if (!widget.Window || !Alive()) return false;
        if (!SetWindowSubclass(widget.Window, WidgetProc, 1, (DWORD_PTR)&widget)) return false;
        SendMessageW(widget.Window, WM_SETFONT, (WPARAM)Font(widget), FALSE);
        return Alive() && widget.Window;
    }

    bool Initialize(HWND window)
    {
        Window = window;
        Theme.Update(Options.Owner);
        Background = CreateSolidBrush(Theme.Colors().Card);
        if (!Background) { Fail(E_OUTOFMEMORY); return false; }
        if (!Add(Kind::Heading, RUI_DIALOG_HEADING_CONTROL, Options.Heading ? Options.Heading : Options.Title) ||
            !Add(Kind::Body, RUI_DIALOG_TEXT_CONTROL, Options.Text) ||
            !Add(Kind::Details, RUI_DIALOG_DETAILS_CONTROL, Options.Details) ||
            !Add(Kind::Verification, RUI_DIALOG_VERIFICATION_CONTROL, Options.VerificationText))
        { if (Alive()) Fail(LastError()); return false; }
        WCHAR text[96];
        LoadText(210, L"Show details", text);
        if (!Add(Kind::Expand, RUI_DIALOG_EXPAND_CONTROL, text)) { if (Alive()) Fail(LastError()); return false; }
        for (UINT i = 0; i < Options.ButtonCount; ++i)
            if (!Add((Options.Flags & RUI_DIALOG_COMMAND_LINKS) ? Kind::CommandLink : Kind::Action,
                     Options.Buttons[i].Id, Options.Buttons[i].Text)) { if (Alive()) Fail(LastError()); return false; }
        for (UINT i = 0; i < _countof(CommonFlags); ++i)
            if ((Options.CommonButtons & CommonFlags[i]) || (!Options.ButtonCount && !Options.CommonButtons && i == 0))
            {
                LoadText(200 + i, CommonText[i], text);
                if (!Add(Kind::Action, CommonIds[i], text)) { if (Alive()) Fail(LastError()); return false; }
            }
        if (!Alive()) return false;
        Primary = Options.DefaultButton;
        if (!Primary)
            for (UINT i = 0; i < Count; ++i)
                if (Widgets[i].Type == Kind::Action || Widgets[i].Type == Kind::CommandLink) { Primary = Widgets[i].Id; break; }
        Default = Primary;
        CanCancel = (Options.Flags & RUI_DIALOG_ALLOW_CANCEL) || Find(IDCANCEL);
        SetWindowTextW(Window, Options.Title ? Options.Title : Options.Heading ? Options.Heading : L"");
        SendMessageW(Find(RUI_DIALOG_VERIFICATION_CONTROL)->Window, BM_SETCHECK,
                     (Options.Flags & RUI_DIALOG_VERIFICATION_CHECKED) ? BST_CHECKED : BST_UNCHECKED, 0);
        Initialized = true;
        ApplyFrame();
        Layout();
        if (!Alive()) return false;
        Notify(TDN_DIALOG_CONSTRUCTED);
        if (!Alive()) return false;
        Notify(TDN_CREATED);
        if (Alive())
        {
            Widget *first = Find(Default);
            if (first && first->Window) SetFocus(first->Window);
        }
        return false;
    }

    void ApplyFrame()
    {
        BOOL dark = Theme.IsDark();
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        DwmSetWindowAttribute(Window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(Window, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        COLORREF border = Theme.Colors().Divider;
        DwmSetWindowAttribute(Window, DWMWA_BORDER_COLOR, &border, sizeof(border));
    }

    INT Measure(const Widget &widget, INT width)
    {
        WindowText text(widget.Window);
        if (!text.Data) { Status = E_OUTOFMEMORY; return 0; }
        if (!*text.Data) return 0;
        HDC dc = GetDC(Window);
        if (!dc) { Status = LastError(); return 0; }
        HGDIOBJ old = SelectObject(dc, Font(widget));
        RECT bounds = { 0, 0, max(1, width), 0 };
        DrawTextW(dc, text.Data, -1, &bounds, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
        if (old) SelectObject(dc, old);
        ReleaseDC(Window, dc);
        if (bounds.bottom > INT_MAX / 64) { Status = HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW); return 0; }
        return max(0L, bounds.bottom);
    }

    INT Arrange(INT width)
    {
        INT margin = min(Scale(24), width / 4), inner = max(1, width - 2 * margin), gap = Scale(8);
        INT y = margin, iconWidth = (Options.Flags & RUI_DIALOG_SHOW_ICON) ? Scale(44) : 0;
        Widget &heading = *Find(RUI_DIALOG_HEADING_CONTROL);
        INT height = max(Measure(heading, max(1, inner - iconWidth)), iconWidth ? Scale(32) : 0);
        heading.Bounds = { margin + iconWidth, y, width - margin, y + height };
        heading.Visible = height > 0;
        IconBounds = { margin, y, margin + Scale(32), y + Scale(32) };
        y += height;
        Widget &body = *Find(RUI_DIALOG_TEXT_CONTROL);
        height = Measure(body, inner);
        body.Visible = height > 0;
        if (height) y += Scale(12);
        body.Bounds = { margin, y, width - margin, y + height };
        y += height;
        for (UINT i = 0; i < Count; ++i)
        {
            Widget &widget = Widgets[i];
            if (widget.Type != Kind::CommandLink) continue;
            y += Scale(12);
            height = max(Scale(52), Measure(widget, max(1, inner - Scale(60))) + Scale(24));
            widget.Bounds = { margin, y, width - margin, y + height };
            widget.Visible = true;
            y += height;
        }
        Widget &details = *Find(RUI_DIALOG_DETAILS_CONTROL);
        Widget &expand = *Find(RUI_DIALOG_EXPAND_CONTROL);
        expand.Visible = GetWindowTextLengthW(details.Window) > 0;
        if (expand.Visible) y += Scale(12);
        expand.Bounds = { margin, y, width - margin, y + (expand.Visible ? Scale(32) : 0) };
        y = expand.Bounds.bottom;
        details.Visible = Expanded && expand.Visible;
        if (details.Visible) y += gap;
        height = details.Visible ? Measure(details, inner) : 0;
        details.Bounds = { margin, y, width - margin, y + height };
        y += height;
        Widget &check = *Find(RUI_DIALOG_VERIFICATION_CONTROL);
        check.Visible = GetWindowTextLengthW(check.Window) > 0;
        if (check.Visible) y += Scale(12);
        height = check.Visible ? max(Scale(32), Measure(check, max(1, inner - Scale(30))) + Scale(4)) : 0;
        check.Bounds = { margin, y, width - margin, y + height };
        y += height + margin;
        FooterTop = y;
        Widget *actions[38];
        UINT count = 0;
        for (UINT i = 0; i < Count; ++i) if (Widgets[i].Type == Kind::Action) actions[count++] = &Widgets[i];
        if (!count) return y;
        y += margin;
        UINT columns = min(count, (UINT)max(1, min(3, (inner + gap) / max(1, Scale(112) + gap))));
        INT buttonWidth = max(1, (inner - gap * (columns - 1)) / columns);
        for (UINT i = 0; i < count; i += columns)
        {
            height = Scale(34);
            UINT rowCount = min(columns, count - i);
            for (UINT j = 0; j < rowCount; ++j)
                height = max(height, Measure(*actions[i + j], max(1, buttonWidth - Scale(24))) + Scale(16));
            for (UINT j = 0; j < rowCount; ++j)
            {
                Widget &widget = *actions[i + j];
                INT left = margin + j * (buttonWidth + gap);
                widget.Bounds = { left, y, left + buttonWidth, y + height };
                widget.Visible = true;
            }
            y += height + gap;
        }
        return y - gap + margin;
    }

    void Place()
    {
        for (UINT i = 0; i < Count && Alive(); ++i)
        {
            Widget &widget = Widgets[i];
            if (!widget.Window) { Fail(E_ABORT); return; }
            const RECT &r = widget.Bounds;
            if (!SetWindowPos(widget.Window, NULL, r.left, r.top - Offset, max(0L, r.right - r.left),
                              max(0L, r.bottom - r.top), SWP_NOZORDER | SWP_NOACTIVATE)) { Fail(LastError()); return; }
            if (Alive() && widget.Window) ShowWindow(widget.Window, widget.Visible ? SW_SHOWNA : SW_HIDE);
        }
        if (Alive()) InvalidateRect(Window, NULL, TRUE);
    }

    void Layout()
    {
        if (!Alive() || !Initialized || LayingOut) return;
        LayingOut = true;
        MONITORINFO monitor = { sizeof(monitor) };
        if (!GetMonitorInfoW(MonitorFromWindow(Options.Owner ? Options.Owner : Window, MONITOR_DEFAULTTONEAREST), &monitor))
        { LayingOut = false; Fail(LastError()); return; }
        RECT work = monitor.rcWork;
        INT width = max(1L, min((LONG)Scale(520), work.right - work.left - Scale(32)));
        INT maxHeight = max(1L, work.bottom - work.top - Scale(32));
        ContentHeight = Arrange(width);
        bool scroll = ContentHeight > maxHeight;
        if (scroll) ContentHeight = Arrange(max(1, width - GetSystemMetrics(SM_CXVSCROLL)));
        Height = max(1, min(ContentHeight, maxHeight));
        Offset = max(0, min(Offset, ContentHeight - Height));
        if (FAILED(Status)) { LayingOut = false; Fail(Status); return; }
        RECT center = work;
        if (Options.Owner) GetWindowRect(Options.Owner, &center);
        INT x = max(work.left, min(center.left + (center.right - center.left - width) / 2, work.right - width));
        INT y = max(work.top, min(center.top + (center.bottom - center.top - Height) / 2, work.bottom - Height));
        ShowScrollBar(Window, SB_VERT, scroll);
        if (Alive()) SetWindowPos(Window, NULL, x, y, width, Height, SWP_NOZORDER | SWP_NOACTIVATE);
        if (Alive())
        {
            SCROLLINFO info = { sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, max(0, ContentHeight - 1), (UINT)Height, Offset };
            SetScrollInfo(Window, SB_VERT, &info, TRUE);
            HRGN region = CreateRoundRectRgn(0, 0, width + 1, Height + 1, Scale(16), Scale(16));
            if (region && !SetWindowRgn(Window, region, TRUE)) DeleteObject(region);
            Place();
        }
        LayingOut = false;
    }

    void Scroll(INT offset)
    {
        if (!Alive() || LayingOut) return;
        Offset = max(0, min(offset, ContentHeight - Height));
        SetScrollPos(Window, SB_VERT, Offset, TRUE);
        LayingOut = true;
        Place();
        LayingOut = false;
    }

    void Reveal(const Widget &widget)
    {
        if (widget.Bounds.top < Offset) Scroll(widget.Bounds.top - Scale(8));
        else if (widget.Bounds.bottom > Offset + Height) Scroll(widget.Bounds.bottom - Height + Scale(8));
    }

    void Select(INT id)
    {
        if (!Alive() || Selecting) return;
        Widget *widget = Find(id);
        if (widget && (widget->Type != Kind::Action && widget->Type != Kind::CommandLink)) return;
        if (widget && (!widget->Window || !IsWindowEnabled(widget->Window))) return;
        if (!widget && (id != IDCANCEL || !CanCancel)) return;
        Selecting = true;
        HRESULT decision = Notify(TDN_BUTTON_CLICKED, id);
        Selecting = false;
        if (!Alive() || decision == S_FALSE) return;
        Button = id;
        Checked = SendMessageW(Find(RUI_DIALOG_VERIFICATION_CONTROL)->Window, BM_GETCHECK, 0, 0) == BST_CHECKED;
        Completed = true;
        EndDialog(Window, id);
    }

    void ToggleDetails()
    {
        if (!Alive()) return;
        Expanded = !Expanded;
        WCHAR text[96];
        LoadText(Expanded ? 211 : 210, Expanded ? L"Hide details" : L"Show details", text);
        SetWindowTextW(Find(RUI_DIALOG_EXPAND_CONTROL)->Window, text);
        Layout();
        if (Alive()) Notify(TDN_EXPANDO_BUTTON_CLICKED, Expanded);
    }

    void Refresh()
    {
        if (!Alive() || LayingOut) return;
        Theme.Update(Window);
        HBRUSH brush = CreateSolidBrush(Theme.Colors().Card);
        if (!brush) { Fail(E_OUTOFMEMORY); return; }
        HBRUSH previous = Background;
        Background = brush;
        for (UINT i = 0; i < Count && Alive(); ++i)
            SendMessageW(Widgets[i].Window, WM_SETFONT, (WPARAM)Font(Widgets[i]), TRUE);
        if (previous) DeleteObject(previous);
        if (Alive()) { ApplyFrame(); Layout(); }
    }

    void Paint(HDC dc)
    {
        RECT bounds;
        GetClientRect(Window, &bounds);
        ReliefUIImpl::Canvas canvas(dc, bounds);
        if (!canvas.Valid()) { FillRect(dc, &bounds, Background); return; }
        const auto &colors = Theme.Colors();
        canvas.Fill(bounds, colors.Card);
        RECT footer = { 0, FooterTop - Offset, bounds.right, bounds.bottom };
        if (footer.top < footer.bottom)
        {
            canvas.Fill(footer, colors.Window);
            canvas.Line(0, footer.top, bounds.right, footer.top, colors.Divider);
        }
        if (Options.Flags & RUI_DIALOG_SHOW_ICON)
        {
            static const LPCWSTR names[] = { L"info_20_regular", L"checkmark_circle_20_regular", L"alert_20_regular", L"alert_20_regular" };
            RECT icon = IconBounds;
            OffsetRect(&icon, 0, -Offset);
            canvas.Icon(names[Options.Severity], icon, colors.Text);
        }
        canvas.FrameRound(bounds, (FLOAT)Scale(8), colors.Divider);
    }

    void PaintWidget(Widget &widget, HDC dc)
    {
        RECT bounds;
        GetClientRect(widget.Window, &bounds);
        ReliefUIImpl::Canvas canvas(dc, bounds);
        if (!canvas.Valid()) return;
        const auto &colors = Theme.Colors();
        WindowText text(widget.Window);
        if (!text.Data) return;
        bool action = widget.Type == Kind::Action || widget.Type == Kind::CommandLink;
        bool enabled = IsWindowEnabled(widget.Window) != FALSE;
        LRESULT state = SendMessageW(widget.Window, BM_GETSTATE, 0, 0);
        bool pressed = (state & BST_PUSHED) != 0;
        bool primary = action && widget.Id == Primary && enabled;
        COLORREF background = widget.Type == Kind::Action ? colors.Window : colors.Card;
        COLORREF foreground = enabled ? colors.Text : colors.TextDisabled;
        canvas.Fill(bounds, background);
        RECT content = bounds;
        if (action)
        {
            COLORREF fill = primary ? colors.Accent : pressed ? colors.Selected : widget.Hot ? colors.CardHover : colors.ControlFill;
            if (primary) foreground = colors.AccentText;
            canvas.FillRound(bounds, (FLOAT)Scale(4), fill);
            canvas.FrameRound(bounds, (FLOAT)Scale(4), primary ? colors.Accent : colors.ControlStroke);
            InflateRect(&content, -Scale(12), -Scale(4));
            if (widget.Type == Kind::CommandLink)
            {
                RECT icon = { content.left, (bounds.bottom - Scale(16)) / 2, content.left + Scale(16), (bounds.bottom + Scale(16)) / 2 };
                canvas.Icon(L"chevron_right_16_regular", icon, foreground);
                content.left += Scale(28);
            }
            INT textHeight = Measure(widget, max(1L, content.right - content.left));
            content.top += max(0L, (content.bottom - content.top - textHeight) / 2);
            canvas.Text(text.Data, content, Font(widget), foreground,
                        DT_WORDBREAK | (widget.Type == Kind::Action ? DT_CENTER : DT_LEFT));
        }
        else if (widget.Type == Kind::Verification)
        {
            RECT box = { Scale(2), (bounds.bottom - Scale(18)) / 2, Scale(20), (bounds.bottom + Scale(18)) / 2 };
            bool checked = SendMessageW(widget.Window, BM_GETCHECK, 0, 0) == BST_CHECKED;
            canvas.FillRound(box, (FLOAT)Scale(4), checked ? colors.Accent : widget.Hot ? colors.CardHover : colors.ControlFill);
            canvas.FrameRound(box, (FLOAT)Scale(4), checked ? colors.Accent : colors.ControlStrongStroke);
            if (checked) canvas.Icon(L"checkmark_16_regular", box, colors.AccentText);
            content.left = Scale(30);
            INT textHeight = Measure(widget, max(1L, content.right - content.left));
            content.top += max(0L, (content.bottom - content.top - textHeight) / 2);
            canvas.Text(text.Data, content, Font(widget), foreground, DT_LEFT | DT_WORDBREAK);
        }
        else if (widget.Type == Kind::Expand)
        {
            if (widget.Hot) canvas.FillRound(bounds, (FLOAT)Scale(4), colors.SubtleHover);
            RECT icon = { Scale(2), (bounds.bottom - Scale(12)) / 2, Scale(14), (bounds.bottom + Scale(12)) / 2 };
            canvas.Icon(Expanded ? L"chevron_up_12_regular" : L"chevron_down_12_regular", icon, foreground);
            content.left = Scale(26);
            canvas.Text(text.Data, content, Font(widget), foreground, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        }
        if (GetFocus() == widget.Window && !(SendMessageW(widget.Window, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
        {
            RECT focus = bounds;
            InflateRect(&focus, -Scale(2), -Scale(2));
            canvas.FrameRound(focus, (FLOAT)Scale(3), foreground);
        }
    }

    RUI_DIALOG_OPTIONS Options;
    ReliefUIImpl::Theme Theme;
    Widget Widgets[43];
    UINT Count = 0;
    HWND Window = NULL;
    HBRUSH Background = NULL;
    HRESULT Status = S_OK;
    INT Primary = 0, Default = 0, Button = 0, ContentHeight = 0, Height = 0, Offset = 0, FooterTop = 0;
    RECT IconBounds = {};
    BOOL Checked = FALSE;
    bool Initialized = false, Completed = false, Selecting = false, Expanded = false, CanCancel = false, LayingOut = false;
};

LRESULT CALLBACK WidgetProc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    Widget &widget = *(Widget *)data;
    Dialog &dialog = *widget.Owner;
    bool interactive = widget.Type != Kind::Heading && widget.Type != Kind::Body && widget.Type != Kind::Details;
    switch (message)
    {
        case WM_NCDESTROY:
            widget.Window = NULL;
            RemoveWindowSubclass(window, WidgetProc, id);
            return DefSubclassProc(window, message, wp, lp);
        case WM_ERASEBKGND:
            if (interactive) return 1;
            break;
        case WM_PAINT:
            if (interactive)
            {
                PAINTSTRUCT paint;
                HDC dc = BeginPaint(window, &paint);
                dialog.PaintWidget(widget, dc);
                EndPaint(window, &paint);
                return 0;
            }
            break;
        case WM_PRINTCLIENT:
            if (interactive) { dialog.PaintWidget(widget, (HDC)wp); return 0; }
            break;
        case WM_MOUSEMOVE:
            if (interactive && !widget.Hot)
            {
                TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, window, 0 };
                TrackMouseEvent(&track);
                widget.Hot = true;
                InvalidateRect(window, NULL, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            widget.Hot = false;
            InvalidateRect(window, NULL, FALSE);
            break;
        case WM_SETFOCUS:
            dialog.Reveal(widget);
            break;
    }
    LRESULT result = DefSubclassProc(window, message, wp, lp);
    if (widget.Window && interactive && (message == WM_SETFOCUS || message == WM_KILLFOCUS ||
        message == BM_SETCHECK || message == BM_SETSTATE || message == BM_SETSTYLE || message == WM_ENABLE || message == WM_UPDATEUISTATE))
        InvalidateRect(window, NULL, FALSE);
    return result;
}

INT_PTR Reply(HWND window, LRESULT result)
{
    SetWindowLongPtrW(window, DWLP_MSGRESULT, result);
    return TRUE;
}

INT_PTR CALLBACK DialogProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    Dialog *dialog = (Dialog *)GetWindowLongPtrW(window, DWLP_USER);
    if (message == WM_INITDIALOG)
    {
        dialog = (Dialog *)lp;
        SetWindowLongPtrW(window, DWLP_USER, lp);
        return dialog->Initialize(window);
    }
    if (!dialog) return FALSE;
    switch (message)
    {
        case WM_COMMAND:
            if (HIWORD(wp) == BN_CLICKED && lp)
            {
                for (UINT i = 0; i < dialog->Count; ++i)
                {
                    Widget &widget = dialog->Widgets[i];
                    if (widget.Window != (HWND)lp) continue;
                    if (widget.Type == Kind::Expand) dialog->ToggleDetails();
                    else if (widget.Type == Kind::Verification)
                        dialog->Notify(TDN_VERIFICATION_CLICKED, SendMessageW(widget.Window, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    else dialog->Select(widget.Id);
                    return TRUE;
                }
            }
            if (!lp)
            {
                if (LOWORD(wp) == IDCANCEL) { if (dialog->CanCancel) dialog->Select(IDCANCEL); }
                else dialog->Select(dialog->Default);
            }
            return TRUE;
        case WM_CLOSE:
            if (dialog->CanCancel) dialog->Select(IDCANCEL);
            return TRUE;
        case DM_GETDEFID: return Reply(window, MAKELONG(dialog->Default, DC_HASDEFID));
        case DM_SETDEFID:
            if (dialog->Find((INT)wp)) dialog->Default = (INT)wp;
            return Reply(window, TRUE);
        case TDM_CLICK_BUTTON:
            dialog->Select((INT)wp);
            return Reply(window, 0);
        case TDM_ENABLE_BUTTON:
        {
            Widget *widget = dialog->Find((INT)wp);
            if (widget && (widget->Type == Kind::Action || widget->Type == Kind::CommandLink)) EnableWindow(widget->Window, lp != 0);
            return Reply(window, 0);
        }
        case TDM_CLICK_VERIFICATION:
        {
            Widget *check = dialog->Find(RUI_DIALOG_VERIFICATION_CONTROL);
            SendMessageW(check->Window, BM_SETCHECK, wp ? BST_CHECKED : BST_UNCHECKED, 0);
            if (lp && check->Visible) SetFocus(check->Window);
            if (dialog->Alive()) dialog->Notify(TDN_VERIFICATION_CLICKED, wp != 0);
            return Reply(window, 0);
        }
        case TDM_SET_ELEMENT_TEXT:
        case TDM_UPDATE_ELEMENT_TEXT:
        {
            INT id = wp == TDE_CONTENT ? RUI_DIALOG_TEXT_CONTROL : wp == TDE_MAIN_INSTRUCTION ? RUI_DIALOG_HEADING_CONTROL :
                     wp == TDE_EXPANDED_INFORMATION ? RUI_DIALOG_DETAILS_CONTROL : 0;
            Widget *widget = dialog->Find(id);
            if (widget && SetWindowTextW(widget->Window, lp ? (LPCWSTR)lp : L"")) dialog->Layout();
            return Reply(window, 0);
        }
        case WM_PAINT:
        {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(window, &paint);
            dialog->Paint(dc);
            EndPaint(window, &paint);
            return TRUE;
        }
        case WM_ERASEBKGND: return Reply(window, 1);
        case WM_CTLCOLORSTATIC:
            SetBkMode((HDC)wp, TRANSPARENT);
            SetBkColor((HDC)wp, dialog->Theme.Colors().Card);
            SetTextColor((HDC)wp, dialog->Theme.Colors().Text);
            return (INT_PTR)dialog->Background;
        case WM_SIZE: dialog->Layout(); return TRUE;
        case WM_DPICHANGED:
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
        case WM_SETTINGCHANGE:
            if (dialog->Initialized) dialog->Refresh();
            return TRUE;
        case WM_MOUSEWHEEL:
            dialog->Scroll(dialog->Offset - GET_WHEEL_DELTA_WPARAM(wp) * dialog->Scale(48) / WHEEL_DELTA);
            return Reply(window, 0);
        case WM_VSCROLL:
        {
            INT offset = dialog->Offset;
            SCROLLINFO info = { sizeof(info), SIF_TRACKPOS };
            GetScrollInfo(window, SB_VERT, &info);
            switch (LOWORD(wp))
            {
                case SB_LINEUP: offset -= dialog->Scale(32); break;
                case SB_LINEDOWN: offset += dialog->Scale(32); break;
                case SB_PAGEUP: offset -= dialog->Height; break;
                case SB_PAGEDOWN: offset += dialog->Height; break;
                case SB_THUMBTRACK: offset = info.nTrackPos; break;
                case SB_TOP: offset = 0; break;
                case SB_BOTTOM: offset = dialog->ContentHeight; break;
            }
            dialog->Scroll(offset);
            return TRUE;
        }
        case WM_DESTROY:
            if (!dialog->Completed && SUCCEEDED(dialog->Status)) dialog->Status = E_ABORT;
            dialog->Notify(TDN_DESTROYED);
            return TRUE;
        case WM_NCDESTROY:
            dialog->Window = NULL;
            SetWindowLongPtrW(window, DWLP_USER, 0);
            return FALSE;
    }
    return FALSE;
}

}

extern "C" HRESULT WINAPI RuiShowDialog(const RUI_DIALOG_OPTIONS *options, RUI_DIALOG_RESULT *result)
{
    if (!result) return E_POINTER;
    if (result->Size != sizeof(*result)) return E_INVALIDARG;
    result->Button = 0;
    result->VerificationChecked = FALSE;
    if (!options) return E_POINTER;
    if (options->Size != sizeof(*options) || (options->Flags & ~0x0fu) || options->Severity > RUI_SEVERITY_ERROR ||
        options->ButtonCount > 32 || (options->ButtonCount && !options->Buttons) || (options->CommonButtons & ~0x3fu) ||
        ((options->Flags & RUI_DIALOG_VERIFICATION_CHECKED) && !options->VerificationText)) return E_INVALIDARG;
    if (options->Owner)
    {
        if (!IsWindow(options->Owner)) return E_INVALIDARG;
        if (GetWindowThreadProcessId(options->Owner, NULL) != GetCurrentThreadId()) return RPC_E_WRONG_THREAD;
    }
    bool defaultFound = !options->DefaultButton;
    for (UINT i = 0; i < options->ButtonCount; ++i)
    {
        const RUI_DIALOG_BUTTON &button = options->Buttons[i];
        if (button.Id <= 0 || !button.Text || !*button.Text) return E_INVALIDARG;
        for (UINT j = 0; j < i; ++j) if (options->Buttons[j].Id == button.Id) return E_INVALIDARG;
        for (UINT j = 0; j < _countof(CommonFlags); ++j)
            if (button.Id == CommonIds[j] && (options->CommonButtons & CommonFlags[j])) return E_INVALIDARG;
        if (button.Id == options->DefaultButton) defaultFound = true;
    }
    for (UINT i = 0; i < _countof(CommonFlags); ++i)
        if ((options->CommonButtons & CommonFlags[i]) && options->DefaultButton == CommonIds[i]) defaultFound = true;
    if (!options->ButtonCount && !options->CommonButtons && options->DefaultButton == IDOK) defaultFound = true;
    if (!defaultFound) return E_INVALIDARG;
    if (!ReliefUIImpl::Startup()) return E_OUTOFMEMORY;
    HRESULT status;
    {
        Dialog dialog(*options);
        struct alignas(DWORD)
        {
            DLGTEMPLATE Header;
            WORD Menu, Class, Title;
        } layout = {};
        layout.Header.style = WS_POPUP | WS_CLIPCHILDREN | DS_CENTER;
        layout.Header.dwExtendedStyle = WS_EX_CONTROLPARENT;
        layout.Header.cx = 260;
        layout.Header.cy = 160;
        SetLastError(ERROR_SUCCESS);
        INT_PTR value = DialogBoxIndirectParamW(Module(), &layout.Header, options->Owner, DialogProc, (LPARAM)&dialog);
        status = FAILED(dialog.Status) ? dialog.Status : value == -1 ? LastError() : !dialog.Completed ? E_ABORT : S_OK;
        if (SUCCEEDED(status)) { result->Button = dialog.Button; result->VerificationChecked = dialog.Checked; }
    }
    ReliefUIImpl::Shutdown();
    return status;
}
