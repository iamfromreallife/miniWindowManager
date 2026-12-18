#pragma once
#include <cstdint>
#include <string_view>

namespace mwm::trayMenu {
inline constexpr char optionKey[]="excludeTrayMenus";

struct Box { std::int64_t left,top,right,bottom; };
constexpr bool valid(Box r) noexcept {return r.left<r.right&&r.top<r.bottom;}
constexpr bool contains(Box r,std::int64_t x,std::int64_t y) noexcept {
    return x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom;
}
constexpr bool nearby(Box a,Box b,int gap) noexcept {
    return valid(a)&&valid(b)&&a.right+gap>=b.left&&b.right+gap>=a.left&&
           a.bottom+gap>=b.top&&b.bottom+gap>=a.top;
}

// Do not exempt a normal application window merely because a tray icon opened it.
constexpr bool candidate(std::wstring_view cls,bool popup,bool framed,bool appWindow,
                         bool transient) noexcept {
    return cls!=L"#32770"&&!framed&&!appWindow&&(popup||transient);
}
constexpr bool overflow(std::wstring_view cls) noexcept {
    return cls==L"NotifyIconOverflowWindow"||cls==L"TopLevelWindowForOverflowXamlIsland";
}
// The pointer can already be in the menu when the asynchronous host sees it.
// Geometry alone is weaker evidence and requires a transient window style.
constexpr bool anchored(Box menu,Box tray,int gap,bool popupEvidence,bool pointerInTray) noexcept {
    if(!valid(tray))return false;
    if(pointerInTray)return true;
    return popupEvidence&&nearby(menu,tray,gap);
}
}
