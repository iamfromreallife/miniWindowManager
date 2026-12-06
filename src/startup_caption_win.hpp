#pragma once
#include <windows.h>
#include <string_view>
namespace mwm::startup {
// This query is used only for the narrow WinUI/negative-caption/first-one
// startup case. Never dispatch WM_GETTEXT to a foreign GUI thread or to
// application code in the injected process. No window is hidden or delayed.
template<class Matcher>
bool hasHiddenCaptionPeer(HWND window,DWORD pid,Matcher matchesCaption){
    if(!pid)return false;
    struct Search {
        HWND target; DWORD pid; const Matcher* matches; bool found=false;
        static BOOL CALLBACK visit(HWND peer,LPARAM data){
            auto& search=*reinterpret_cast<Search*>(data);
            if(peer==search.target||IsWindowVisible(peer)||IsIconic(peer))return TRUE;
            DWORD owner=0;
            if(!GetWindowThreadProcessId(peer,&owner)||owner!=search.pid)return TRUE;
            wchar_t cls[64]{};
            if(!GetClassNameW(peer,cls,64)||std::wstring_view(cls)!=L"WinUIDesktopWin32WindowClass")return TRUE;
            wchar_t caption[2048]{};
            using ReadCaption=int(WINAPI*)(HWND,LPWSTR,int);
            static const auto read=reinterpret_cast<ReadCaption>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"InternalGetWindowText"));
            int n=read?read(peer,caption,2048):owner!=GetCurrentProcessId()?GetWindowTextW(peer,caption,2048):0;
            if(n<=0||n>=2047||IsWindowVisible(peer))return TRUE;
            if(!(*search.matches)(caption))return TRUE;
            search.found=true;return FALSE;
        }
    } search{window,pid,&matchesCaption};
    EnumWindows(&Search::visit,reinterpret_cast<LPARAM>(&search));
    return search.found;
}
}
