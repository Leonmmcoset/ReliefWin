/*
 * PROJECT:     ReliefWin Device Center
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Device inventory and recoverable driver operations
 * COPYRIGHT:   Copyright 2026 ReliefWin contributors
 */

#pragma once
#define NOMINMAX
#include <windows.h>
#include <string>
#include <vector>

namespace DeviceCenter
{

struct Device
{
    std::wstring Id, Name, Class, Manufacturer, Provider, Version, Date, Inf, Service;
    std::vector<std::wstring> HardwareIds;
    ULONG Status = 0, Problem = 0;
    DWORD PolicyError = ERROR_SUCCESS;
    bool Present = false, StatusKnown = false, Protected = false;
};

struct Candidate
{
    std::wstring Path, Description, Provider, Version;
    FILETIME Date = {};
    DWORDLONG Number = 0;
    DWORD Rank = MAXDWORD;
};

enum class Action : DWORD { Backup, Install, Restore };
enum class State : DWORD { Preparing, Applying, Succeeded, Failed, RestartRequired };

struct Record
{
    std::wstring Id, DeviceId, Name, BeforeInf, BeforeVersion, TargetVersion, AfterInf, AfterVersion, BackupInf;
    FILETIME Time = {};
    Action Operation = Action::Backup;
    State Status = State::Preparing;
    DWORD Error = ERROR_SUCCESS;
    bool Reboot = false, BackupReady = false;
};

struct Result
{
    Record Entry;
    DWORD Error = ERROR_SUCCESS, JournalError = ERROR_SUCCESS;
};

bool IsAdministrator();
bool NeedsDriver(const Device &device);
bool SameDevice(const Device &left, const Device &right);
DWORD Enumerate(std::vector<Device> &devices);
DWORD Find(const std::wstring &id, Device &device);
DWORD Preview(const Device &device, const std::wstring &inf, Candidate &candidate);
DWORD Rescan();
std::wstring RepositoryPath();
DWORD LoadRecords(const std::wstring &root, std::vector<Record> &records, unsigned &unreadable);
DWORD CopyPackageDirectory(const std::wstring &source, const std::wstring &destination);
DWORD SaveRecord(const std::wstring &root, const Record &record);
DWORD ReadRecord(const std::wstring &path, Record &record);
Result BackUp(const Device &expected);
Result Install(const Device &expected, const Candidate &candidate);
Result Restore(const Device &expected, const Record &backup);
DWORD Export(const Record &record, const std::wstring &folder, std::wstring &path);

}
