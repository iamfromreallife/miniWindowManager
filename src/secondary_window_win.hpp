#pragma once
#include "secondary_window.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace mwm::matching {
inline bool isSecondaryWindow(HWND window,LONG_PTR ex,HWND creationOwner=nullptr) noexcept {
 const auto root=GetAncestor(window,GA_ROOTOWNER);
 return secondaryWindow(creationOwner||GetWindow(window,GW_OWNER),root&&root!=window,
  (ex&WS_EX_TOOLWINDOW)!=0,(ex&WS_EX_APPWINDOW)!=0,(ex&WS_EX_NOACTIVATE)!=0);
}
inline bool isSecondaryWindow(HWND window) noexcept {
 return isSecondaryWindow(window,GetWindowLongPtrW(window,GWL_EXSTYLE));
}
}
