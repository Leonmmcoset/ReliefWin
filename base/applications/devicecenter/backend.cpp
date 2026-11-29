/*
 * PROJECT:     ReliefWin Device Center
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     SetupAPI inventory, package backups and durable operation records
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#include "devicecenter.h"
#include <setupapi.h>
#include <cfgmgr32.h>
#include <cfg.h>
#include <newdev.h>
#include <shlobj.h>
#include <sddl.h>
#include <objbase.h>
#include <algorithm>
#include <cwchar>

namespace DeviceCenter
{
namespace
{

class Handle
{
public:
    explicit Handle(HANDLE value = INVALID_HANDLE_VALUE) : Value(value) {}
    ~Handle() { if (Value && Value != INVALID_HANDLE_VALUE) CloseHandle(Value); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    HANDLE Value;
};

class DeviceSet
{
public:
    explicit DeviceSet(DWORD flags = DIGCF_ALLCLASSES)
        : Value(SetupDiGetClassDevsW(NULL, NULL, NULL, flags)) {}
    ~DeviceSet() { if (Value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(Value); }
    HDEVINFO Value;
};

class Mutation
{
public:
    Mutation() : Mutex(CreateMutexW(NULL, FALSE, L"Global\\ReliefWin.DeviceCenter.Mutation"))
    {
        if (!Mutex.Value) Error = GetLastError();
        else
        {
            DWORD wait = WaitForSingleObject(Mutex.Value, 0);
            Locked = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
            Error = Locked ? ERROR_SUCCESS : (wait == WAIT_TIMEOUT ? ERROR_BUSY : GetLastError());
        }
    }
    ~Mutation() { if (Locked) ReleaseMutex(Mutex.Value); }
    DWORD Error = ERROR_SUCCESS;
private:
    Handle Mutex;
    bool Locked = false;
};

bool Equal(const std::wstring &a, const std::wstring &b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::wstring Join(const std::wstring &root, const std::wstring &name)
{
    return root + (root.empty() || root.back() != L'\\' ? L"\\" : L"") + name;
}

bool Component(const std::wstring &name)
{
    return !name.empty() && name != L"." && name != L".." &&
           name.find_first_of(L"\\/:<>\"|?*") == std::wstring::npos &&
           name.back() != L'.' && name.back() != L' ';
}

bool RecordId(const std::wstring &id)
{
    GUID guid;
    if (id.size() != 38 || id.front() != L'{' || id.back() != L'}') return false;
    return SUCCEEDED(CLSIDFromString(id.c_str(), &guid));
}

DWORD Absolute(const std::wstring &input, std::wstring &output)
{
    WCHAR path[MAX_PATH];
    if (input.size() < 3 || input[1] != L':' || (input[2] != L'\\' && input[2] != L'/') ||
        input.find(L':', 2) != std::wstring::npos)
        return ERROR_BAD_PATHNAME;
    DWORD length = GetFullPathNameW(input.c_str(), _countof(path), path, NULL);
    if (!length) return GetLastError();
    if (length >= _countof(path)) return ERROR_FILENAME_EXCED_RANGE;
    output.assign(path, length);
    while (output.size() > 3 && output.back() == L'\\') output.pop_back();
    return ERROR_SUCCESS;
}

DWORD PlainPath(const std::wstring &path)
{
    std::wstring full;
    DWORD error = Absolute(path, full);
    if (error) return error;
    for (size_t end = 3;;)
    {
        DWORD attributes = GetFileAttributesW(full.substr(0, end).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError();
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return ERROR_REPARSE_TAG_INVALID;
        if (end == full.size()) return ERROR_SUCCESS;
        end = full.find(L'\\', end + 1);
        if (end == std::wstring::npos) end = full.size();
    }
}

class PinnedDirectory
{
public:
    ~PinnedDirectory()
    {
        for (HANDLE handle : Handles) CloseHandle(handle);
    }
    DWORD Open(const std::wstring &path)
    {
        std::wstring full;
        DWORD error = Absolute(path, full);
        if (error) return error;
        for (size_t end = 3;;)
        {
            HANDLE handle = CreateFileW(full.substr(0, end).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL,
                                        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
            if (handle == INVALID_HANDLE_VALUE) return GetLastError();
            Handles.push_back(handle);
            BY_HANDLE_FILE_INFORMATION info;
            if (!GetFileInformationByHandle(handle, &info)) return GetLastError();
            if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return ERROR_REPARSE_TAG_INVALID;
            if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return ERROR_DIRECTORY;
            if (end == full.size()) return ERROR_SUCCESS;
            end = full.find(L'\\', end + 1);
            if (end == std::wstring::npos) end = full.size();
        }
    }
private:
    std::vector<HANDLE> Handles;
};

bool Within(const std::wstring &child, const std::wstring &parent)
{
    return child.size() > parent.size() && child[parent.size()] == L'\\' &&
           _wcsnicmp(child.c_str(), parent.c_str(), parent.size()) == 0;
}

DWORD SecureDirectory(const std::wstring &path)
{
    PSECURITY_DESCRIPTOR descriptor = NULL;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;GRGX;;;BU)", SDDL_REVISION_1, &descriptor, NULL))
        return GetLastError();
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes), descriptor, FALSE };
    DWORD error = ERROR_SUCCESS;
    PinnedDirectory pinned;
    if (!CreateDirectoryW(path.c_str(), &attributes) && GetLastError() != ERROR_ALREADY_EXISTS)
        error = GetLastError();
    if (!error) error = pinned.Open(path);
    if (!error && !SetFileSecurityW(path.c_str(), OWNER_SECURITY_INFORMATION |
                                   DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                   descriptor))
        error = GetLastError();
    LocalFree(descriptor);
    return error;
}

DWORD EnsureRepository(std::wstring &root)
{
    WCHAR common[MAX_PATH];
    HRESULT hr = SHGetFolderPathW(NULL, CSIDL_COMMON_APPDATA, NULL, SHGFP_TYPE_CURRENT, common);
    if (FAILED(hr)) return HRESULT_CODE(hr);
    PinnedDirectory parent;
    DWORD error = parent.Open(common);
    root = Join(common, L"ReliefWinDriverBackups");
    if (!error) error = SecureDirectory(root);
    return error;
}

std::wstring Property(HDEVINFO set, SP_DEVINFO_DATA &data, DWORD property)
{
    DWORD size = 0, type = 0;
    SetupDiGetDeviceRegistryPropertyW(set, &data, property, &type, NULL, 0, &size);
    if (!size || size > 65536 || size % sizeof(WCHAR)) return std::wstring();
    std::vector<WCHAR> value(size / sizeof(WCHAR) + 2, 0);
    if (!SetupDiGetDeviceRegistryPropertyW(set, &data, property, &type, (PBYTE)value.data(), size, NULL) ||
        (type != REG_SZ && type != REG_EXPAND_SZ && type != REG_MULTI_SZ))
        return std::wstring();
    return std::wstring(value.data(), size / sizeof(WCHAR));
}

std::wstring First(const std::wstring &value)
{
    return value.substr(0, value.find(L'\0'));
}

std::wstring RegistryText(HKEY key, LPCWSTR name)
{
    DWORD type = 0, size = 0;
    if (RegQueryValueExW(key, name, NULL, &type, NULL, &size) || type != REG_SZ ||
        size > 65536 || size % sizeof(WCHAR)) return std::wstring();
    std::vector<WCHAR> text(size / sizeof(WCHAR) + 1, 0);
    if (RegQueryValueExW(key, name, NULL, &type, (PBYTE)text.data(), &size) || type != REG_SZ)
        return std::wstring();
    return text.data();
}

void ReadPolicy(Device &device)
{
    if (device.Service.empty()) return;
    SC_HANDLE manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!manager) { device.PolicyError = GetLastError(); return; }
    SC_HANDLE service = OpenServiceW(manager, device.Service.c_str(), SERVICE_QUERY_CONFIG);
    if (!service) device.PolicyError = GetLastError();
    else
    {
        DWORD size = 0;
        QueryServiceConfigW(service, NULL, 0, &size);
        if (size < sizeof(QUERY_SERVICE_CONFIGW) || size > 65536) device.PolicyError = ERROR_INVALID_DATA;
        else
        {
            std::vector<BYTE> buffer(size);
            QUERY_SERVICE_CONFIGW *config = (QUERY_SERVICE_CONFIGW *)buffer.data();
            if (!QueryServiceConfigW(service, config, size, &size)) device.PolicyError = GetLastError();
            else device.Protected = config->dwStartType == SERVICE_BOOT_START ||
                                    config->dwErrorControl >= SERVICE_ERROR_SEVERE;
        }
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
}

DWORD ReadDevice(HDEVINFO set, SP_DEVINFO_DATA &data, Device &device)
{
    WCHAR id[MAX_DEVICE_ID_LEN];
    if (!SetupDiGetDeviceInstanceIdW(set, &data, id, _countof(id), NULL)) return GetLastError();
    device = Device();
    device.Id = id;
    device.Name = First(Property(set, data, SPDRP_FRIENDLYNAME));
    if (device.Name.empty()) device.Name = First(Property(set, data, SPDRP_DEVICEDESC));
    if (device.Name.empty()) device.Name = device.Id;
    device.Class = First(Property(set, data, SPDRP_CLASS));
    device.Manufacturer = First(Property(set, data, SPDRP_MFG));
    device.Service = First(Property(set, data, SPDRP_SERVICE));
    std::wstring ids = Property(set, data, SPDRP_HARDWAREID);
    for (size_t start = 0; start < ids.size() && ids[start];)
    {
        size_t end = ids.find(L'\0', start);
        device.HardwareIds.push_back(ids.substr(start, end == std::wstring::npos ? end : end - start));
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    device.StatusKnown = CM_Get_DevNode_Status(&device.Status, &device.Problem, data.DevInst, 0) == CR_SUCCESS;
    if (!(device.Status & DN_HAS_PROBLEM)) device.Problem = 0;
    HKEY driver = SetupDiOpenDevRegKey(set, &data, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_QUERY_VALUE);
    if (driver != INVALID_HANDLE_VALUE)
    {
        device.Provider = RegistryText(driver, L"ProviderName");
        device.Version = RegistryText(driver, L"DriverVersion");
        device.Date = RegistryText(driver, L"DriverDate");
        device.Inf = RegistryText(driver, L"InfPath");
        RegCloseKey(driver);
    }
    ReadPolicy(device);
    return ERROR_SUCCESS;
}

std::wstring VersionText(DWORDLONG version)
{
    WCHAR value[64];
    swprintf(value, _countof(value), L"%u.%u.%u.%u", (unsigned)(version >> 48),
             (unsigned)((version >> 32) & 0xffff), (unsigned)((version >> 16) & 0xffff), (unsigned)(version & 0xffff));
    return value;
}

class Selection
{
public:
    Selection() : Set(DIGCF_ALLCLASSES | DIGCF_PRESENT) {}
    ~Selection() { if (Built) SetupDiDestroyDriverInfoList(Set.Value, &Data, SPDIT_COMPATDRIVER); }
    DWORD Open(const Device &expected, const std::wstring &inf, Candidate &candidate)
    {
        DWORD error = Absolute(inf, candidate.Path);
        if (error) return error;
        error = PlainPath(candidate.Path);
        if (error) return error;
        if (GetFileAttributesW(candidate.Path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) return ERROR_DIRECTORY;
        Device present;
        error = Find(expected.Id, present);
        if (error) return error;
        if (!SameDevice(present, expected)) return ERROR_RETRY;
        if (Set.Value == INVALID_HANDLE_VALUE) return GetLastError();
        if (!SetupDiOpenDeviceInfoW(Set.Value, expected.Id.c_str(), NULL, 0, &Data)) return GetLastError();
        Device current;
        error = ReadDevice(Set.Value, Data, current);
        if (error) return error;
        current.Present = true;
        if (!SameDevice(current, expected)) return ERROR_RETRY;
        SP_DEVINSTALL_PARAMS_W params = { sizeof(params) };
        if (!SetupDiGetDeviceInstallParamsW(Set.Value, &Data, &params)) return GetLastError();
        params.Flags |= DI_ENUMSINGLEINF | DI_QUIETINSTALL;
        if (candidate.Path.size() >= _countof(params.DriverPath)) return ERROR_FILENAME_EXCED_RANGE;
        wcscpy(params.DriverPath, candidate.Path.c_str());
        if (!SetupDiSetDeviceInstallParamsW(Set.Value, &Data, &params) ||
            !SetupDiBuildDriverInfoList(Set.Value, &Data, SPDIT_COMPATDRIVER)) return GetLastError();
        Built = true;
        bool found = false;
        for (DWORD i = 0;; ++i)
        {
            SP_DRVINFO_DATA_W info = { sizeof(info) };
            if (!SetupDiEnumDriverInfoW(Set.Value, &Data, SPDIT_COMPATDRIVER, i, &info))
            {
                error = GetLastError();
                if (error != ERROR_NO_MORE_ITEMS) return error;
                break;
            }
            SP_DRVINSTALL_PARAMS driverParams = { sizeof(driverParams) };
            if (!SetupDiGetDriverInstallParamsW(Set.Value, &Data, &info, &driverParams)) return GetLastError();
            if (!found || driverParams.Rank < candidate.Rank ||
                (driverParams.Rank == candidate.Rank &&
                 (CompareFileTime(&info.DriverDate, &candidate.Date) > 0 ||
                  (CompareFileTime(&info.DriverDate, &candidate.Date) == 0 && info.DriverVersion > candidate.Number))))
            {
                found = true;
                Selected = info;
                candidate.Description = info.Description;
                candidate.Provider = info.ProviderName;
                candidate.Date = info.DriverDate;
                candidate.Number = info.DriverVersion;
                candidate.Version = VersionText(info.DriverVersion);
                candidate.Rank = driverParams.Rank;
            }
        }
        return found ? ERROR_SUCCESS : ERROR_NO_COMPAT_DRIVERS;
    }
    DeviceSet Set;
    SP_DEVINFO_DATA Data = { sizeof(Data) };
    SP_DRVINFO_DATA_W Selected = { sizeof(Selected) };
private:
    bool Built = false;
};

void RemoveCreatedTree(const std::wstring &path)
{
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) { RemoveDirectoryW(path.c_str()); return; }
    {
        PinnedDirectory pinned;
        if (pinned.Open(path)) return;
        WIN32_FIND_DATAW entry;
        HANDLE find = FindFirstFileW(Join(path, L"*").c_str(), &entry);
        if (find != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!wcscmp(entry.cFileName, L".") || !wcscmp(entry.cFileName, L"..")) continue;
                std::wstring child = Join(path, entry.cFileName);
                if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) RemoveCreatedTree(child);
                    else RemoveDirectoryW(child.c_str());
                }
                else DeleteFileW(child.c_str());
            } while (FindNextFileW(find, &entry));
            FindClose(find);
        }
    }
    RemoveDirectoryW(path.c_str());
}

DWORD CopyFileContents(const std::wstring &source, const std::wstring &destination)
{
    Handle input(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, NULL));
    if (input.Value == INVALID_HANDLE_VALUE) return GetLastError();
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(input.Value, &info)) return GetLastError();
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return ERROR_INVALID_DATA;
    Handle output(CreateFileW(destination.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL));
    if (output.Value == INVALID_HANDLE_VALUE) return GetLastError();
    std::vector<BYTE> buffer(64 * 1024);
    for (;;)
    {
        DWORD read = 0;
        if (!ReadFile(input.Value, buffer.data(), (DWORD)buffer.size(), &read, NULL)) return GetLastError();
        if (!read) break;
        for (DWORD offset = 0; offset < read;)
        {
            DWORD written = 0;
            if (!WriteFile(output.Value, buffer.data() + offset, read - offset, &written, NULL)) return GetLastError();
            if (!written) return ERROR_WRITE_FAULT;
            offset += written;
        }
    }
    if (!SetFileTime(output.Value, &info.ftCreationTime, &info.ftLastAccessTime, &info.ftLastWriteTime) ||
        !FlushFileBuffers(output.Value)) return GetLastError();
    return ERROR_SUCCESS;
}

DWORD CopyDirectoryContents(const std::wstring &source, const std::wstring &destination, unsigned depth)
{
    if (depth > 64 || source.size() + 3 >= MAX_PATH || destination.size() + 3 >= MAX_PATH)
        return ERROR_FILENAME_EXCED_RANGE;
    PinnedDirectory target;
    DWORD error = target.Open(destination);
    if (error) return error;
    Handle directory(CreateFileW(source.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                 NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL));
    if (directory.Value == INVALID_HANDLE_VALUE) return GetLastError();
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(directory.Value, &info)) return GetLastError();
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return ERROR_REPARSE_TAG_INVALID;
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW(Join(source, L"*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : GetLastError();
    error = ERROR_SUCCESS;
    do
    {
        if (!wcscmp(entry.cFileName, L".") || !wcscmp(entry.cFileName, L"..")) continue;
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { error = ERROR_REPARSE_TAG_INVALID; break; }
        std::wstring from = Join(source, entry.cFileName), to = Join(destination, entry.cFileName);
        if (!Component(entry.cFileName) || from.size() >= MAX_PATH || to.size() >= MAX_PATH)
        { error = ERROR_FILENAME_EXCED_RANGE; break; }
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (!CreateDirectoryW(to.c_str(), NULL)) { error = GetLastError(); break; }
            error = CopyDirectoryContents(from, to, depth + 1);
        }
        else error = CopyFileContents(from, to);
        if (error) break;
    } while (FindNextFileW(find, &entry));
    if (!error && GetLastError() != ERROR_NO_MORE_FILES) error = GetLastError();
    FindClose(find);
    return error;
}

void PutDword(std::vector<BYTE> &buffer, DWORD value)
{
    for (unsigned i = 0; i < 4; ++i) buffer.push_back((BYTE)(value >> (i * 8)));
}

void PutText(std::vector<BYTE> &buffer, const std::wstring &text)
{
    PutDword(buffer, (DWORD)text.size());
    for (WCHAR value : text)
    {
        buffer.push_back((BYTE)value);
        buffer.push_back((BYTE)(value >> 8));
    }
}

class Reader
{
public:
    explicit Reader(const std::vector<BYTE> &buffer) : Buffer(buffer) {}
    DWORD Number()
    {
        if (Buffer.size() - Offset < 4) { Valid = false; return 0; }
        DWORD value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= (DWORD)Buffer[Offset++] << (i * 8);
        return value;
    }
    std::wstring Text()
    {
        DWORD count = Number();
        std::wstring text;
        if (count > 32767 || count > (Buffer.size() - Offset) / 2) { Valid = false; return text; }
        for (DWORD i = 0; i < count; ++i)
        {
            WCHAR value = Buffer[Offset] | ((WCHAR)Buffer[Offset + 1] << 8);
            if (!value) Valid = false;
            text.push_back(value);
            Offset += 2;
        }
        return text;
    }
    bool Complete() const { return Valid && Offset == Buffer.size(); }
private:
    const std::vector<BYTE> &Buffer;
    size_t Offset = 0;
    bool Valid = true;
};

bool ValidRecord(const Record &record)
{
    return RecordId(record.Id) && !record.DeviceId.empty() &&
           (DWORD)record.Operation <= (DWORD)Action::Restore && (DWORD)record.Status <= (DWORD)State::RestartRequired &&
           (!record.BackupReady || Component(record.BackupInf));
}

DWORD StartRecord(const Device &device, Action action, const std::wstring &root, Record &record)
{
    GUID guid;
    HRESULT hr = CoCreateGuid(&guid);
    if (FAILED(hr)) return HRESULT_CODE(hr);
    WCHAR id[40];
    if (!StringFromGUID2(guid, id, _countof(id))) return ERROR_INVALID_DATA;
    record.Id = id;
    record.DeviceId = device.Id;
    record.Name = device.Name;
    record.BeforeInf = device.Inf;
    record.BeforeVersion = device.Version;
    record.Operation = action;
    GetSystemTimeAsFileTime(&record.Time);
    return SaveRecord(root, record);
}

DWORD SavePackage(const Device &device, const std::wstring &root, Record &record)
{
    if (device.Inf.empty() || !Component(device.Inf)) return ERROR_NOT_FOUND;
    WCHAR source[MAX_PATH], windows[MAX_PATH];
    if (!GetWindowsDirectoryW(windows, _countof(windows))) return GetLastError();
    std::wstring published = Join(Join(windows, L"INF"), device.Inf);
    if (!SetupGetInfDriverStoreLocationW(published.c_str(), NULL, NULL, source, _countof(source), NULL))
        return GetLastError();
    std::wstring full;
    DWORD error = Absolute(source, full);
    if (error) return error;
    std::wstring store = Join(windows, L"System32\\DriverStore\\FileRepository");
    if (!Within(full, store)) return ERROR_BAD_PATHNAME;
    size_t slash = full.find_last_of(L'\\');
    if (slash == std::wstring::npos) return ERROR_BAD_PATHNAME;
    std::wstring folder = Join(root, record.Id);
    error = CopyPackageDirectory(full.substr(0, slash), folder);
    if (error) return error;
    record.BackupInf = full.substr(slash + 1);
    record.BackupReady = true;
    return SaveRecord(root, record);
}

DWORD Fresh(const Device &expected, Device &device, bool changing)
{
    DWORD error = Find(expected.Id, device);
    if (error) return error;
    if (!device.Present) return ERROR_DEVICE_NOT_CONNECTED;
    if (!SameDevice(expected, device)) return ERROR_RETRY;
    if (changing && device.PolicyError) return device.PolicyError;
    if (changing && device.Protected) return ERROR_ACCESS_DISABLED_BY_POLICY;
    return ERROR_SUCCESS;
}

void Finish(Result &result, const std::wstring &root)
{
    Device after;
    DWORD error = Find(result.Entry.DeviceId, after);
    if (!error)
    {
        result.Entry.AfterInf = after.Inf;
        result.Entry.AfterVersion = after.Version;
    }
    if (!result.Error && error) result.Error = error;
    if (!result.Error && result.Entry.Operation != Action::Backup && !result.Entry.Reboot &&
        !Equal(result.Entry.TargetVersion, result.Entry.AfterVersion))
        result.Error = ERROR_INVALID_DATA;
    result.Entry.Error = result.Error;
    result.Entry.Status = result.Error ? State::Failed :
                          result.Entry.Reboot ? State::RestartRequired : State::Succeeded;
    result.JournalError = SaveRecord(root, result.Entry);
}

Result Change(const Device &expected, const Candidate &candidate, Action action)
{
    Result result;
    if (!IsAdministrator()) { result.Error = ERROR_ACCESS_DENIED; return result; }
    Mutation mutation;
    if (mutation.Error) { result.Error = mutation.Error; return result; }
    Device current;
    result.Error = Fresh(expected, current, true);
    if (result.Error) return result;
    Candidate fresh;
    Selection preview;
    result.Error = preview.Open(current, candidate.Path, fresh);
    if (result.Error) return result;
    if (fresh.Number != candidate.Number || fresh.Rank != candidate.Rank ||
        CompareFileTime(&fresh.Date, &candidate.Date) || !Equal(fresh.Provider, candidate.Provider))
    { result.Error = ERROR_RETRY; return result; }
    std::wstring root;
    result.Error = EnsureRepository(root);
    if (!result.Error) result.Error = StartRecord(current, action, root, result.Entry);
    if (result.Error) return result;
    result.Entry.TargetVersion = fresh.Version;
    if (!current.Inf.empty()) result.Error = SavePackage(current, root, result.Entry);
    if (!result.Error) result.Error = Fresh(expected, current, true);
    WCHAR published[MAX_PATH];
    if (!result.Error && !SetupCopyOEMInfW(fresh.Path.c_str(), NULL, SPOST_NONE, 0,
                                         published, _countof(published), NULL, NULL))
        result.Error = GetLastError();
    if (!result.Error)
    {
        Selection install;
        Candidate staged;
        result.Error = install.Open(current, published, staged);
        if (!result.Error && (staged.Number != fresh.Number || CompareFileTime(&staged.Date, &fresh.Date) ||
                             !Equal(staged.Provider, fresh.Provider))) result.Error = ERROR_RETRY;
        if (!result.Error)
        {
            result.Entry.Status = State::Applying;
            result.Error = SaveRecord(root, result.Entry);
            if (!result.Error)
            {
                BOOL reboot = FALSE;
                if (!DiInstallDevice(NULL, install.Set.Value, &install.Data, &install.Selected,
                                     0, &reboot)) result.Error = GetLastError();
                result.Entry.Reboot = reboot != FALSE;
            }
        }
    }
    Finish(result, root);
    return result;
}

}

bool IsAdministrator()
{
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    PSID sid = NULL;
    BOOL member = FALSE;
    if (AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &sid))
    {
        CheckTokenMembership(NULL, sid, &member);
        FreeSid(sid);
    }
    return member != FALSE;
}

bool NeedsDriver(const Device &device)
{
    return device.Present && device.StatusKnown && (device.Status & DN_HAS_PROBLEM) &&
           (device.Problem == CM_PROB_NOT_CONFIGURED || device.Problem == CM_PROB_FAILED_INSTALL ||
            device.Problem == CM_PROB_REINSTALL || device.Problem == CM_PROB_DEVLOADER_NOT_FOUND);
}

bool SameDevice(const Device &left, const Device &right)
{
    if (!left.Present || !right.Present || !Equal(left.Id, right.Id) || !Equal(left.Inf, right.Inf) ||
        !Equal(left.Version, right.Version) || !Equal(left.Provider, right.Provider) || !Equal(left.Date, right.Date) ||
        !Equal(left.Service, right.Service) || !Equal(left.Class, right.Class) ||
        left.HardwareIds.size() != right.HardwareIds.size()) return false;
    for (size_t i = 0; i < left.HardwareIds.size(); ++i)
        if (!Equal(left.HardwareIds[i], right.HardwareIds[i])) return false;
    return true;
}

DWORD Enumerate(std::vector<Device> &devices)
{
    devices.clear();
    DeviceSet present(DIGCF_ALLCLASSES | DIGCF_PRESENT), all;
    if (present.Value == INVALID_HANDLE_VALUE || all.Value == INVALID_HANDLE_VALUE) return GetLastError();
    std::vector<std::wstring> connected;
    for (DWORD i = 0;; ++i)
    {
        SP_DEVINFO_DATA data = { sizeof(data) };
        if (!SetupDiEnumDeviceInfo(present.Value, i, &data))
            { DWORD error = GetLastError(); if (error != ERROR_NO_MORE_ITEMS) return error; break; }
        WCHAR id[MAX_DEVICE_ID_LEN];
        if (!SetupDiGetDeviceInstanceIdW(present.Value, &data, id, _countof(id), NULL)) return GetLastError();
        connected.push_back(id);
    }
    for (DWORD i = 0;; ++i)
    {
        SP_DEVINFO_DATA data = { sizeof(data) };
        if (!SetupDiEnumDeviceInfo(all.Value, i, &data))
            { DWORD error = GetLastError(); if (error != ERROR_NO_MORE_ITEMS) return error; break; }
        Device device;
        DWORD error = ReadDevice(all.Value, data, device);
        if (error) return error;
        device.Present = std::any_of(connected.begin(), connected.end(),
                                     [&device](const std::wstring &id) { return Equal(id, device.Id); });
        devices.push_back(device);
    }
    std::stable_sort(devices.begin(), devices.end(), [](const Device &a, const Device &b)
    {
        bool ap = a.Present && a.StatusKnown && (a.Status & DN_HAS_PROBLEM);
        bool bp = b.Present && b.StatusKnown && (b.Status & DN_HAS_PROBLEM);
        if (ap != bp) return ap;
        return _wcsicmp(a.Name.c_str(), b.Name.c_str()) < 0;
    });
    return ERROR_SUCCESS;
}

DWORD Find(const std::wstring &id, Device &device)
{
    DeviceSet set(DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set.Value == INVALID_HANDLE_VALUE) return GetLastError();
    for (DWORD index = 0;; ++index)
    {
        SP_DEVINFO_DATA data = { sizeof(data) };
        if (!SetupDiEnumDeviceInfo(set.Value, index, &data))
        {
            DWORD error = GetLastError();
            return error == ERROR_NO_MORE_ITEMS ? ERROR_NO_SUCH_DEVINST : error;
        }
        WCHAR instance[MAX_DEVICE_ID_LEN];
        if (!SetupDiGetDeviceInstanceIdW(set.Value, &data, instance, _countof(instance), NULL)) return GetLastError();
        if (!Equal(instance, id)) continue;
        DWORD error = ReadDevice(set.Value, data, device);
        if (!error) device.Present = true;
        return error;
    }
}

DWORD Preview(const Device &device, const std::wstring &inf, Candidate &candidate)
{
    candidate = Candidate();
    Selection selection;
    return selection.Open(device, inf, candidate);
}

DWORD Rescan()
{
    DEVINST root;
    CONFIGRET result = CM_Locate_DevNodeW(&root, NULL, CM_LOCATE_DEVNODE_NORMAL);
    if (result == CR_SUCCESS) result = CM_Reenumerate_DevNode(root, 0);
    return CM_MapCrToWin32Err(result, ERROR_GEN_FAILURE);
}

std::wstring RepositoryPath()
{
    WCHAR common[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_COMMON_APPDATA, NULL, SHGFP_TYPE_CURRENT, common))) return std::wstring();
    return Join(common, L"ReliefWinDriverBackups");
}

DWORD CopyPackageDirectory(const std::wstring &source, const std::wstring &destination)
{
    std::wstring from, to;
    DWORD error = Absolute(source, from);
    if (!error) error = Absolute(destination, to);
    if (error) return error;
    if (Equal(from, to) || Within(to, from) || Within(from, to)) return ERROR_INVALID_PARAMETER;
    PinnedDirectory sourcePath, targetPath;
    error = sourcePath.Open(from);
    size_t slash = to.find_last_of(L'\\');
    if (!error) error = targetPath.Open(to.substr(0, slash == 2 ? 3 : slash));
    if (error) return error;
    if (!CreateDirectoryW(to.c_str(), NULL)) return GetLastError();
    error = CopyDirectoryContents(from, to, 0);
    if (error) RemoveCreatedTree(to);
    return error;
}

DWORD SaveRecord(const std::wstring &root, const Record &record)
{
    if (!ValidRecord(record)) return ERROR_INVALID_DATA;
    std::vector<BYTE> bytes;
    PutDword(bytes, 0x43445752);
    PutDword(bytes, 1);
    PutDword(bytes, (DWORD)record.Operation);
    PutDword(bytes, (DWORD)record.Status);
    PutDword(bytes, record.Error);
    PutDword(bytes, record.Reboot);
    PutDword(bytes, record.BackupReady);
    PutDword(bytes, record.Time.dwLowDateTime);
    PutDword(bytes, record.Time.dwHighDateTime);
    const std::wstring *fields[] = { &record.Id, &record.DeviceId, &record.Name, &record.BeforeInf, &record.BeforeVersion,
        &record.TargetVersion, &record.AfterInf, &record.AfterVersion, &record.BackupInf };
    for (const std::wstring *field : fields)
    {
        if (field->size() > 32767 || field->find(L'\0') != std::wstring::npos) return ERROR_INVALID_DATA;
        PutText(bytes, *field);
    }
    DWORD error = PlainPath(root);
    if (error) return error;
    std::wstring path = Join(root, record.Id + L".rwd"), temporary = path + L".tmp";
    {
        Handle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL));
        if (file.Value == INVALID_HANDLE_VALUE) return GetLastError();
        DWORD written = 0;
        if (!WriteFile(file.Value, bytes.data(), (DWORD)bytes.size(), &written, NULL)) error = GetLastError();
        else if (written != bytes.size()) error = ERROR_WRITE_FAULT;
        if (!error && !FlushFileBuffers(file.Value)) error = GetLastError();
    }
    if (!error && !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        error = GetLastError();
    if (error) DeleteFileW(temporary.c_str());
    return error;
}

DWORD ReadRecord(const std::wstring &path, Record &record)
{
    record = Record();
    DWORD error = PlainPath(path);
    if (error) return error;
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT, NULL));
    if (file.Value == INVALID_HANDLE_VALUE) return GetLastError();
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file.Value, &size)) return GetLastError();
    if (size.QuadPart < 72 || size.QuadPart > 1024 * 1024) return ERROR_INVALID_DATA;
    std::vector<BYTE> bytes((size_t)size.QuadPart);
    DWORD read = 0;
    if (!ReadFile(file.Value, bytes.data(), (DWORD)bytes.size(), &read, NULL)) return GetLastError();
    if (read != bytes.size()) return ERROR_READ_FAULT;
    Reader reader(bytes);
    if (reader.Number() != 0x43445752 || reader.Number() != 1) return ERROR_INVALID_DATA;
    record.Operation = (Action)reader.Number();
    record.Status = (State)reader.Number();
    record.Error = reader.Number();
    DWORD reboot = reader.Number(), ready = reader.Number();
    record.Reboot = reboot != 0;
    record.BackupReady = ready != 0;
    record.Time.dwLowDateTime = reader.Number();
    record.Time.dwHighDateTime = reader.Number();
    std::wstring *fields[] = { &record.Id, &record.DeviceId, &record.Name, &record.BeforeInf, &record.BeforeVersion,
        &record.TargetVersion, &record.AfterInf, &record.AfterVersion, &record.BackupInf };
    for (std::wstring *field : fields) *field = reader.Text();
    return reader.Complete() && reboot <= 1 && ready <= 1 && ValidRecord(record) ? ERROR_SUCCESS : ERROR_INVALID_DATA;
}

DWORD LoadRecords(const std::wstring &root, std::vector<Record> &records, unsigned &unreadable)
{
    records.clear();
    unreadable = 0;
    DWORD error = PlainPath(root);
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return ERROR_SUCCESS;
    if (error) return error;
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW(Join(root, L"*.rwd").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : GetLastError();
    do
    {
        Record record;
        std::wstring name = entry.cFileName;
        error = ReadRecord(Join(root, name), record);
        if (error || name != record.Id + L".rwd") ++unreadable;
        else records.push_back(record);
    } while (FindNextFileW(find, &entry));
    error = GetLastError();
    FindClose(find);
    std::sort(records.begin(), records.end(), [](const Record &a, const Record &b)
              { return CompareFileTime(&a.Time, &b.Time) > 0; });
    return error == ERROR_NO_MORE_FILES ? ERROR_SUCCESS : error;
}

Result BackUp(const Device &expected)
{
    Result result;
    if (!IsAdministrator()) { result.Error = ERROR_ACCESS_DENIED; return result; }
    Mutation mutation;
    if (mutation.Error) { result.Error = mutation.Error; return result; }
    Device current;
    result.Error = Fresh(expected, current, false);
    if (result.Error) return result;
    std::wstring root;
    result.Error = EnsureRepository(root);
    if (!result.Error) result.Error = StartRecord(current, Action::Backup, root, result.Entry);
    if (result.Error) return result;
    result.Error = SavePackage(current, root, result.Entry);
    if (!result.Error) result.Error = Fresh(expected, current, false);
    Finish(result, root);
    return result;
}

Result Install(const Device &expected, const Candidate &candidate)
{
    return Change(expected, candidate, Action::Install);
}

Result Restore(const Device &expected, const Record &backup)
{
    Result result;
    if (!RecordId(backup.Id) || !Equal(expected.Id, backup.DeviceId))
        { result.Error = ERROR_INVALID_PARAMETER; return result; }
    Record stored;
    std::wstring root = RepositoryPath();
    result.Error = ReadRecord(Join(root, backup.Id + L".rwd"), stored);
    if (result.Error) return result;
    if (stored.Id != backup.Id || !Equal(stored.DeviceId, expected.Id) || !stored.BackupReady ||
        !Component(stored.BackupInf)) { result.Error = ERROR_INVALID_DATA; return result; }
    Candidate candidate;
    result.Error = Preview(expected, Join(Join(root, stored.Id), stored.BackupInf), candidate);
    if (result.Error) return result;
    return Change(expected, candidate, Action::Restore);
}

DWORD Export(const Record &record, const std::wstring &folder, std::wstring &path)
{
    if (!RecordId(record.Id)) return ERROR_INVALID_PARAMETER;
    Record stored;
    std::wstring root = RepositoryPath();
    DWORD error = ReadRecord(Join(root, record.Id + L".rwd"), stored);
    if (error) return error;
    if (!stored.BackupReady || !Component(stored.BackupInf) || stored.Id != record.Id) return ERROR_INVALID_DATA;
    path = Join(folder, L"ReliefWin-Driver-" + record.Id);
    error = CopyPackageDirectory(Join(root, record.Id), path);
    if (!error) path = Join(path, stored.BackupInf);
    return error;
}

}
