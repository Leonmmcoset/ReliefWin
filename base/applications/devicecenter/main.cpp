/*
 * PROJECT:     ReliefWin Device Center
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Device inventory, offline driver installation and backup user interface
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "devicecenter.h"
#include "resource.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <dbt.h>
#include <cfg.h>
#include <setupapi.h>
#include <algorithm>

using namespace DeviceCenter;

namespace
{

HINSTANCE Instance;
enum { Header = 100, Summary, SearchLabel, Search, Filter, Tabs, List, Details, Status,
       Refresh, ScanHardware, InstallDriver, BackupDriver, RestoreDriver, ExportDriver, Recovery };
enum class Work { Scan, Rescan, Preview, Install, Backup, Restore, Export };

std::wstring Text(UINT id)
{
    WCHAR value[2048];
    int count = LoadStringW(Instance, id, value, _countof(value));
    return std::wstring(value, count);
}

std::wstring Value(const std::wstring &value)
{
    return value.empty() ? Text(IDS_UNKNOWN) : value;
}

std::wstring Number(ULONG value)
{
    WCHAR text[32];
    swprintf(text, _countof(text), L"%lu", value);
    return text;
}

std::wstring ErrorText(DWORD code)
{
    if (code == ERROR_NO_COMPAT_DRIVERS) return Text(IDS_NO_MATCH);
    if (code == ERROR_RETRY) return Text(IDS_CHANGED);
    if (code == ERROR_ACCESS_DISABLED_BY_POLICY) return Text(IDS_PROTECTED_ERROR);
    WCHAR *buffer = NULL;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   NULL, code, 0, (LPWSTR)&buffer, 0, NULL);
    std::wstring text = buffer ? buffer : Text(IDS_FAILED);
    if (buffer) LocalFree(buffer);
    return text + L" (" + Number(code) + L")";
}

std::wstring DeviceState(const Device &device)
{
    if (!device.Present) return Text(IDS_DISCONNECTED);
    if (!device.StatusKnown) return Text(IDS_STATE_UNKNOWN);
    if (NeedsDriver(device)) return Text(IDS_MISSING) + L" (" + Number(device.Problem) + L")";
    if (device.Status & DN_HAS_PROBLEM) return Text(IDS_PROBLEM) + L" (" + Number(device.Problem) + L")";
    if (device.Status & DN_STARTED) return Text(IDS_WORKING);
    return Text(IDS_PRESENT);
}

UINT ActionText(Action action)
{
    return action == Action::Backup ? IDS_BACKUP : action == Action::Restore ? IDS_RESTORE : IDS_INSTALL;
}

UINT RecordState(State state)
{
    switch (state)
    {
        case State::Succeeded: return IDS_SUCCEEDED;
        case State::Failed: return IDS_FAILED;
        case State::RestartRequired: return IDS_RESTART;
        default: return IDS_INTERRUPTED;
    }
}

std::wstring TimeText(const FILETIME &time)
{
    FILETIME local;
    SYSTEMTIME value;
    WCHAR date[80], clock[80];
    if (!FileTimeToLocalFileTime(&time, &local) || !FileTimeToSystemTime(&local, &value) ||
        !GetDateFormatW(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &value, NULL, date, _countof(date)) ||
        !GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &value, NULL, clock, _countof(clock))) return Text(IDS_UNKNOWN);
    return std::wstring(date) + L" " + clock;
}

struct Job
{
    Work Operation = Work::Scan;
    Device Selected;
    Candidate Driver;
    Record Backup;
    std::wstring Path;
    std::vector<Device> Devices;
    std::vector<Record> Records;
    unsigned Unreadable = 0;
    DWORD Error = ERROR_SUCCESS, HistoryError = ERROR_SUCCESS;
    Result Change;
};

DWORD WINAPI Worker(void *parameter)
{
    Job &job = *(Job *)parameter;
    HRESULT initialized = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    switch (job.Operation)
    {
        case Work::Scan:
        case Work::Rescan:
            if (job.Operation == Work::Rescan) job.Error = Rescan();
            if (!job.Error) job.Error = Enumerate(job.Devices);
            job.HistoryError = LoadRecords(RepositoryPath(), job.Records, job.Unreadable);
            break;
        case Work::Preview: job.Error = Preview(job.Selected, job.Path, job.Driver); break;
        case Work::Install: job.Change = Install(job.Selected, job.Driver); job.Error = job.Change.Error; break;
        case Work::Backup: job.Change = BackUp(job.Selected); job.Error = job.Change.Error; break;
        case Work::Restore: job.Change = Restore(job.Selected, job.Backup); job.Error = job.Change.Error; break;
        case Work::Export: job.Error = Export(job.Backup, job.Path, job.Path); break;
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return 0;
}

class Window
{
public:
    HWND Handle = NULL;
    int Scale(int value) const { return MulDiv(value, Dpi, 96); }

    LRESULT Message(UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLOREDIT:
                SetTextColor((HDC)wParam, GetSysColor(COLOR_WINDOWTEXT));
                SetBkColor((HDC)wParam, GetSysColor(COLOR_WINDOW));
                return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
            case WM_CREATE: Create(); return 0;
            case WM_SIZE: Layout(); return 0;
            case WM_GETMINMAXINFO:
                ((MINMAXINFO *)lParam)->ptMinTrackSize = { Scale(880), Scale(680) }; return 0;
            case WM_DPICHANGED:
            {
                Dpi = HIWORD(wParam);
                Fonts();
                RECT *rect = (RECT *)lParam;
                SetWindowPos(Handle, NULL, rect->left, rect->top, rect->right - rect->left,
                             rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            case WM_COMMAND:
                if (LOWORD(wParam) == Search && HIWORD(wParam) == EN_CHANGE) Populate();
                else if (LOWORD(wParam) == Filter && HIWORD(wParam) == CBN_SELCHANGE) Populate();
                else if (HIWORD(wParam) == BN_CLICKED) Command(LOWORD(wParam));
                return 0;
            case WM_NOTIFY:
            {
                NMHDR *header = (NMHDR *)lParam;
                if (header->idFrom == Tabs && header->code == TCN_SELCHANGE) Populate();
                if (header->idFrom == List && header->code == LVN_ITEMCHANGED && !Populating) SelectionChanged();
                return 0;
            }
            case WM_TIMER:
                if (wParam == 1) Complete();
                else if (wParam == 2)
                {
                    KillTimer(Handle, 2);
                    if (Running || Delivering) RefreshPending = true;
                    else Start(new Job());
                }
                return 0;
            case WM_DEVICECHANGE:
                if (wParam == DBT_DEVNODES_CHANGED) SetTimer(Handle, 2, 500, NULL);
                return TRUE;
            case WM_CLOSE:
                if (Running || Delivering)
                {
                    Closing = true;
                    SetWindowTextW(Control(Status), Text(IDS_FINISHING).c_str());
                }
                else DestroyWindow(Handle);
                return 0;
            case WM_DESTROY:
                KillTimer(Handle, 1);
                KillTimer(Handle, 2);
                if (NormalFont) DeleteObject(NormalFont);
                if (TitleFont) DeleteObject(TitleFont);
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(Handle, message, wParam, lParam);
    }

private:
    HFONT NormalFont = NULL, TitleFont = NULL;
    int Dpi = 96;
    bool Populating = false, Closing = false, RefreshPending = false, Delivering = false;
    HANDLE Running = NULL;
    Job *Active = NULL;
    std::vector<Device> Devices;
    std::vector<Record> Records;
    std::wstring SelectedId;

    HWND Control(int id) const { return GetDlgItem(Handle, id); }

    HWND Add(int id, LPCWSTR klass, const std::wstring &text, DWORD style)
    {
        return CreateWindowExW(0, klass, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                               Handle, (HMENU)(INT_PTR)id, Instance, NULL);
    }

    void Fonts()
    {
        HFONT oldNormal = NormalFont, oldTitle = TitleFont;
        NONCLIENTMETRICSW metrics = { sizeof(metrics) };
        SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
        metrics.lfMessageFont.lfHeight = -Scale(14);
        NormalFont = CreateFontIndirectW(&metrics.lfMessageFont);
        metrics.lfMessageFont.lfHeight = -Scale(26);
        metrics.lfMessageFont.lfWeight = FW_SEMIBOLD;
        TitleFont = CreateFontIndirectW(&metrics.lfMessageFont);
        for (HWND child = GetWindow(Handle, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            SendMessageW(child, WM_SETFONT, (WPARAM)(GetDlgCtrlID(child) == Header ? TitleFont : NormalFont), TRUE);
        if (oldNormal) DeleteObject(oldNormal);
        if (oldTitle) DeleteObject(oldTitle);
    }

    void Create()
    {
        HDC dc = GetDC(Handle);
        Dpi = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(Handle, dc);
        Add(Header, L"STATIC", Text(IDS_TITLE), SS_LEFT);
        Add(Summary, L"STATIC", Text(IDS_LOADING), SS_LEFT);
        Add(Refresh, L"BUTTON", Text(IDS_REFRESH), WS_TABSTOP);
        Add(ScanHardware, L"BUTTON", Text(IDS_SCAN), WS_TABSTOP);
        Add(Recovery, L"BUTTON", Text(IDS_RECOVERY), WS_TABSTOP);
        Add(SearchLabel, L"STATIC", Text(IDS_SEARCH), SS_LEFT);
        HWND search = Add(Search, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP);
        SendMessageW(search, EM_SETLIMITTEXT, 1024, 0);
        Add(Filter, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP);
        for (UINT id : { IDS_CONNECTED, IDS_PROBLEMS, IDS_MISSING, IDS_ALL })
            SendMessageW(Control(Filter), CB_ADDSTRING, 0, (LPARAM)Text(id).c_str());
        SendMessageW(Control(Filter), CB_SETCURSEL, 0, 0);
        Add(Tabs, WC_TABCONTROLW, L"", WS_TABSTOP);
        for (UINT id : { IDS_DEVICES, IDS_HISTORY })
        {
            std::wstring label = Text(id);
            TCITEMW item = { TCIF_TEXT };
            item.pszText = &label[0];
            TabCtrl_InsertItem(Control(Tabs), id == IDS_DEVICES ? 0 : 1, &item);
        }
        Add(List, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP);
        ListView_SetExtendedListViewStyle(Control(List), LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        SetWindowTheme(Control(List), L"Explorer", NULL);
        Add(Details, L"EDIT", Text(IDS_SELECT), ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP);
        SendMessageW(Control(Details), EM_SETLIMITTEXT, 65535, 0);
        Add(InstallDriver, L"BUTTON", Text(IDS_INSTALL), WS_TABSTOP);
        Add(BackupDriver, L"BUTTON", Text(IDS_BACKUP), WS_TABSTOP);
        Add(RestoreDriver, L"BUTTON", Text(IDS_RESTORE), WS_TABSTOP);
        Add(ExportDriver, L"BUTTON", Text(IDS_EXPORT), WS_TABSTOP);
        Add(Status, L"STATIC", Text(IDS_LOADING), SS_LEFT);
        Fonts();
        Layout();
        Start(new Job());
    }

    void Move(int id, int x, int y, int width, int height)
    {
        MoveWindow(Control(id), Scale(x), Scale(y), Scale(std::max(1, width)), Scale(std::max(1, height)), TRUE);
    }

    void Layout()
    {
        RECT client;
        GetClientRect(Handle, &client);
        int width = MulDiv(client.right, 96, Dpi), height = MulDiv(client.bottom, 96, Dpi);
        Move(Header, 24, 20, width - 48, 38);
        Move(Summary, 24, 62, width - 48, 28);
        Move(Refresh, 24, 102, 110, 32);
        Move(ScanHardware, 146, 102, 160, 32);
        Move(Recovery, width - 184, 102, 160, 32);
        Move(SearchLabel, 24, 155, 75, 24);
        Move(Search, 104, 150, width - 382, 30);
        Move(Filter, width - 258, 150, 234, 200);
        Move(Tabs, 24, 195, width - 48, 30);
        Move(List, 24, 230, width - 48, height - 455);
        Move(Details, 24, height - 212, width - 48, 112);
        Move(InstallDriver, 24, height - 84, 176, 34);
        Move(BackupDriver, 212, height - 84, 176, 34);
        Move(RestoreDriver, 400, height - 84, 176, 34);
        Move(ExportDriver, 588, height - 84, 176, 34);
        Move(Status, 24, height - 38, width - 48, 28);
        InvalidateRect(Handle, NULL, TRUE);
    }

    void Column(int index, UINT text, int width)
    {
        std::wstring label = Text(text);
        LVCOLUMNW column = { LVCF_TEXT | LVCF_WIDTH };
        column.pszText = &label[0];
        column.cx = Scale(width);
        ListView_InsertColumn(Control(List), index, &column);
    }

    void Cell(int row, int column, const std::wstring &text)
    {
        LVITEMW item = {};
        item.iSubItem = column;
        item.pszText = const_cast<LPWSTR>(text.c_str());
        SendMessageW(Control(List), LVM_SETITEMTEXTW, row, (LPARAM)&item);
    }

    int Row(size_t data, const std::wstring &name)
    {
        LVITEMW item = { LVIF_TEXT | LVIF_PARAM };
        item.iItem = ListView_GetItemCount(Control(List));
        item.pszText = const_cast<LPWSTR>(name.c_str());
        item.lParam = (LPARAM)data;
        return ListView_InsertItem(Control(List), &item);
    }

    int Selection() const
    {
        int index = ListView_GetNextItem(Control(List), -1, LVNI_SELECTED);
        LVITEMW item = { LVIF_PARAM };
        item.iItem = index;
        return index >= 0 && ListView_GetItem(Control(List), &item) ? (int)item.lParam : -1;
    }

    bool History() const { return TabCtrl_GetCurSel(Control(Tabs)) == 1; }

    const Device *SelectedDevice() const
    {
        int index = Selection();
        if (index < 0) return NULL;
        if (!History()) return (size_t)index < Devices.size() ? &Devices[index] : NULL;
        if ((size_t)index >= Records.size()) return NULL;
        for (const Device &device : Devices)
            if (!_wcsicmp(device.Id.c_str(), Records[index].DeviceId.c_str())) return &device;
        return NULL;
    }

    const Record *SelectedBackup() const
    {
        if (History())
        {
            int index = Selection();
            return index >= 0 && (size_t)index < Records.size() && Records[index].BackupReady ? &Records[index] : NULL;
        }
        const Device *device = SelectedDevice();
        if (device)
            for (const Record &record : Records)
                if (record.BackupReady && !_wcsicmp(device->Id.c_str(), record.DeviceId.c_str())) return &record;
        return NULL;
    }

    void Populate()
    {
        if (!Control(List)) return;
        Populating = true;
        SendMessageW(Control(List), WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(Control(List));
        while (ListView_DeleteColumn(Control(List), 0)) {}
        WCHAR query[1025];
        GetWindowTextW(Control(Search), query, _countof(query));
        if (History())
        {
            Column(0, IDS_TIME, 155); Column(1, IDS_DEVICE, 250); Column(2, IDS_ACTION, 140);
            Column(3, IDS_VERSION, 180); Column(4, IDS_RESULT, 180);
            for (size_t i = 0; i < Records.size(); ++i)
            {
                const Record &record = Records[i];
                if (*query && !StrStrIW(record.Name.c_str(), query) && !StrStrIW(record.DeviceId.c_str(), query)) continue;
                int row = Row(i, TimeText(record.Time));
                Cell(row, 1, record.Name); Cell(row, 2, Text(ActionText(record.Operation)));
                Cell(row, 3, Value(record.BeforeVersion) + L" → " + Value(record.AfterVersion));
                Cell(row, 4, Text(RecordState(record.Status)));
            }
        }
        else
        {
            Column(0, IDS_DEVICE, 290); Column(1, IDS_STATUS, 190); Column(2, IDS_CLASS, 140);
            Column(3, IDS_PROVIDER, 180); Column(4, IDS_VERSION, 135);
            int filter = (int)SendMessageW(Control(Filter), CB_GETCURSEL, 0, 0);
            for (size_t i = 0; i < Devices.size(); ++i)
            {
                const Device &device = Devices[i];
                if (filter < 3 && !device.Present) continue;
                if (filter == 1 && !(device.StatusKnown && (device.Status & DN_HAS_PROBLEM))) continue;
                if (filter == 2 && !NeedsDriver(device)) continue;
                bool match = !*query || StrStrIW(device.Name.c_str(), query) || StrStrIW(device.Id.c_str(), query) ||
                             StrStrIW(device.Class.c_str(), query) || StrStrIW(device.Provider.c_str(), query);
                for (const std::wstring &id : device.HardwareIds) match = match || StrStrIW(id.c_str(), query);
                if (!match) continue;
                int row = Row(i, device.Name);
                Cell(row, 1, DeviceState(device)); Cell(row, 2, Value(device.Class));
                Cell(row, 3, Value(device.Provider)); Cell(row, 4, Value(device.Version));
                if (device.Id == SelectedId) ListView_SetItemState(Control(List), row, LVIS_SELECTED, LVIS_SELECTED);
            }
        }
        Populating = false;
        SendMessageW(Control(List), WM_SETREDRAW, TRUE, 0);
        InvalidateRect(Control(List), NULL, TRUE);
        EnableWindow(Control(Filter), !History() && !Running);
        SelectionChanged();
    }

    void SelectionChanged()
    {
        const Device *device = SelectedDevice();
        std::wstring detail = Text(IDS_SELECT);
        if (device)
        {
            SelectedId = device->Id;
            detail = Text(IDS_INSTANCE) + L": " + device->Id + L"\r\n" + Text(IDS_STATUS) + L": " + DeviceState(*device) +
                     L"   " + Text(IDS_INF) + L": " + Value(device->Inf) + L"   " + Text(IDS_DATE) + L": " + Value(device->Date) +
                     L"\r\n" + Text(IDS_HARDWARE_IDS) + L": ";
            for (const std::wstring &id : device->HardwareIds) detail += id + L"\r\n";
            if (device->Protected || device->PolicyError) detail += Text(IDS_PROTECTED_ERROR) + L"\r\n";
        }
        if (History())
        {
            int index = Selection();
            if (index >= 0 && (size_t)index < Records.size())
            {
                const Record &record = Records[index];
                detail = record.Name + L"\r\n" + record.DeviceId + L"\r\n" +
                         Text(RecordState(record.Status)) + (record.Error ? L": " + ErrorText(record.Error) : L"");
                if (record.BackupReady) detail += L"\r\n" + RepositoryPath() + L"\\" + record.Id + L"\\" + record.BackupInf;
            }
        }
        SetWindowTextW(Control(Details), detail.c_str());
        bool idle = !Running && !Delivering && !Closing;
        bool change = idle && IsAdministrator() && device && device->Present && !device->Protected && !device->PolicyError;
        EnableWindow(Control(InstallDriver), change);
        EnableWindow(Control(BackupDriver), idle && IsAdministrator() && device && device->Present && !device->Inf.empty());
        EnableWindow(Control(RestoreDriver), change && SelectedBackup());
        EnableWindow(Control(ExportDriver), idle && SelectedBackup());
    }

    void Start(Job *job)
    {
        if (Running || Closing) { delete job; return; }
        if (!SetTimer(Handle, 1, 100, NULL))
        {
            DWORD error = GetLastError();
            delete job;
            ShowError(error ? error : ERROR_NOT_ENOUGH_MEMORY);
            return;
        }
        Active = job;
        Running = CreateThread(NULL, 0, Worker, job, 0, NULL);
        if (!Running)
        {
            DWORD error = GetLastError();
            KillTimer(Handle, 1);
            delete Active; Active = NULL;
            ShowError(error);
            return;
        }
        SetWindowTextW(Control(Status), Text(IDS_WORKING_JOB).c_str());
        for (int id : { Refresh, ScanHardware, InstallDriver, BackupDriver, RestoreDriver, ExportDriver, Recovery, Filter, Tabs })
            EnableWindow(Control(id), FALSE);
    }

    void ShowError(DWORD error)
    {
        std::wstring text = ErrorText(error);
        SetWindowTextW(Control(Status), text.c_str());
        MessageBoxW(Handle, text.c_str(), Text(IDS_TITLE).c_str(), MB_OK | MB_ICONERROR);
    }

    bool Confirm(const std::wstring &text)
    {
        return MessageBoxW(Handle, text.c_str(), Text(IDS_TITLE).c_str(),
                            MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
    }

    void Complete()
    {
        if (!Running || WaitForSingleObject(Running, 0) != WAIT_OBJECT_0) return;
        KillTimer(Handle, 1);
        CloseHandle(Running); Running = NULL;
        Job *job = Active; Active = NULL;
        if (Closing)
        {
            delete job;
            DestroyWindow(Handle);
            return;
        }
        Delivering = true;
        for (int id : { Refresh, ScanHardware, Recovery, Tabs }) EnableWindow(Control(id), TRUE);
        if (job->Operation == Work::Scan || job->Operation == Work::Rescan)
        {
            if (!job->Error) Devices.swap(job->Devices);
            Records.swap(job->Records);
            unsigned present = 0, problems = 0, missing = 0;
            for (const Device &device : Devices)
            {
                if (device.Present) ++present;
                if (device.Present && device.StatusKnown && (device.Status & DN_HAS_PROBLEM)) ++problems;
                if (NeedsDriver(device)) ++missing;
            }
            WCHAR summary[256];
            swprintf(summary, _countof(summary), Text(IDS_SUMMARY).c_str(), present, problems, missing);
            SetWindowTextW(Control(Summary), summary);
            std::wstring status = IsAdministrator() ? Text(IDS_READY) : Text(IDS_READ_ONLY);
            if (job->HistoryError) status = ErrorText(job->HistoryError);
            else if (job->Unreadable) status = Text(IDS_BAD_RECORDS) + L" " + Number(job->Unreadable);
            SetWindowTextW(Control(Status), status.c_str());
            Populate();
            if (job->Error) ShowError(job->Error);
        }
        else if (job->Error) ShowError(job->Error);
        else if (job->Operation == Work::Preview)
        {
            std::wstring message = Text(IDS_CONFIRM_INSTALL) + L"\r\n\r\n" + job->Selected.Name + L"\r\n" +
                Text(IDS_PROVIDER) + L": " + Value(job->Driver.Provider) + L"\r\n" +
                Text(IDS_VERSION) + L": " + Value(job->Selected.Version) + L" → " + job->Driver.Version +
                L"\r\n" + Text(IDS_INF) + L": " + job->Driver.Path;
            if (Confirm(message))
            {
                Delivering = false;
                if (Closing) { delete job; DestroyWindow(Handle); return; }
                job->Operation = Work::Install;
                Start(job);
                return;
            }
            SetWindowTextW(Control(Status), Text(IDS_READY).c_str());
        }
        else if (job->Operation == Work::Export)
        {
            std::wstring message = Text(IDS_EXPORTED) + L"\r\n" + job->Path;
            SetWindowTextW(Control(Status), Text(IDS_EXPORTED).c_str());
            MessageBoxW(Handle, message.c_str(), Text(IDS_TITLE).c_str(), MB_OK | MB_ICONINFORMATION);
        }
        else
        {
            std::wstring message = Text(job->Change.Entry.Reboot ? IDS_RESTART : IDS_SUCCEEDED);
            if (job->Change.JournalError) message += L"\r\n" + Text(IDS_JOURNAL_FAILED) + L" " + ErrorText(job->Change.JournalError);
            if (job->Operation == Work::Backup) message += L"\r\n" + RepositoryPath();
            MessageBoxW(Handle, message.c_str(), Text(IDS_TITLE).c_str(), MB_OK | MB_ICONINFORMATION);
        }
        bool refresh = job->Operation != Work::Scan && job->Operation != Work::Rescan && job->Operation != Work::Preview;
        delete job;
        Delivering = false;
        if (Closing) { DestroyWindow(Handle); return; }
        SelectionChanged();
        EnableWindow(Control(Filter), !History());
        if (refresh || RefreshPending)
        {
            RefreshPending = false;
            Start(new Job());
        }
    }

    void Command(int id)
    {
        if (Running || Closing || Delivering) return;
        if (id == Refresh || id == ScanHardware)
        {
            Job *job = new Job();
            job->Operation = id == Refresh ? Work::Scan : Work::Rescan;
            Start(job); return;
        }
        if (id == Recovery)
        {
            WCHAR system[MAX_PATH];
            if (GetSystemDirectoryW(system, _countof(system)))
            {
                std::wstring path = std::wstring(system) + L"\\recoverycenter.exe";
                HINSTANCE opened = ShellExecuteW(Handle, L"open", path.c_str(), L"/drivers", NULL, SW_SHOWNORMAL);
                if ((INT_PTR)opened <= 32) ShowError((DWORD)(INT_PTR)opened);
            }
            return;
        }
        const Device *device = SelectedDevice();
        const Record *backup = SelectedBackup();
        Job *job = new Job();
        if (device) job->Selected = *device;
        if (backup) job->Backup = *backup;
        if (id == InstallDriver && device)
        {
            WCHAR path[MAX_PATH] = L"";
            OPENFILENAMEW open = { sizeof(open) };
            open.hwndOwner = Handle;
            open.lpstrFilter = L"Driver INF (*.inf)\0*.inf\0\0";
            open.lpstrFile = path;
            open.nMaxFile = _countof(path);
            std::wstring title = Text(IDS_PICK_INF);
            open.lpstrTitle = title.c_str();
            open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&open)) { job->Operation = Work::Preview; job->Path = path; Start(job); return; }
        }
        else if (id == BackupDriver && device)
        {
            job->Operation = Work::Backup;
            Start(job); return;
        }
        else if (id == RestoreDriver && device && backup)
        {
            if (Confirm(Text(IDS_CONFIRM_RESTORE) + L"\r\n\r\n" + device->Name + L"\r\n" +
                        Value(device->Version) + L" → " + Value(backup->BeforeVersion)))
            { job->Operation = Work::Restore; Start(job); return; }
        }
        else if (id == ExportDriver && backup)
        {
            std::wstring title = Text(IDS_EXPORT_FOLDER);
            BROWSEINFOW browse = {};
            browse.hwndOwner = Handle; browse.lpszTitle = title.c_str();
            browse.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            PIDLIST_ABSOLUTE folder = SHBrowseForFolderW(&browse);
            if (folder)
            {
                WCHAR path[MAX_PATH];
                BOOL valid = SHGetPathFromIDListW(folder, path);
                CoTaskMemFree(folder);
                if (valid) { job->Operation = Work::Export; job->Path = path; Start(job); return; }
            }
        }
        delete job;
    }
};

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    Window *window = (Window *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (message == WM_NCCREATE)
    {
        window = (Window *)((CREATESTRUCTW *)lParam)->lpCreateParams;
        window->Handle = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)window);
    }
    return window ? window->Message(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show)
{
    Instance = instance;
    HRESULT initialized = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES };
    InitCommonControlsEx(&controls);
    WNDCLASSW klass = {};
    klass.lpfnWndProc = WindowProc;
    klass.hInstance = instance;
    klass.hCursor = LoadCursorW(NULL, IDC_ARROW);
    klass.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    klass.lpszClassName = L"ReliefWinDeviceCenter";
    if (!RegisterClassW(&klass)) return 1;
    Window window;
    HWND hwnd = CreateWindowExW(0, klass.lpszClassName, Text(IDS_TITLE).c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1080, 790, NULL, NULL, instance, &window);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);
    MSG message;
    int status;
    while ((status = GetMessageW(&message, NULL, 0, 0)) > 0)
    {
        if (!IsDialogMessageW(hwnd, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return status < 0 ? 1 : (int)message.wParam;
}
