# ReliefUI SDK

ReliefUI is ReliefWin's shared desktop UI library. `reliefui.dll` provides a
versioned C ABI for themes, DPI-scaled fonts, drawing, Fluent icons, window frames,
navigation buttons, tab bands, native Win32 controls, dialogs, popup menus and
in-app notifications. System applications and
third-party applications use the same implementation. It does not require a
shared C++ runtime or compiler-specific C++ object layout at the DLL boundary.

The C ABI is defined by this project, not by Microsoft. Win32 types and calling
conventions follow the Windows SDK. Native controls retain Win32 messages,
notifications, keyboard navigation and accessibility behavior. The modern control
appearance is supplied by the operating system's theme; this library is not WinUI
3 or a replacement for the Win32 control implementations.

## Build and use

In a configured ReliefWin build directory, run:

```sh
CCACHE_DISABLE=1 ninja reliefui_sdk
```

The result is `dll/win32/reliefui/ReliefUI-SDK-<architecture>.zip`. It contains
`include/reliefui.h`, optional `include/reliefui.hpp`, COFF import libraries in
`lib/`, the DLL and example executable in `bin/`, and `examples/demo.c`. The `.a`
and `.lib` files contain the same import archive, with names for GNU-style and
Microsoft-style linkers. Match the SDK architecture to the application, including
i386 for 32-bit applications running under WoW64.

For MinGW-w64, from the unpacked SDK directory:

```sh
x86_64-w64-mingw32-windres -Iexamples examples/demo.rc -o demo.res.o
x86_64-w64-mingw32-gcc -std=c11 -municode -mwindows -DUNICODE -D_UNICODE \
  -Iinclude examples/demo.c demo.res.o -Llib -lreliefui -luser32 -lgdi32 -lcomctl32 -o demo.exe
```

For a current Visual Studio developer command prompt, using its Windows SDK:

```bat
rc /I examples /fo demo.res examples\demo.rc
cl /std:c11 /utf-8 /DUNICODE /D_UNICODE /Iinclude examples\demo.c demo.res /link /SUBSYSTEM:WINDOWS /LIBPATH:lib reliefui.lib user32.lib gdi32.lib comctl32.lib
```

Embed the example's manifest (or equivalent Common Controls v6 and per-monitor
DPI declarations) in your application to enable themed controls and DPI scaling.

On ReliefWin the DLL is installed into System32, and also SysWOW64 on 64-bit
systems. The SDK's `bin` directory can be used to try its matching build. Link an
application against the import library or resolve the named `Rui*` exports with
`LoadLibraryW`/`GetProcAddress`. No C++ symbols are exported.

## ABI and lifetime contract

- `RUI_ABI_VERSION` is 1.0. Initialize with `RuiInitialize(RUI_ABI_VERSION)` and
  balance successful calls with `RuiUninitialize`. Unsupported versions fail
  with `HRESULT_FROM_WIN32(ERROR_REVISION_MISMATCH)`.
- All structures use Windows SDK scalar/handle types and 8-byte maximum packing.
  Zero-initialize options, then set `Size = sizeof(options)`. Unknown sizes,
  flags and enum values fail; a new structure shape will use a new ABI version.
  Existing exported names and their 1.0 signatures remain fixed.
- `RUI_HANDLE` is opaque and owned by its creating UI thread. Use
  `RuiDestroyObject` once; stale handles fail with `ERROR_INVALID_HANDLE`.
  Cross-thread handle operations fail with `RPC_E_WRONG_THREAD`. Thread shutdown
  does not implicitly free objects. Object methods protect against destruction
  during synchronous calls and callbacks, returning `ERROR_BUSY`.
- A frame owns its window. Destroying the frame closes its window and native
  child controls. A closed HWND does not destroy the frame object; explicitly
  release the handle. Navigation and tab handles also need explicit release,
  even when their parent HWND was destroyed first.
- Themes and frames keep their font handles. Fonts returned in theme state or
  by `RuiGetFrameFont` are borrowed until the next theme/DPI/font update or object
  destruction. Native controls and tab bands copy supplied theme fonts, so the
  original theme/font can then be destroyed. Explicitly reapply a theme after a
  theme or DPI change; controls do not subscribe to a theme object.
- `RuiCreateControl` returns a normal child HWND; use `DestroyWindow` to release
  it. The parent must belong to the caller's thread. Styles are normal Win32
  styles. Toggle/checkbox defaults use `BS_AUTOCHECKBOX`; explicit button types,
  including `BS_CHECKBOX` and `BS_OWNERDRAW`, are preserved.
- Frame callbacks and their context must remain valid until frame destruction.
  A Message callback calls `RuiProcessFrameMessage` for normal library handling,
  or `RuiDefaultFrameProc` to bypass it. Without a Message callback, normal
  library handling is automatic. Metric callbacks return DPI-scaled pixel values
  and must not recursively query frame geometry.
- Paint callbacks receive a borrowed canvas that expires when the callback
  returns. Do not destroy or retain it. An owned canvas presents its buffer on
  destruction. Its bounds specify the target rectangle; drawing coordinates
  and its borrowed HDC start at `(0, 0)` inside that rectangle. Flush before
  mixing GDI+ drawing and direct GDI operations. Do not release the canvas HDC.
- Icon names match the bundled Fluent asset stem without `ic_fluent_` or `.svg`,
  e.g. `settings_20_regular`. Caller-owned HICON results use `DestroyIcon`.
  Missing icons return `ERROR_NOT_FOUND`. Bundled assets are unmodified.
- Tab bands accept up to 32 copied titles shorter than `MAX_PATH`, with active
  index `-1` or an index inside the supplied array. Array/string arguments to
  synchronous calls need only remain valid through that call. A NULL tab font
  selects a copy of the system default GUI font.
- Balance initialization and destroy all ReliefUI handles and themed controls
  before unloading the DLL. Calling `FreeLibrary` with live windows or callbacks
  is unsupported. No API should be called from `DllMain`.
- `HRESULT` APIs return `S_OK` for success; `S_FALSE` reports a documented no-op
  or unhandled notification. In particular, native DWM caption buttons do not
  have custom painting or button rectangles; `RuiDrawCaption` and
  `RuiGetCaptionButton` return `S_FALSE`.
  Handle output parameters are cleared on failure. Use `SUCCEEDED`/`FAILED`.

`reliefui.hpp` is an optional C++11 convenience layer. Its owning types cannot be
copied. The C API remains the supported ABI and exposes explicit error results.

## Interaction components

The additional exports preserve all existing 1.0 structures and signatures.
Applications can use `GetProcAddress` to detect optional newer exports when
supporting an earlier ReliefUI runtime. All interaction calls execute on the
owner or parent window's UI thread. Calling from another thread returns
`RPC_E_WRONG_THREAD`; marshal such requests through the application's message
loop. Text arguments are literal UTF-16 strings, not resource identifiers.

### Dialogs

`RuiShowDialog` synchronously shows a Fluent content dialog with a rounded
surface, theme-aware text, an accent primary action and a horizontal action
area. Supply an optional owner, title, heading, body, expandable details and
verification checkbox. The title is the accessible window name; the heading
appears in the content instead of a separate classic caption bar. The owner is
disabled while the dialog is open and remains visible behind it.
`CommonButtons` accepts documented `TDCBF_*` flags; `Buttons` adds up to 32
custom buttons with unique positive IDs. Custom IDs must not duplicate enabled
common buttons. `DefaultButton` is zero or one of those IDs. An empty button list
uses the native OK button. `RUI_DIALOG_ALLOW_CANCEL` enables Escape/close,
`RUI_DIALOG_COMMAND_LINKS` presents custom buttons as command links, and
`RUI_DIALOG_SHOW_ICON` selects a bundled Fluent icon by severity.

The result contains the selected ID and final verification state. Cancellation
returns `S_OK` with `IDCANCEL`; failure clears both result fields. The callback
receives `TDN_DIALOG_CONSTRUCTED`, `TDN_CREATED`, `TDN_BUTTON_CLICKED`,
`TDN_VERIFICATION_CLICKED`, `TDN_EXPANDO_BUTTON_CLICKED` and `TDN_DESTROYED`.
Returning `S_FALSE` for `TDN_BUTTON_CLICKED` keeps the dialog open. Use
`TDM_CLICK_BUTTON`, `TDM_ENABLE_BUTTON`, `TDM_CLICK_VERIFICATION`,
`TDM_SET_ELEMENT_TEXT` or `TDM_UPDATE_ELEMENT_TEXT` for the corresponding
operations. Text updates support the main instruction, content and expanded
information. Native button messages, Tab navigation, Enter and Escape remain
available. These are the task-dialog messages supported by ReliefUI's dialog;
it does not expose radio buttons, progress bars or page navigation.

`RUI_DIALOG_*_CONTROL` identifies the native heading/body/details/verification
and expander HWNDs. Custom buttons retain their supplied IDs. Long content and
large button lists scroll within the monitor work area; focusing an off-screen
control scrolls it into view. The dialog follows system light/dark and high
contrast settings, and scales fonts, spacing and controls with DPI. Its
implementation is independent of `TaskDialogIndirect` and Common Controls v6.
Options, strings and callback context must remain valid until the call returns.

### Popup menus

`RuiShowPopupMenu` synchronously displays up to 64 items at screen coordinates.
It supports separators, disabled/checked/radio items, a default item, right
alignment, right-to-left layout and an excluded screen rectangle. Action IDs
are unique and in `1..INT_MAX`. A separator has ID zero, NULL text and only
`RUI_MENU_SEPARATOR` in its flags. Owner `WM_INITMENUPOPUP`/menu notifications
remain available for native integration. The returned command handles the
selection; do not dispatch it a second time as an owner `WM_COMMAND`.

A selected command returns `S_OK`. When native tracking returns no selection,
the wrapper returns `S_FALSE` and clears the command. Native tracking does not
provide a reliable distinction between cancellation and a tracking error with
`TPM_RETURNCMD`. Construction/validation failures return an error HRESULT.

### In-app notifications

`RuiCreateNotification` creates a visible child HWND inside the supplied parent
and pixel bounds. A title and body are required; an empty body is allowed. The
four severities are information, success, warning and error. Optional action
text enables an action button. Dismiss text defaults to a localized caption
in English, Simplified Chinese or Japanese. The HWND exposes native static and
button children through the `RUI_NOTIFICATION_*` control IDs for accessibility
and automation. Those children belong to the component; applications should
not remove or replace them.

`RuiUpdateNotification` copies the text, fonts and appearance and reopens a
dismissed notification. The source theme may then be destroyed. Explicitly
update after theme or DPI changes, and resize with normal HWND APIs. Invalid
input or preparation failure leaves the existing notification unchanged. A
failure while applying content closes the incomplete notification. Reentrant
update/dismiss during application returns `ERROR_BUSY`.

`RuiDismissNotification` hides the card and stops its timer without destroying
the HWND. A repeated dismiss returns `S_FALSE`. Timeout zero keeps the card
visible until dismissed; nonzero values use milliseconds in
`USER_TIMER_MINIMUM..USER_TIMER_MAXIMUM`. While the mouse is over the card or
keyboard focus is inside it, each timer expiry renews the countdown. When that
interaction ends, the card expires on the next unrenewed deadline. Timers are
message-loop driven and do not guarantee an exact delivery time.

The callback distinguishes action, user/API dismissal, timeout and destruction.
An action does not implicitly dismiss the card. Callbacks can dismiss, update
or destroy the HWND; their context must remain valid through the final
`RUI_NOTIFICATION_DESTROYED` event. `DestroyWindow` or parent destruction
releases the copied fonts, icon, brush and timer. This is an application child
component, not a persistent notification service or system tray balloon.

```c
RUI_NOTIFICATION_OPTIONS notice = { sizeof(notice) };
HWND card;
notice.Parent = window;
notice.Bounds = (RECT){ 24, 80, 460, 240 };
notice.Content.Size = sizeof(notice.Content);
notice.Content.Severity = RUI_SEVERITY_SUCCESS;
notice.Content.Title = L"Saved";
notice.Content.Text = L"Your changes are ready.";
notice.Content.ActionText = L"Open";
notice.Content.TimeoutMilliseconds = 8000;
HRESULT result = RuiCreateNotification(&notice, &card);
```

`examples/demo.c` provides a complete gallery with dialogs, menus, four
notification severities, optional timeouts and event callbacks.

## Validation and licensing

`reliefui_test` exercises the C API and actual native controls, including painting,
ownership, reentrant callbacks and failure cases. `reliefui_load_test` does not
link ReliefUI and checks named exports, window class removal and DLL reload.
`reliefui_interaction_test` exercises real dialog selection, callback veto,
menu keyboard selection, notification timers, font ownership and reentrant
window destruction.
These are opt-in build targets and are not installed with the OS. The demo is
also opt-in and is included only in the SDK package.

The new ABI and wrappers are LGPL-2.1-or-later, matching the existing shared UI
implementation. `LICENSE.txt` contains its license. Fluent UI System Icons are
covered by `ICONS-LICENSE.txt`; provenance is retained in `res/icons/SOURCE.txt`.

Win32 contract references: Microsoft Learn
[DLL calling conventions](https://learn.microsoft.com/windows/win32/dlls/dynamic-link-library-creation),
[SetWindowSubclass](https://learn.microsoft.com/windows/win32/api/commctrl/nf-commctrl-setwindowsubclass),
[WM_SETFONT](https://learn.microsoft.com/windows/win32/winmsg/wm-setfont),
[TaskDialogIndirect](https://learn.microsoft.com/windows/win32/api/commctrl/nf-commctrl-taskdialogindirect),
[Fluent dialog guidelines](https://learn.microsoft.com/windows/apps/develop/ui/controls/dialogs-and-flyouts/dialogs),
[DialogBoxIndirectParamW](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-dialogboxindirectparamw),
[EndDialog](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-enddialog),
[TrackPopupMenuEx](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-trackpopupmenuex),
[SetTimer](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-settimer),
[DestroyWindow](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-destroywindow),
[UnregisterClassW](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-unregisterclassw),
and [FreeLibrary](https://learn.microsoft.com/windows/win32/api/libloaderapi/nf-libloaderapi-freelibrary).
