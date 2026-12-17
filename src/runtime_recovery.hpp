#pragma once
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include <cstdint>
#include "recovery_policy.hpp"

namespace mwm::runtime {
// No window titles, executable arguments, or user content enter this log.
// A fixed-size path/buffer permits best-effort writes even in a crash filter.
inline wchar_t diagnosticPath[32768]{};
inline wchar_t executablePath[32768]{};
inline HANDLE stopEvent{};
inline void initPaths() noexcept {
 const DWORD n=GetModuleFileNameW(nullptr,executablePath,ARRAYSIZE(executablePath));
 if(!n||n>=ARRAYSIZE(executablePath)){executablePath[0]=0;return;}
 const wchar_t* last=wcsrchr(executablePath,L'\\');if(!last)return;
 const size_t prefix=static_cast<size_t>(last-executablePath+1);
 constexpr wchar_t name[]=L"miniWindowManager-recovery.log";
 if(prefix+ARRAYSIZE(name)>ARRAYSIZE(diagnosticPath))return;
 wmemcpy(diagnosticPath,executablePath,prefix);wmemcpy(diagnosticPath+prefix,name,ARRAYSIZE(name));
}
inline void log(const char* event,DWORD code=0,uintptr_t address=0) noexcept {
 if(!diagnosticPath[0])return;
 const HANDLE file=CreateFileW(diagnosticPath,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(file==INVALID_HANDLE_VALUE)return;
 SYSTEMTIME time{};GetSystemTime(&time);
 char line[384]{};
 const int n=std::snprintf(line,sizeof line,"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ pid=%lu %s code=0x%08lX address=0x%llX\r\n",
   static_cast<unsigned>(time.wYear),static_cast<unsigned>(time.wMonth),static_cast<unsigned>(time.wDay),static_cast<unsigned>(time.wHour),static_cast<unsigned>(time.wMinute),static_cast<unsigned>(time.wSecond),static_cast<unsigned>(time.wMilliseconds),static_cast<unsigned long>(GetCurrentProcessId()),event,static_cast<unsigned long>(code),static_cast<unsigned long long>(address));
 if(n>0&&static_cast<size_t>(n)<sizeof line){DWORD written{};WriteFile(file,line,static_cast<DWORD>(n),&written,nullptr);}
 CloseHandle(file);
}
inline LONG WINAPI crashFilter(EXCEPTION_POINTERS* exception) noexcept {
 if(exception&&exception->ExceptionRecord)log("unhandled-exception",exception->ExceptionRecord->ExceptionCode,reinterpret_cast<uintptr_t>(exception->ExceptionRecord->ExceptionAddress));
 return EXCEPTION_CONTINUE_SEARCH; // retain normal Windows Error Reporting
}
inline void installDiagnostics() noexcept {
 SetUnhandledExceptionFilter(crashFilter);
 // Bound the old log at startup, rather than doing file maintenance inside a
 // potentially failing process. Keep a single preceding log for diagnosis.
 WIN32_FILE_ATTRIBUTE_DATA data{};
 if(diagnosticPath[0]&&GetFileAttributesExW(diagnosticPath,GetFileExInfoStandard,&data)&&(data.nFileSizeHigh||data.nFileSizeLow>512*1024)){
  try{const std::wstring old=std::wstring(diagnosticPath)+L".old";MoveFileExW(diagnosticPath,old.c_str(),MOVEFILE_REPLACE_EXISTING);}catch(...){}
 }
 log("application-start");
}
inline void intentionalExit() noexcept {
 if(stopEvent)SetEvent(stopEvent);
 log("intentional-exit");
}
inline void closeMonitor() noexcept {if(stopEvent){CloseHandle(stopEvent);stopEvent=nullptr;}}
inline bool parseHandle(const wchar_t* text,HANDLE& handle) noexcept {
 if(!text||!*text)return false;
 uintptr_t value=0;
 for(;*text;++text){if(*text<L'0'||*text>L'9')return false;const auto digit=static_cast<uintptr_t>(*text-L'0');if(value>(UINTPTR_MAX-digit)/10)return false;value=value*10+digit;}
 if(!value||value==UINTPTR_MAX)return false;
 handle=reinterpret_cast<HANDLE>(value);return true;
}
inline bool sameExecutable(HANDLE process) noexcept {
 wchar_t path[32768]{};DWORD size=ARRAYSIZE(path);
 return executablePath[0]&&QueryFullProcessImageNameW(process,0,path,&size)&&CompareStringOrdinal(path,static_cast<int>(size),executablePath,static_cast<int>(wcslen(executablePath)),TRUE)==CSTR_EQUAL;
}
inline bool launchRecovery() {
 if(!executablePath[0])return false;
 std::wstring command=L"\""+std::wstring(executablePath)+L"\" --recover";
 STARTUPINFOW start{};start.cb=sizeof start;PROCESS_INFORMATION child{};
 if(!CreateProcessW(executablePath,command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&child))return false;
 CloseHandle(child.hThread);CloseHandle(child.hProcess);return true;
}
// Runs in a separate instance with only the parent's wait/query handle and a
// stop event. It never injects code, manipulates other apps or forces a hung
// parent to terminate. A recovered instance is monitored but not restarted.
inline int monitor(const wchar_t* processArg,const wchar_t* stopArg,bool alreadyRecovered) {
 HANDLE process{},stop{};
 if(!parseHandle(processArg,process)||!parseHandle(stopArg,stop)||process==stop)return ERROR_INVALID_PARAMETER;
 const DWORD pid=GetProcessId(process);
 if(!pid||pid==GetCurrentProcessId()||!sameExecutable(process)){log("monitor-parent-validation-failed",GetLastError());return ERROR_INVALID_PARAMETER;}
 const uint64_t started=GetTickCount64();
 const HANDLE handles[]={stop,process};bool reportedHang=false;
 for(;;){
  const DWORD result=WaitForMultipleObjects(ARRAYSIZE(handles),handles,FALSE,20000);
  if(result==WAIT_OBJECT_0)break;
  if(result==WAIT_OBJECT_0+1){
   DWORD exitCode{};GetExitCodeProcess(process,&exitCode);
   log("unexpected-process-exit",exitCode);
   if(recovery::shouldRestart(WaitForSingleObject(stop,0)==WAIT_OBJECT_0,GetSystemMetrics(SM_SHUTTINGDOWN)!=0,alreadyRecovered,GetTickCount64()-started)){
    const bool restarted=launchRecovery();log(restarted?"automatic-restart-requested":"automatic-restart-failed",restarted?0:GetLastError());
   }else log("automatic-restart-suppressed");
   break;
  }
  if(result!=WAIT_TIMEOUT){log("monitor-wait-failed",GetLastError());break;}
  HWND window=FindWindowW(L"miniWindowManager.Main",nullptr);DWORD owner{};
  if(window)GetWindowThreadProcessId(window,&owner);
  DWORD_PTR reply{};
  const bool responsive=window&&owner==pid&&SendMessageTimeoutW(window,WM_NULL,0,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,1500,&reply)!=0;
  if(!responsive&&!reportedHang)log("main-window-unresponsive");
  if(responsive&&reportedHang)log("main-window-responsive-again");
  reportedHang=!responsive;
 }
 CloseHandle(stop);CloseHandle(process);return 0;
}
inline void startMonitor(bool alreadyRecovered){
 if(!executablePath[0]||stopEvent)return;
 SECURITY_ATTRIBUTES security{sizeof security,nullptr,TRUE};
 HANDLE event=CreateEventW(&security,TRUE,FALSE,nullptr),process{};
 if(!event||!DuplicateHandle(GetCurrentProcess(),GetCurrentProcess(),GetCurrentProcess(),&process,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,TRUE,0)){
  const DWORD error=GetLastError();if(event)CloseHandle(event);log("monitor-handles-failed",error);return;
 }
 // Pass only these two handles, not any unrelated inheritable app handles.
 SIZE_T bytes{};InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
 bool launched=false;DWORD error=ERROR_NOT_ENOUGH_MEMORY;
 try{
  std::vector<unsigned char> storage(bytes);
  auto* attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if(bytes&&InitializeProcThreadAttributeList(attributes,1,0,&bytes)){
   struct Cleanup {LPPROC_THREAD_ATTRIBUTE_LIST value;~Cleanup(){DeleteProcThreadAttributeList(value);}} cleanup{attributes};
   HANDLE handles[]={process,event};
   if(UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof handles,nullptr,nullptr)){
    std::wstring command=L"\""+std::wstring(executablePath)+L"\" --recovery-watch "+std::to_wstring(reinterpret_cast<uintptr_t>(process))+L" "+std::to_wstring(reinterpret_cast<uintptr_t>(event))+(alreadyRecovered?L" 1":L" 0");
    STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof start;start.lpAttributeList=attributes;PROCESS_INFORMATION child{};
    if(CreateProcessW(executablePath,command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,nullptr,&start.StartupInfo,&child)){
     CloseHandle(child.hThread);CloseHandle(child.hProcess);launched=true;
    }else error=GetLastError();
   }else error=GetLastError();
  }else error=GetLastError();
 }catch(...){}
 CloseHandle(process);
 if(launched){SetHandleInformation(event,HANDLE_FLAG_INHERIT,0);stopEvent=event;log("monitor-started");}
 else{CloseHandle(event);log("monitor-start-failed",error);}
}
}
