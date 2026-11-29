/*
 * PROJECT:     ReliefWin API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Verify dynamic loading, C exports and window class cleanup
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include <reliefui.h>
#include <stdio.h>

static const char *Exports[] =
{
    "RuiGetVersion", "RuiInitialize", "RuiUninitialize", "RuiDestroyObject", "RuiCreateTheme",
    "RuiSetTheme", "RuiGetTheme", "RuiCreateCanvas", "RuiGetCanvasDC", "RuiDraw", "RuiFlushCanvas",
    "RuiMeasureText", "RuiFillRound", "RuiFillGlass", "RuiCreateIcon", "RuiGetBandPalette",
    "RuiCreateFrame", "RuiShowFrame", "RuiGetFrame", "RuiProcessFrameMessage", "RuiDefaultFrameProc",
    "RuiInvalidateFrame", "RuiGetFrameColor", "RuiGetFrameFont", "RuiUpdateFrameFonts", "RuiDrawCaption",
    "RuiGetCaptionButton", "RuiCreateNavigation", "RuiUpdateNavigation", "RuiNavigationNotify",
    "RuiGetObjectWindow", "RuiCreateTabBand", "RuiSetTabs", "RuiUpdateTabBand", "RuiCreateControl",
    "RuiApplyControlTheme", "RuiShowDialog", "RuiShowPopupMenu", "RuiCreateNotification",
    "RuiUpdateNotification", "RuiDismissNotification"
};

static unsigned Checks, Failures;

static void Check(BOOL condition, const char *name)
{
    ++Checks;
    if (!condition) ++Failures;
    printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
    fflush(stdout);
}

int wmain(void)
{
    unsigned iteration, index;
    for (iteration = 0; iteration < 2; ++iteration)
    {
        HMODULE module = LoadLibraryW(L"reliefui.dll");
        HRESULT (WINAPI *initialize)(DWORD);
        HRESULT (WINAPI *uninitialize)(void);
        HRESULT (WINAPI *create)(const RUI_FRAME_CALLBACKS *, RUI_HANDLE *);
        HRESULT (WINAPI *show)(RUI_HANDLE, const RUI_WINDOW_OPTIONS *, HWND *);
        HRESULT (WINAPI *destroy)(RUI_HANDLE);
        RUI_FRAME_CALLBACKS callbacks = { sizeof(callbacks) };
        RUI_WINDOW_OPTIONS options = { sizeof(options), L"ReliefUI.Load.Test", L"DLL lifetime", NULL, 320, 200, SW_HIDE };
        WNDCLASSEXW windowClass = { sizeof(windowClass) };
        RUI_HANDLE frame = NULL;
        HWND window = NULL;
        BOOL available = TRUE;
        Check(module != NULL, "LoadLibrary finds the public runtime");
        if (!module) break;
        for (index = 0; index < _countof(Exports); ++index)
        {
            BOOL found = GetProcAddress(module, Exports[index]) != NULL;
            Check(found, Exports[index]);
            available = available && found;
        }
        if (available)
        {
            initialize = (void *)GetProcAddress(module, "RuiInitialize");
            uninitialize = (void *)GetProcAddress(module, "RuiUninitialize");
            create = (void *)GetProcAddress(module, "RuiCreateFrame");
            show = (void *)GetProcAddress(module, "RuiShowFrame");
            destroy = (void *)GetProcAddress(module, "RuiDestroyObject");
            Check(initialize(RUI_ABI_VERSION) == S_OK, "initialize loaded DLL");
            Check(create(&callbacks, &frame) == S_OK && show(frame, &options, &window) == S_OK && IsWindow(window),
                  "create a window through GetProcAddress");
            Check(destroy(frame) == S_OK && !IsWindow(window), "destroy the window through GetProcAddress");
            Check(!GetClassInfoExW(module, options.ClassName, &windowClass), "remove DLL window procedure registration");
            Check(uninitialize() == S_OK, "uninitialize loaded DLL");
        }
        Check(FreeLibrary(module), "FreeLibrary releases the runtime");
        Check(GetModuleHandleW(L"reliefui.dll") == NULL, "runtime is fully unloaded");
    }
    printf("ReliefUI loading: %u checks, %u failures\n", Checks, Failures);
    return Failures ? 1 : 0;
}
