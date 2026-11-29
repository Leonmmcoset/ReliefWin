/*
 * PROJECT:     ReliefWin API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Driver Center persistence, package copying and isolated device operations
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "devicecenter.h"
#include <setupapi.h>
#include <cfgmgr32.h>
#include <cfg.h>
#include <wincrypt.h>
#include <mscat.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

using namespace DeviceCenter;

static unsigned Failures, Checks, Skips;
static std::wstring Root;

static void Check(bool condition, const char *name)
{
    ++Checks;
    if (!condition) ++Failures;
    printf("%s: %s (last error %lu)\n", condition ? "PASS" : "FAIL", name, GetLastError());
    fflush(stdout);
}

static void RemoveTree(const std::wstring &root)
{
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW((root + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L"..")) continue;
            std::wstring path = root + L"\\" + data.cFileName;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                if (!(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) RemoveTree(path);
                else RemoveDirectoryW(path.c_str());
            }
            else DeleteFileW(path.c_str());
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    RemoveDirectoryW(root.c_str());
}

static bool Write(const std::wstring &path, const std::string &data)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, data.data(), (DWORD)data.size(), &written, NULL) && written == data.size();
    CloseHandle(file);
    return ok;
}

static std::string Read(const std::wstring &path)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return std::string();
    DWORD size = GetFileSize(file, NULL), read = 0;
    std::string data(size < 1024 * 1024 ? size : 0, '\0');
    if (!data.empty() && !ReadFile(file, &data[0], (DWORD)data.size(), &read, NULL)) data.clear();
    else data.resize(read);
    CloseHandle(file);
    return data;
}

static void Persistence()
{
    Record record;
    record.Id = L"{85d147e1-ad70-42bb-b98f-aa32fe8727af}";
    record.DeviceId = L"ROOT\\TEST\\0000";
    record.Name = L"设备\r\n日本語";
    record.BeforeInf = L"oem1.inf";
    record.BeforeVersion = L"1.0.0.0";
    record.AfterVersion = L"2.0.0.0";
    record.BackupInf = L"test.inf";
    record.BackupReady = true;
    GetSystemTimeAsFileTime(&record.Time);
    Check(SaveRecord(Root, record) == ERROR_SUCCESS, "persist preparing record");
    std::wstring path = Root + L"\\" + record.Id + L".rwd";
    Record read;
    Check(ReadRecord(path, read) == ERROR_SUCCESS && read.Status == State::Preparing &&
          read.Name == record.Name && read.BackupInf == record.BackupInf && read.Time.dwHighDateTime == record.Time.dwHighDateTime,
          "Unicode, newlines, backup identity and time survive serialization");
    record.Status = State::Applying;
    Check(SaveRecord(Root, record) == ERROR_SUCCESS, "persist applying before mutation");
    std::string previous = Read(path);
    HANDLE block = CreateFileW((path + L".tmp").c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    Check(block != INVALID_HANDLE_VALUE, "hold journal temporary file to inject failure");
    record.Status = State::Succeeded;
    Check(SaveRecord(Root, record) != ERROR_SUCCESS && Read(path) == previous,
          "failed journal replacement preserves the last durable state");
    if (block != INVALID_HANDLE_VALUE) CloseHandle(block);
    DeleteFileW((path + L".tmp").c_str());
    record.BackupInf = L"..\\escape.inf";
    Check(SaveRecord(Root, record) == ERROR_INVALID_DATA && Read(path) == previous,
          "reject backup path traversal without replacing the journal");
    record.BackupInf = L"test.inf";
    record.Id = L"..\\escape";
    Check(SaveRecord(Root, record) == ERROR_INVALID_DATA, "reject record path traversal");
    Check(Write(Root + L"\\invalid.rwd", previous.substr(0, previous.size() - 1)), "create truncated record");
    Check(ReadRecord(Root + L"\\invalid.rwd", read) == ERROR_INVALID_DATA, "reject truncated record");
    std::string corrupt = previous;
    corrupt[4] = 99;
    Check(Write(Root + L"\\invalid.rwd", corrupt) && ReadRecord(Root + L"\\invalid.rwd", read) == ERROR_INVALID_DATA,
          "reject unsupported format version");
    corrupt = previous;
    corrupt[12] = 99;
    Check(Write(Root + L"\\invalid.rwd", corrupt) && ReadRecord(Root + L"\\invalid.rwd", read) == ERROR_INVALID_DATA,
          "reject invalid operation state");
    std::vector<Record> records;
    unsigned bad = 0;
    Check(LoadRecords(Root, records, bad) == ERROR_SUCCESS && records.size() == 1 && bad == 1 &&
          records[0].Status == State::Applying, "report interrupted work and unreadable records separately");
}

static void Packages()
{
    std::wstring source = Root + L"\\source", destination = Root + L"\\copy";
    Check(CreateDirectoryW(source.c_str(), NULL) && CreateDirectoryW((source + L"\\nested").c_str(), NULL),
          "create package tree");
    std::string binary(130111, '\0');
    for (size_t i = 0; i < binary.size(); ++i) binary[i] = (char)(i * 31);
    Check(Write(source + L"\\driver.inf", "driver package\r\n") && Write(source + L"\\nested\\driver.bin", binary) &&
          Write(source + L"\\empty.cat", ""), "create binary, INF and empty package files");
    Check(CopyPackageDirectory(source, destination) == ERROR_SUCCESS &&
          Read(destination + L"\\nested\\driver.bin") == binary &&
          Read(destination + L"\\driver.inf") == "driver package\r\n" &&
          GetFileAttributesW((destination + L"\\empty.cat").c_str()) != INVALID_FILE_ATTRIBUTES,
          "copy every file including nested and zero length files");
    Check(CopyPackageDirectory(source, destination) != ERROR_SUCCESS &&
          Read(destination + L"\\nested\\driver.bin") == binary, "refuse to overwrite an existing export");
    Check(CopyPackageDirectory(source, source + L"\\recursive") == ERROR_INVALID_PARAMETER &&
          GetFileAttributesW((source + L"\\recursive").c_str()) == INVALID_FILE_ATTRIBUTES,
          "reject recursive destination without creating files");
    Check(CopyPackageDirectory(source, L"relative\\destination") == ERROR_BAD_PATHNAME, "require an absolute export path");
    HANDLE lock = CreateFileW((source + L"\\nested\\driver.bin").c_str(), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    Check(lock != INVALID_HANDLE_VALUE, "lock package source to inject copy failure");
    DWORD error = CopyPackageDirectory(source, Root + L"\\partial");
    Check(error != ERROR_SUCCESS && GetFileAttributesW((Root + L"\\partial").c_str()) == INVALID_FILE_ATTRIBUTES &&
          Read(destination + L"\\nested\\driver.bin") == binary, "clean partial copies without touching existing exports");
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    std::wstring target = Root + L"\\outside", link = source + L"\\link";
    CreateDirectoryW(target.c_str(), NULL);
    Write(target + L"\\sentinel", "untouched");
    if (CreateSymbolicLinkW(link.c_str(), target.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY))
    {
        Check(CopyPackageDirectory(source, Root + L"\\linked-copy") != ERROR_SUCCESS &&
              GetFileAttributesW((Root + L"\\linked-copy").c_str()) == INVALID_FILE_ATTRIBUTES &&
              Read(target + L"\\sentinel") == "untouched", "refuse package directory links and preserve link targets");
        RemoveDirectoryW(link.c_str());
    }
    else { ++Skips; printf("SKIP: symbolic-link privilege unavailable (%lu)\n", GetLastError()); }
}

static void Inventory()
{
    std::vector<Device> devices;
    DWORD error = Enumerate(devices);
    Check(!error, "enumerate actual devices");
    for (size_t i = 0; i < devices.size(); ++i)
    {
        const Device &device = devices[i];
        bool unique = true;
        for (size_t j = 0; j < i; ++j) if (!_wcsicmp(device.Id.c_str(), devices[j].Id.c_str())) unique = false;
        Check(unique && !device.Id.empty() && !device.Name.empty(), "device identity is nonempty and unique");
        if (device.Present)
        {
            Device current;
            Check(Find(device.Id, current) == ERROR_SUCCESS && SameDevice(current, device),
                  "fresh device state agrees with enumeration");
            Candidate candidate;
            Check(Preview(device, Root + L"\\missing.inf", candidate) != ERROR_SUCCESS, "missing INF cannot create a candidate");
        }
        if (i >= 15) break;
    }
    Device device;
    device.Present = true;
    device.StatusKnown = true;
    device.Status = DN_STARTED;
    Check(!NeedsDriver(device), "a device without an INF is not automatically a missing driver");
    device.Status = DN_HAS_PROBLEM;
    device.Problem = CM_PROB_FAILED_INSTALL;
    Check(NeedsDriver(device), "installation failure requires a driver");
    device.Problem = CM_PROB_DISABLED;
    Check(!NeedsDriver(device), "disabled device is not a missing driver");
    device.Present = false;
    device.Problem = CM_PROB_FAILED_INSTALL;
    Check(!NeedsDriver(device), "disconnected device is not a missing driver");
}

static void InstallCycle()
{
    Check(IsAdministrator(), "isolated installation cycle requires administrator");
    if (!IsAdministrator()) return;
    const GUID classId = { 0x54cd3d83, 0x1d86, 0x4b30, { 0x82, 0x59, 0x3c, 0x9c, 0x35, 0x52, 0x61, 0xa4 } };
    HDEVINFO set = SetupDiCreateDeviceInfoList(&classId, NULL);
    SP_DEVINFO_DATA info = { sizeof(info) };
    WCHAR id[MAX_DEVICE_ID_LEN] = L"";
    const WCHAR hardware[] = L"ROOT\\RELIEFWIN_DEVICECENTER_TEST\0";
    bool created = set != INVALID_HANDLE_VALUE &&
        SetupDiCreateDeviceInfoW(set, L"ReliefWinDeviceCenterTest", &classId, L"Device Center isolated test", NULL,
                                  DICD_GENERATE_ID, &info) &&
        SetupDiSetDeviceRegistryPropertyW(set, &info, SPDRP_HARDWAREID, (const BYTE *)hardware, sizeof(hardware)) &&
        SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, &info) &&
        SetupDiGetDeviceInstanceIdW(set, &info, id, _countof(id), NULL);
    Check(created, "register isolated root-enumerated test device");
    if (!created) { if (set != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(set); return; }
    SP_DEVINFO_DATA otherInfo = { sizeof(otherInfo) };
    WCHAR otherId[MAX_DEVICE_ID_LEN] = L"";
    bool otherCreated = SetupDiCreateDeviceInfoW(set, L"ReliefWinDeviceCenterTest", &classId,
        L"Device Center isolation sentinel", NULL, DICD_GENERATE_ID, &otherInfo) &&
        SetupDiSetDeviceRegistryPropertyW(set, &otherInfo, SPDRP_HARDWAREID, (const BYTE *)hardware, sizeof(hardware)) &&
        SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set, &otherInfo) &&
        SetupDiGetDeviceInstanceIdW(set, &otherInfo, otherId, _countof(otherId), NULL);
    Check(otherCreated, "register a second device with the same hardware ID");
    Device otherBefore;
    if (otherCreated) Check(!Find(otherId, otherBefore), "capture the unselected device state");
    std::wstring first = Root + L"\\first", second = Root + L"\\second";
    CreateDirectoryW(first.c_str(), NULL); CreateDirectoryW(second.c_str(), NULL);
    for (unsigned version = 1; version <= 2; ++version)
    {
        std::wstring folder = version == 1 ? first : second;
        std::string inf = "[Version]\r\nSignature=\"$Windows NT$\"\r\nClass=ReliefWinDeviceCenterTest\r\n"
            "ClassGuid={54cd3d83-1d86-4b30-8259-3c9c355261a4}\r\nCatalogFile=test.cat\r\nProvider=%Provider%\r\nDriverVer=11/28/2026," +
            std::to_string(version) + ".0.0.0\r\n[Manufacturer]\r\n%Provider%=Models,NTamd64,NTx86,NTarm64\r\n"
            "[Models.NTamd64]\r\n%Name%=Install,ROOT\\RELIEFWIN_DEVICECENTER_TEST\r\n"
            "[Models.NTx86]\r\n%Name%=Install,ROOT\\RELIEFWIN_DEVICECENTER_TEST\r\n"
            "[Models.NTarm64]\r\n%Name%=Install,ROOT\\RELIEFWIN_DEVICECENTER_TEST\r\n"
            "[Install.NT]\r\nAddReg=TestData\r\n[Install.NT.Services]\r\nAddService=,2\r\n"
            "[TestData]\r\nHKR,,DeviceCenterTest,0,\"" + std::to_string(version) + "\"\r\n"
            "[Strings]\r\nProvider=\"ReliefWin isolated tests\"\r\nName=\"Device Center test device\"\r\n";
        Check(Write(folder + L"\\test.inf", inf), "write isolated driver INF");
        std::wstring catalogPath = folder + L"\\test.cat";
        HANDLE catalog = CryptCATOpen(&catalogPath[0], CRYPTCAT_OPEN_CREATENEW, 0, CRYPTCAT_VERSION_1, 0);
        Check(catalog != INVALID_HANDLE_VALUE && CryptCATPersistStore(catalog), "create test driver catalog");
        if (catalog != INVALID_HANDLE_VALUE) CryptCATClose(catalog);
    }
    Device original;
    Candidate candidate;
    Check(Find(id, original) == ERROR_SUCCESS, "find newly registered device");
    DWORD error = Preview(original, first + L"\\test.inf", candidate);
    Check(!error && candidate.Version == L"1.0.0.0", "preview compatible first version");
    Result installed;
    if (!error)
    {
        installed = Install(original, candidate);
        printf("INSTALL first error=%lu journal=%lu\n", installed.Error, installed.JournalError);
        Check(!installed.Error && !installed.JournalError, "install first version");
    }
    Device current;
    Check(Find(id, current) == ERROR_SUCCESS && current.Version == L"1.0.0.0", "first version actually bound to device");
    if (current.Version == L"1.0.0.0")
    {
        Result backup = BackUp(current);
        Check(!backup.Error && !backup.JournalError && backup.Entry.BackupReady, "back up installed package");
        std::wstring exported;
        Check(!Export(backup.Entry, Root, exported) && Read(exported).find("DriverVer=11/28/2026,1.0.0.0") != std::string::npos,
              "export contains the original driver INF");
        Candidate newer;
        Check(Preview(current, second + L"\\test.inf", newer) == ERROR_SUCCESS, "preview second version");
        Result updated = Install(current, newer);
        Check(!updated.Error && !updated.JournalError && updated.Entry.BackupReady, "update preserves previous package");
        Device changed;
        Check(!Find(id, changed) && changed.Version == L"2.0.0.0", "second version actually bound");
        Result stale = Install(current, candidate);
        Check(stale.Error == ERROR_RETRY, "reject stale device snapshot after another driver change");
        Result restored = Restore(changed, updated.Entry);
        Check(!restored.Error && !restored.JournalError && !Find(id, changed) && changed.Version == L"1.0.0.0",
              "restore previous driver and preserve an undo package");
    }
    if (otherCreated)
    {
        Device otherAfter;
        Check(!Find(otherId, otherAfter) && SameDevice(otherBefore, otherAfter),
              "install, update and restore never change another matching device");
        Check(SetupDiCallClassInstaller(DIF_REMOVE, set, &otherInfo) != FALSE, "remove the isolation sentinel");
    }
    Check(SetupDiCallClassInstaller(DIF_REMOVE, set, &info) != FALSE, "remove only the isolated test device");
    SetupDiDestroyDeviceInfoList(set);
    std::vector<Record> records;
    unsigned bad;
    if (!LoadRecords(RepositoryPath(), records, bad))
    {
        for (const Record &record : records)
        {
            if (_wcsicmp(record.DeviceId.c_str(), id)) continue;
            for (const std::wstring &inf : { record.BeforeInf, record.AfterInf })
                if (!inf.empty()) SetupUninstallOEMInfW(inf.c_str(), 0, NULL);
            RemoveTree(RepositoryPath() + L"\\" + record.Id);
            DeleteFileW((RepositoryPath() + L"\\" + record.Id + L".rwd").c_str());
        }
    }
}

int wmain(int argc, WCHAR **argv)
{
    HRESULT initialized = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    WCHAR temporary[MAX_PATH], directory[MAX_PATH];
    if (!GetTempPathW(_countof(temporary), temporary) || !GetTempFileNameW(temporary, L"dct", 0, directory)) return 2;
    DeleteFileW(directory);
    if (!CreateDirectoryW(directory, NULL)) return 2;
    Root = directory;
    Persistence(); Packages(); Inventory();
    if (argc == 2 && !wcscmp(argv[1], L"/install")) InstallCycle();
    RemoveTree(Root);
    if (SUCCEEDED(initialized)) CoUninitialize();
    printf("Device Center: %u checks, %u failures, %u skips\n", Checks, Failures, Skips);
    return Failures ? 1 : 0;
}
