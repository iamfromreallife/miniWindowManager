#include "win.hpp"
#include "windows_startup.hpp"
#include <taskschd.h>
#include <sddl.h>

namespace mwm {
namespace {
using Microsoft::WRL::ComPtr;
struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* source):value(SysAllocString(source)){}
    ~Bstr(){SysFreeString(value);}
    operator BSTR() const{return value;}
};
std::wstring taskName(const std::wstring& sid){return L"miniWindowManager - "+sid;}

HRESULT openTaskFolder(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& folder){
    auto hr=CoCreateInstance(CLSID_TaskScheduler,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&service));
    if(FAILED(hr))return hr;
    const VARIANT empty{};
    if(FAILED(hr=service->Connect(empty,empty,empty,empty)))return hr;
    return service->GetFolder(Bstr(L"\\"),&folder);
}
bool taskMissing(HRESULT hr){
    return hr==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)||hr==HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND);
}
}

bool elevated(){
    HANDLE token{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
    TOKEN_ELEVATION info{};
    DWORD size{};
    const bool result=GetTokenInformation(token,TokenElevation,&info,sizeof info,&size)&&info.TokenIsElevated;
    CloseHandle(token);
    return result;
}

bool canElevate(){
    if(elevated())return true;
    HANDLE token{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
    TOKEN_ELEVATION_TYPE type{};
    DWORD size{};
    const bool result=GetTokenInformation(token,TokenElevationType,&type,sizeof type,&size)&&type==TokenElevationTypeLimited;
    CloseHandle(token);
    return result;
}

std::wstring currentUserSid(){
    HANDLE token{};
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return {};
    DWORD size{};
    GetTokenInformation(token,TokenUser,nullptr,0,&size);
    std::vector<BYTE> buffer(size);
    const bool read=size&&GetTokenInformation(token,TokenUser,buffer.data(),size,&size);
    CloseHandle(token);
    if(!read)return {};
    LPWSTR sid{};
    if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid,&sid))return {};
    std::wstring result(sid);
    LocalFree(sid);
    return result;
}

HRESULT startupTaskState(bool& enabled){
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    auto hr=openTaskFolder(service,folder);
    if(FAILED(hr))return hr;
    const auto sid=currentUserSid();
    if(sid.empty())return E_ACCESSDENIED;
    ComPtr<IRegisteredTask> task;
    hr=folder->GetTask(Bstr(taskName(sid).c_str()),&task);
    if(taskMissing(hr)){enabled=false;return S_OK;}
    if(FAILED(hr))return hr;
    VARIANT_BOOL value{};
    hr=task->get_Enabled(&value);
    if(SUCCEEDED(hr))enabled=value==VARIANT_TRUE;
    return hr;
}

HRESULT writeStartupTask(bool enabled,bool admin){
    const auto sid=currentUserSid();
    if(sid.empty())return E_ACCESSDENIED;
    if(enabled&&admin&&!elevated())return HRESULT_FROM_WIN32(ERROR_ELEVATION_REQUIRED);
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    auto hr=openTaskFolder(service,folder);
    if(FAILED(hr))return hr;
    const Bstr name(taskName(sid).c_str());
    if(!enabled){
        hr=folder->DeleteTask(name,0);
        return taskMissing(hr)?S_OK:hr;
    }

    ComPtr<ITaskDefinition> definition;
    ComPtr<IPrincipal> principal;
    ComPtr<ITaskSettings> settings;
    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger> trigger;
    ComPtr<ILogonTrigger> logon;
    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    const Bstr user(sid.c_str());
    if(FAILED(hr=service->NewTask(0,&definition))||
       FAILED(hr=definition->get_Principal(&principal))||
       FAILED(hr=principal->put_UserId(user))||
       FAILED(hr=principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN))||
       FAILED(hr=principal->put_RunLevel(admin?TASK_RUNLEVEL_HIGHEST:TASK_RUNLEVEL_LUA))||
       FAILED(hr=definition->get_Settings(&settings))||
       FAILED(hr=settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE))||
       FAILED(hr=settings->put_StopIfGoingOnBatteries(VARIANT_FALSE))||
       FAILED(hr=settings->put_ExecutionTimeLimit(Bstr(L"PT0S")))||
       FAILED(hr=definition->get_Triggers(&triggers))||
       FAILED(hr=triggers->Create(TASK_TRIGGER_LOGON,&trigger))||
       FAILED(hr=trigger.As(&logon))||
       FAILED(hr=logon->put_UserId(user))||
       FAILED(hr=definition->get_Actions(&actions))||
       FAILED(hr=actions->Create(TASK_ACTION_EXEC,&action))||
       FAILED(hr=action.As(&exec)))return hr;

    std::wstring executable(32768,L'\0');
    const DWORD fileLength=GetModuleFileNameW(nullptr,executable.data(),static_cast<DWORD>(executable.size()));
    if(!fileLength||fileLength>=executable.size())return E_FAIL;
    executable.resize(fileLength);
    const auto dir=std::filesystem::path(executable).parent_path();
    if(FAILED(hr=exec->put_Path(Bstr(executable.c_str())))||
       FAILED(hr=exec->put_Arguments(Bstr(L"--startup")))||
       FAILED(hr=exec->put_WorkingDirectory(Bstr(dir.c_str()))))return hr;

    VARIANT account{},empty{};
    account.vt=VT_BSTR;
    account.bstrVal=user.value;
    ComPtr<IRegisteredTask> task;
    // Updating one stable per-user name replaces its definition without a gap or duplicate.
    return folder->RegisterTaskDefinition(name,definition.Get(),TASK_CREATE_OR_UPDATE,
                                          account,empty,TASK_LOGON_INTERACTIVE_TOKEN,empty,&task);
}

bool launchElevated(HWND owner,const wchar_t* arguments,HANDLE* process){
    std::wstring exe(32768,L'\0');
    const auto length=GetModuleFileNameW(nullptr,exe.data(),static_cast<DWORD>(exe.size()));
    if(!length||length>=exe.size())return false;
    exe.resize(length);
    SHELLEXECUTEINFOW launch{sizeof launch};
    launch.fMask=SEE_MASK_FLAG_NO_UI|(process?SEE_MASK_NOCLOSEPROCESS:0);
    launch.hwnd=owner;
    launch.lpVerb=L"runas";
    launch.lpFile=exe.c_str();
    launch.lpParameters=arguments;
    launch.nShow=process?SW_HIDE:SW_SHOWNORMAL;
    if(!ShellExecuteExW(&launch))return false;
    if(process)*process=launch.hProcess;
    return true;
}

HRESULT configureStartupTask(HWND owner,bool enabled,bool admin){
    const auto hr=writeStartupTask(enabled,admin);
    if(elevated()||(hr!=E_ACCESSDENIED&&hr!=HRESULT_FROM_WIN32(ERROR_ELEVATION_REQUIRED)))return hr;
    const auto arguments=std::wstring(L"--set-startup-task ")+(enabled?L"1 ":L"0 ")+(admin?L"1 ":L"0 ")+currentUserSid();
    HANDLE process{};
    if(!launchElevated(owner,arguments.c_str(),&process))return HRESULT_FROM_WIN32(GetLastError());
    if(!process)return E_FAIL;
    DWORD result=static_cast<DWORD>(E_FAIL);
    if(WaitForSingleObject(process,INFINITE)==WAIT_OBJECT_0)GetExitCodeProcess(process,&result);
    CloseHandle(process);
    return static_cast<HRESULT>(result);
}
}
