#pragma once
#include "tray_menu.hpp"
#include <windows.h>
#include <initializer_list>

namespace mwm::trayMenu {
// An HWND property follows the popup through retries, not the entire process.
// A freshly allocated window reusing the numeric handle has no such property.
inline constexpr wchar_t marker[]=L"miniWindowManager.TrayMenu.v1";
inline bool marked(HWND h) noexcept {return h&&GetPropW(h,marker)!=nullptr;}
inline void clear(HWND h) noexcept {if(marked(h))RemovePropW(h,marker);}

inline bool atTray(HWND h,Box menu,bool transient,bool targetThread,bool opening) noexcept {
    POINT cursor{};
    const bool haveCursor=opening&&GetCursorPos(&cursor)!=FALSE;
    // GetMessagePos belongs to the calling queue. Only the in-process placement
    // hook can use the position of the app's original tray callback.
    const bool recent=opening&&targetThread&&GetTickCount()-static_cast<DWORD>(GetMessageTime())<1500;
    const DWORD pos=recent?GetMessagePos():0;
    const UINT dpi=GetDpiForWindow(h);
    const int gap=MulDiv(24,dpi?static_cast<int>(dpi):96,96);
    const bool pointerInMenu=haveCursor&&contains(menu,cursor.x,cursor.y);
    if(!transient&&!opening)return false;
    const auto at=[&](HWND area,bool allowGeometry){
        RECT r{};
        if(!area||!IsWindowVisible(area)||!GetWindowRect(area,&r))return false;
        const Box bounds{r.left,r.top,r.right,r.bottom};
        const bool pointer=(haveCursor&&contains(bounds,cursor.x,cursor.y))||
            (recent&&contains(bounds,static_cast<short>(LOWORD(pos)),static_cast<short>(HIWORD(pos))));
        return anchored(menu,bounds,gap,(transient||pointerInMenu)&&allowGeometry,pointer);
    };
    if(at(FindWindowW(L"NotifyIconOverflowWindow",nullptr),true)||
       at(FindWindowW(L"TopLevelWindowForOverflowXamlIsland",nullptr),true))return true;
    for(const auto* name:{L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd"}){
        HWND bar=nullptr;
        for(int i=0;i<16;++i){
            bar=FindWindowExW(nullptr,bar,name,nullptr);
            if(!bar)break;
            HWND area=FindWindowExW(bar,nullptr,L"TrayNotifyWnd",nullptr);
            // On XAML taskbars without a separate notification HWND, require
            // pointer evidence. Merely touching the taskbar is insufficient.
            if(at(area?area:bar,area!=nullptr))return true;
        }
    }
    return false;
}

inline bool excluded(HWND h,std::wstring_view cls,const CREATESTRUCTW* proposal=nullptr,bool opening=false) noexcept {
    if(overflow(cls)||cls==L"#32768")return true;
    const DWORD style=proposal?static_cast<DWORD>(proposal->style):static_cast<DWORD>(GetWindowLongPtrW(h,GWL_STYLE));
    if(style&WS_CHILD)return false;
    const bool framed=(style&WS_CAPTION)==WS_CAPTION||(style&(WS_SYSMENU|WS_THICKFRAME))!=0;
    if(framed)return false;
    const DWORD ex=proposal?proposal->dwExStyle:static_cast<DWORD>(GetWindowLongPtrW(h,GWL_EXSTYLE));
    const bool transient=(ex&(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_TOPMOST))!=0;
    if(!candidate(cls,(style&WS_POPUP)!=0,framed,(ex&WS_EX_APPWINDOW)!=0,transient))return false;
    if(marked(h))return true;
    const HWND owner=proposal&&proposal->hwndParent?proposal->hwndParent:GetWindow(h,GW_OWNER);
    if(!marked(owner)){
        Box menu{};
        if(proposal){
            menu.left=proposal->x;menu.top=proposal->y;
            menu.right=menu.left+proposal->cx;menu.bottom=menu.top+proposal->cy;
        }else{
            RECT r{};if(GetWindowRect(h,&r))menu={r.left,r.top,r.right,r.bottom};
        }
        if(!atTray(h,menu,transient,proposal!=nullptr,opening))return false;
    }
    SetPropW(h,marker,reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1)));
    return true;
}
}
