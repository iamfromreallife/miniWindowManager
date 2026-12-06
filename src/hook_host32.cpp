#include "hook_runtime.hpp"
#include <cwchar>

using namespace mwm::pre;
int wmain(int argc,wchar_t** argv){
    if(argc!=2)return ERROR_INVALID_PARAMETER;
    wchar_t* end=nullptr;
    const DWORD pid=std::wcstoul(argv[1],&end,10);
    if(!pid||*end)return ERROR_INVALID_PARAMETER;
    HANDLE parent=OpenProcess(SYNCHRONIZE,FALSE,pid);
    if(!parent)return static_cast<int>(GetLastError());
    HANDLE stop=OpenEventW(SYNCHRONIZE,FALSE,hookStopName(pid).c_str());
    if(!stop){auto error=GetLastError();CloseHandle(parent);return static_cast<int>(error);}
    wchar_t executable[32768]{};
    const auto length=GetModuleFileNameW(nullptr,executable,static_cast<DWORD>(std::size(executable)));
    if(!length||length>=std::size(executable)){CloseHandle(stop);CloseHandle(parent);return ERROR_BAD_EXE_FORMAT;}

    MSG message{};
    PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE);
    RuntimeHooks hooks;
    try {hooks=installRuntimeHooks(std::filesystem::path(executable).parent_path()/hookImageName);}
    catch(const std::exception&){CloseHandle(stop);CloseHandle(parent);return ERROR_GEN_FAILURE;}
    if(hooks.complete()){
        const HANDLE signals[]={parent,stop};
        bool running=true;
        while(running&&MsgWaitForMultipleObjectsEx(2,signals,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0+2){
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
                if(message.message==WM_QUIT){running=false;break;}
                TranslateMessage(&message);DispatchMessageW(&message);
            }
        }
    }
    if(hooks.messages)UnhookWindowsHookEx(hooks.messages);
    if(hooks.cbt)UnhookWindowsHookEx(hooks.cbt);
    // Let process exit release the local image once hook dispatch has stopped.
    CloseHandle(stop);CloseHandle(parent);
    return static_cast<int>(hooks.error);
}
