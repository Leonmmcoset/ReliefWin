/*
 * PROJECT:     ReliefUI
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Versioned C interface for shared desktop user interfaces
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#ifndef RELIEFUI_H
#define RELIEFUI_H

#include <windows.h>
#include <commctrl.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RUI_ABI_VERSION 0x00010000u
#define RUI_FONT_COUNT 5

#ifdef RELIEFUI_BUILD
#define RUI_API
#else
#define RUI_API __declspec(dllimport)
#endif

#pragma pack(push, 8)

DECLARE_HANDLE(RUI_HANDLE);

typedef enum RUI_TEXT_STYLE
{
    RUI_TEXT_CAPTION, RUI_TEXT_BODY, RUI_TEXT_BODY_STRONG, RUI_TEXT_SUBTITLE, RUI_TEXT_TITLE
} RUI_TEXT_STYLE;

typedef struct RUI_PALETTE
{
    COLORREF Window, Text, TextSecondary, TextTertiary, TextDisabled;
    COLORREF SubtleHover, SubtlePressed, Selected, Card, CardHover, CardBorder, Divider;
    COLORREF ControlFill, ControlFillFocus, ControlStroke, ControlStrongStroke;
    COLORREF Accent, AccentText, Glyph, CloseHover, CloseText;
    COLORREF TabStrip, TabSelected, ToolbarBand, Content;
} RUI_PALETTE;

typedef struct RUI_BAND_PALETTE
{
    COLORREF Band, BandShade, BandLine, BandBottom, Box, BoxLine, Command, CommandBottom;
    COLORREF TabBorder, Text, Glyph, GlyphDisabled, Window, Body, PanelLine;
} RUI_BAND_PALETTE;

#define RUI_THEME_REFRESH 0x01u
#define RUI_THEME_DPI 0x02u
#define RUI_THEME_FOLLOW_SYSTEM 0x04u
#define RUI_THEME_DARK_PREFERENCE 0x08u
#define RUI_THEME_MATERIAL 0x10u
#define RUI_STATE_DARK 0x01u
#define RUI_STATE_HIGH_CONTRAST 0x02u
#define RUI_STATE_MATERIAL 0x04u

typedef struct RUI_THEME_OPTIONS
{
    DWORD Size, Mask;
    HWND Window;
    UINT Dpi;
    BOOL FollowSystem;
    INT DarkPreference;
} RUI_THEME_OPTIONS;

typedef struct RUI_THEME_STATE
{
    DWORD Size, Flags;
    UINT Dpi;
    RUI_PALETTE Colors;
    HFONT Fonts[RUI_FONT_COUNT];
} RUI_THEME_STATE;

typedef enum RUI_DRAW_KIND
{
    RUI_DRAW_FILL, RUI_DRAW_ROUND, RUI_DRAW_FRAME, RUI_DRAW_ELLIPSE,
    RUI_DRAW_LINE, RUI_DRAW_TEXT, RUI_DRAW_ICON, RUI_DRAW_CLIP, RUI_DRAW_RESET_CLIP, RUI_DRAW_PANEL
} RUI_DRAW_KIND;

typedef struct RUI_DRAW
{
    DWORD Size;
    UINT Kind;
    RECT Bounds;
    COLORREF Color;
    FLOAT Radius, Width;
    HFONT Font;
    LPCWSTR Text;
    UINT Format;
} RUI_DRAW;

typedef enum RUI_FRAME_METRIC
{
    RUI_METRIC_CAPTION_HEIGHT, RUI_METRIC_GLASS_WIDTH, RUI_METRIC_GLASS_TOP,
    RUI_METRIC_CAPTION_BUTTON_HEIGHT, RUI_METRIC_CLIENT_CAPTION
} RUI_FRAME_METRIC;

typedef enum RUI_GLASS_TONE
{
    RUI_GLASS_TEXT, RUI_GLASS_SECONDARY, RUI_GLASS_DISABLED, RUI_GLASS_HOVER,
    RUI_GLASS_SELECTED, RUI_GLASS_STROKE, RUI_GLASS_CLEAR
} RUI_GLASS_TONE;

typedef struct RUI_FRAME_CALLBACKS
{
    DWORD Size;
    PVOID Context;
    LRESULT (CALLBACK *Message)(PVOID, HWND, UINT, WPARAM, LPARAM);
    VOID (CALLBACK *Created)(PVOID);
    VOID (CALLBACK *Layout)(PVOID, const RECT *);
    VOID (CALLBACK *Paint)(PVOID, RUI_HANDLE, const RECT *);
    VOID (CALLBACK *ThemeChanged)(PVOID);
    BOOL (CALLBACK *IsCaptionClient)(PVOID, POINT);
    INT (CALLBACK *Metric)(PVOID, UINT);
} RUI_FRAME_CALLBACKS;

typedef struct RUI_WINDOW_OPTIONS
{
    DWORD Size;
    LPCWSTR ClassName, Title;
    HICON Icon;
    INT Width, Height, Show;
} RUI_WINDOW_OPTIONS;

typedef struct RUI_FRAME_STATE
{
    DWORD Size;
    HWND Window;
    RECT PaintBounds;
    INT CaptionButtonsWidth;
    BOOL Active, ClientCaption;
} RUI_FRAME_STATE;

typedef struct RUI_NAVIGATION_OPTIONS
{
    DWORD Size;
    HWND Parent;
    RUI_HANDLE Theme;
    UINT BackId, ForwardId;
    LPCWSTR BackTip, ForwardTip;
    COLORREF Glyph, Disabled;
} RUI_NAVIGATION_OPTIONS;

#define RUI_NAVIGATION_COLORS 0x01u
#define RUI_NAVIGATION_POSITION 0x02u
#define RUI_NAVIGATION_ENABLED 0x04u

typedef struct RUI_NAVIGATION_STATE
{
    DWORD Size, Mask;
    COLORREF Glyph, Disabled;
    INT Left, CenterY;
    BOOL BackEnabled, ForwardEnabled;
} RUI_NAVIGATION_STATE;

typedef enum RUI_TAB_EVENT
{
    RUI_TAB_SELECT, RUI_TAB_CLOSE, RUI_TAB_MOVE, RUI_TAB_MENU, RUI_TAB_NEW, RUI_TAB_NEW_MENU
} RUI_TAB_EVENT;

typedef struct RUI_TAB_OPTIONS
{
    DWORD Size;
    HWND Parent;
    HFONT Font;
    LPCWSTR ClassName;
    PVOID Context;
    VOID (CALLBACK *Event)(PVOID, UINT, INT, INT, POINT);
} RUI_TAB_OPTIONS;

typedef struct RUI_TAB_ITEM
{
    LPCWSTR Title;
    INT IconIndex;
    BOOL Attention;
} RUI_TAB_ITEM;

#define RUI_TAB_SHADE 0x01u
#define RUI_TAB_COLORS 0x02u
#define RUI_TAB_MENU_BUTTON 0x04u
#define RUI_TAB_FONT 0x08u

typedef struct RUI_TAB_STATE
{
    DWORD Size, Mask;
    INT ShadeBottom;
    COLORREF Background, ActiveFill;
    BOOL MenuButton;
    HFONT Font;
} RUI_TAB_STATE;

typedef enum RUI_CONTROL_KIND
{
    RUI_CONTROL_BUTTON, RUI_CONTROL_TOGGLE, RUI_CONTROL_CHECKBOX, RUI_CONTROL_CHOICE,
    RUI_CONTROL_SLIDER, RUI_CONTROL_TEXTBOX, RUI_CONTROL_LABEL, RUI_CONTROL_PROGRESS,
    RUI_CONTROL_LIST, RUI_CONTROL_TABS
} RUI_CONTROL_KIND;

typedef struct RUI_CONTROL_OPTIONS
{
    DWORD Size;
    UINT Kind;
    HWND Parent;
    UINT_PTR Id;
    LPCWSTR Text;
    RECT Bounds;
    DWORD Style, ExStyle;
    RUI_HANDLE Theme;
} RUI_CONTROL_OPTIONS;

typedef enum RUI_SEVERITY
{
    RUI_SEVERITY_INFORMATION, RUI_SEVERITY_SUCCESS, RUI_SEVERITY_WARNING, RUI_SEVERITY_ERROR
} RUI_SEVERITY;

#define RUI_DIALOG_ALLOW_CANCEL 0x01u
#define RUI_DIALOG_VERIFICATION_CHECKED 0x02u
#define RUI_DIALOG_COMMAND_LINKS 0x04u
#define RUI_DIALOG_SHOW_ICON 0x08u

typedef struct RUI_DIALOG_BUTTON
{
    INT Id;
    LPCWSTR Text;
} RUI_DIALOG_BUTTON;

typedef struct RUI_DIALOG_OPTIONS
{
    DWORD Size, Flags;
    HWND Owner;
    LPCWSTR Title, Heading, Text, Details, VerificationText;
    UINT CommonButtons, ButtonCount;
    const RUI_DIALOG_BUTTON *Buttons;
    INT DefaultButton;
    UINT Severity;
    PVOID Context;
    HRESULT (CALLBACK *Callback)(PVOID, HWND, UINT, WPARAM, LPARAM);
} RUI_DIALOG_OPTIONS;

typedef struct RUI_DIALOG_RESULT
{
    DWORD Size;
    INT Button;
    BOOL VerificationChecked;
} RUI_DIALOG_RESULT;

typedef enum RUI_DIALOG_CONTROL
{
    RUI_DIALOG_HEADING_CONTROL = -1001,
    RUI_DIALOG_TEXT_CONTROL = -1002,
    RUI_DIALOG_DETAILS_CONTROL = -1003,
    RUI_DIALOG_VERIFICATION_CONTROL = -1004,
    RUI_DIALOG_EXPAND_CONTROL = -1005
} RUI_DIALOG_CONTROL;

#define RUI_MENU_DISABLED 0x01u
#define RUI_MENU_CHECKED 0x02u
#define RUI_MENU_RADIO 0x04u
#define RUI_MENU_SEPARATOR 0x08u
#define RUI_POPUP_RIGHT_ALIGN 0x01u
#define RUI_POPUP_RTL 0x02u
#define RUI_POPUP_EXCLUDE_RECT 0x04u

typedef struct RUI_MENU_ITEM
{
    UINT Id, Flags;
    LPCWSTR Text;
} RUI_MENU_ITEM;

typedef struct RUI_POPUP_OPTIONS
{
    DWORD Size, Flags;
    HWND Owner;
    POINT Position;
    RECT Exclude;
    UINT ItemCount;
    const RUI_MENU_ITEM *Items;
    UINT DefaultId;
} RUI_POPUP_OPTIONS;

typedef enum RUI_NOTIFICATION_EVENT
{
    RUI_NOTIFICATION_ACTION = 1,
    RUI_NOTIFICATION_DISMISSED,
    RUI_NOTIFICATION_TIMED_OUT,
    RUI_NOTIFICATION_DESTROYED
} RUI_NOTIFICATION_EVENT;

typedef enum RUI_NOTIFICATION_CONTROL
{
    RUI_NOTIFICATION_ACTION_BUTTON = 1,
    RUI_NOTIFICATION_DISMISS_BUTTON,
    RUI_NOTIFICATION_TITLE,
    RUI_NOTIFICATION_TEXT,
    RUI_NOTIFICATION_ICON
} RUI_NOTIFICATION_CONTROL;

typedef struct RUI_NOTIFICATION_CONTENT
{
    DWORD Size;
    UINT Severity, TimeoutMilliseconds;
    LPCWSTR Title, Text, ActionText, DismissText;
    RUI_HANDLE Theme;
} RUI_NOTIFICATION_CONTENT;

typedef struct RUI_NOTIFICATION_OPTIONS
{
    DWORD Size;
    HWND Parent;
    UINT_PTR Id;
    RECT Bounds;
    RUI_NOTIFICATION_CONTENT Content;
    PVOID Context;
    VOID (CALLBACK *Event)(PVOID, HWND, UINT);
} RUI_NOTIFICATION_OPTIONS;

RUI_API DWORD WINAPI RuiGetVersion(VOID);
RUI_API HRESULT WINAPI RuiInitialize(DWORD Version);
RUI_API HRESULT WINAPI RuiUninitialize(VOID);
RUI_API HRESULT WINAPI RuiDestroyObject(RUI_HANDLE Object);
RUI_API HRESULT WINAPI RuiCreateTheme(RUI_HANDLE *Theme);
RUI_API HRESULT WINAPI RuiSetTheme(RUI_HANDLE Theme, const RUI_THEME_OPTIONS *Options);
RUI_API HRESULT WINAPI RuiGetTheme(RUI_HANDLE Theme, RUI_THEME_STATE *State);
RUI_API HRESULT WINAPI RuiCreateCanvas(HDC Target, const RECT *Bounds, RUI_HANDLE *Canvas);
RUI_API HRESULT WINAPI RuiGetCanvasDC(RUI_HANDLE Canvas, HDC *Dc);
RUI_API HRESULT WINAPI RuiDraw(RUI_HANDLE Canvas, const RUI_DRAW *Draw);
RUI_API HRESULT WINAPI RuiFlushCanvas(RUI_HANDLE Canvas);
RUI_API HRESULT WINAPI RuiMeasureText(RUI_HANDLE Canvas, LPCWSTR Text, HFONT Font, SIZE *Size);
RUI_API HRESULT WINAPI RuiFillRound(HDC Dc, const RECT *Bounds, FLOAT Radius, COLORREF Color);
RUI_API HRESULT WINAPI RuiFillGlass(HDC Dc, const RECT *Bounds, FLOAT Radius, COLORREF Color, BYTE Opacity);
RUI_API HRESULT WINAPI RuiCreateIcon(LPCWSTR Name, INT Size, COLORREF Color, HICON *Icon);
RUI_API HRESULT WINAPI RuiGetBandPalette(RUI_BAND_PALETTE *Palette, DWORD Size);
RUI_API HRESULT WINAPI RuiCreateFrame(const RUI_FRAME_CALLBACKS *Callbacks, RUI_HANDLE *Frame);
RUI_API HRESULT WINAPI RuiShowFrame(RUI_HANDLE Frame, const RUI_WINDOW_OPTIONS *Options, HWND *Window);
RUI_API HRESULT WINAPI RuiGetFrame(RUI_HANDLE Frame, RUI_FRAME_STATE *State);
RUI_API LRESULT WINAPI RuiProcessFrameMessage(RUI_HANDLE Frame, UINT Message, WPARAM WParam, LPARAM LParam);
RUI_API LRESULT WINAPI RuiDefaultFrameProc(RUI_HANDLE Frame, UINT Message, WPARAM WParam, LPARAM LParam);
RUI_API HRESULT WINAPI RuiInvalidateFrame(RUI_HANDLE Frame, const RECT *Bounds);
RUI_API HRESULT WINAPI RuiGetFrameColor(RUI_HANDLE Frame, UINT Tone, COLORREF *Color);
RUI_API HRESULT WINAPI RuiGetFrameFont(RUI_HANDLE Frame, UINT Style, HFONT *Font);
RUI_API HRESULT WINAPI RuiUpdateFrameFonts(RUI_HANDLE Frame);
RUI_API HRESULT WINAPI RuiDrawCaption(RUI_HANDLE Frame, RUI_HANDLE Canvas, const RECT *Client, COLORREF Background);
RUI_API HRESULT WINAPI RuiGetCaptionButton(RUI_HANDLE Frame, UINT Button, RECT *Bounds);
RUI_API HRESULT WINAPI RuiCreateNavigation(const RUI_NAVIGATION_OPTIONS *Options, RUI_HANDLE *Navigation);
RUI_API HRESULT WINAPI RuiUpdateNavigation(RUI_HANDLE Navigation, const RUI_NAVIGATION_STATE *State);
RUI_API HRESULT WINAPI RuiNavigationNotify(RUI_HANDLE Navigation, const NMHDR *Header, COLORREF Background, LRESULT *Result);
RUI_API HRESULT WINAPI RuiGetObjectWindow(RUI_HANDLE Object, HWND *Window);
RUI_API HRESULT WINAPI RuiCreateTabBand(const RUI_TAB_OPTIONS *Options, RUI_HANDLE *Tabs);
RUI_API HRESULT WINAPI RuiSetTabs(RUI_HANDLE Tabs, const RUI_TAB_ITEM *Items, UINT Count, INT Active);
RUI_API HRESULT WINAPI RuiUpdateTabBand(RUI_HANDLE Tabs, const RUI_TAB_STATE *State);
RUI_API HRESULT WINAPI RuiCreateControl(const RUI_CONTROL_OPTIONS *Options, HWND *Window);
RUI_API HRESULT WINAPI RuiApplyControlTheme(HWND Window, RUI_HANDLE Theme);
RUI_API HRESULT WINAPI RuiShowDialog(const RUI_DIALOG_OPTIONS *Options, RUI_DIALOG_RESULT *Result);
RUI_API HRESULT WINAPI RuiShowPopupMenu(const RUI_POPUP_OPTIONS *Options, UINT *Command);
RUI_API HRESULT WINAPI RuiCreateNotification(const RUI_NOTIFICATION_OPTIONS *Options, HWND *Window);
RUI_API HRESULT WINAPI RuiUpdateNotification(HWND Window, const RUI_NOTIFICATION_CONTENT *Content);
RUI_API HRESULT WINAPI RuiDismissNotification(HWND Window);

#pragma pack(pop)

#ifdef __cplusplus
}
#endif
#endif
