#pragma once
#include <windows.h>
#include <string>
namespace mwm {
bool elevated();
bool canElevate();
std::wstring currentUserSid();
HRESULT startupTaskState(bool& enabled);
HRESULT configureStartupTask(HWND owner, bool enabled, bool admin);
HRESULT writeStartupTask(bool enabled, bool admin);
bool launchElevated(HWND owner, const wchar_t* arguments, HANDLE* process=nullptr);
}
