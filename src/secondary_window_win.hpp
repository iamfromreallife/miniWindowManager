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

inline Role windowRole(HWND h,std::wstring_view cls,LONG_PTR ex,HWND creationOwner=nullptr) noexcept {
    if(pickerClass(cls))return Role::Picker;
    if(cls==L"#32770")return Role::Dialog;
    const HWND owner=creationOwner?creationOwner:GetWindow(h,GW_OWNER);
    if(owner){
        wchar_t ownerClass[256]{};
        if(GetClassNameW(owner,ownerClass,256)>0&&cls==ownerClass&&!(ex&WS_EX_APPWINDOW))
            return Role::SharedClass;
    }
    return isSecondaryWindow(h,ex,creationOwner)?Role::Secondary:Role::Main;
}
// Inspect class names only, after controls exist. No messages to a foreign
// window procedure, no file names, no localized dialog captions.
struct PickerProbe {
    int remaining=96;
    bool shellView{},navigation{},fileName{},tree{};
    bool found() const noexcept {return pickerControls(shellView,navigation,fileName,tree);}
    static BOOL CALLBACK visit(HWND child,LPARAM data){
        auto& p=*reinterpret_cast<PickerProbe*>(data);
        wchar_t name[128]{};
        GetClassNameW(child,name,128);
        const std::wstring_view c(name);
        p.shellView|=c==L"SHELLDLL_DefView"||c==L"DUIViewWndClassName";
        p.navigation|=c==L"DirectUIHWND"||c==L"Breadcrumb Parent"||c==L"ComboBoxEx32";
        p.fileName|=c==L"Edit"||c==L"ComboBox";
        p.tree|=c==L"SysTreeView32";
        return !p.found()&&--p.remaining>0;
    }
};
inline bool pickerProcess(std::wstring_view path) noexcept {
    const auto exe=path.substr(path.find_last_of(L"\\/")+1);
    constexpr std::wstring_view name=L"PickerHost.exe";
    return exe.size()==name.size()&&CompareStringOrdinal(exe.data(),static_cast<int>(exe.size()),name.data(),static_cast<int>(name.size()),TRUE)==CSTR_EQUAL;
}
inline Role inspectRole(HWND h,std::wstring_view cls,std::wstring_view path){
    auto role=windowRole(h,cls,GetWindowLongPtrW(h,GWL_EXSTYLE));
    if(pickerProcess(path))return Role::Picker;
    if(role!=Role::Main&&role!=Role::SharedClass&&role!=Role::Picker&&IsWindowVisible(h)){
        PickerProbe probe;
        EnumChildWindows(h,PickerProbe::visit,reinterpret_cast<LPARAM>(&probe));
        if(probe.found())return Role::Picker;
    }
    return role;
}
}
