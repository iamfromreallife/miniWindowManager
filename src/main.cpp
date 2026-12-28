#include "win.hpp"
#include "display_targets.hpp"
#include "profile_resolution.hpp"
#include "placement_shared.hpp"
#include "../resources/profile_settings.h"
#include "localization.hpp"
#include "ui_theme.hpp"
#include "rule_icons.hpp"
#include "rule_categories.hpp"
#include "category_folder_icon.hpp"
#include "header_glyph_aa.hpp"
#include "windows_startup.hpp"
#include "runtime_recovery.hpp"
#include <windowsx.h>
#include <dbt.h>
#include <functional>
#include <fstream>
#include <sstream>
#include <memory>
#include <iomanip>
#include <cwchar>
#include <cstring>
#include <iterator>
#include <algorithm>
#include <cwctype>
#include <cstdlib>
#include <uxtheme.h>
#include <commctrl.h>
#include <limits>
#include <cmath>
#include <numeric>
#include <optional>
using namespace mwm;
namespace {
constexpr UINT TRAY=WM_APP+10, INSTANCE=WM_APP+11;
constexpr int HK_OPEN=1,HK_CAPTURE=2,HK_RESTORE=4,HK_PAUSE=5;
constexpr int IDC_SEARCH=201, IDC_NEW_RULE=202, IDC_TABS=203, IDC_SETTINGS=204, IDC_RULES=205;
constexpr UINT UI_REFRESH=WM_APP+90, PROFILE_EDIT_DONE=WM_APP+91, COLUMN_RESIZE_DONE=WM_APP+92, SCREEN_CAPTURE=WM_APP+93;
constexpr UINT RULE_ICONS_READY=WM_APP+94;
constexpr UINT COLUMN_ORDER_CHANGED=WM_APP+95;
constexpr UINT_PTR RULE_FLASH_TIMER=2;
constexpr UINT_PTR RULE_DRAG_TIMER=3;
constexpr UINT_PTR TRAY_HEALTH_TIMER=4;
constexpr UINT_PTR DISPLAY_SETTLE_TIMER=5;
constexpr GUID monitorDeviceInterfaceGuid{0xe6f07b5f,0xee97,0x4a90,{0xb0,0x76,0x33,0xf5,0x7b,0xf4,0xea,0xa7}};
constexpr UINT flashInterval=160;
LRESULT CALLBACK profileEditProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
LRESULT CALLBACK ruleRenameProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
constexpr int IDC_PROFILE_MORE=206, PROFILE_FIRST=1000, PROFILE_LIMIT=60000;
constexpr wchar_t appVersion[]=L"v0.2.0.1";

HWND screenCaptureHost{};
bool printScreenHeld=false;
DWORD WINAPI shutdownDeadline(void*){
    Sleep(5000);
    TerminateProcess(GetCurrentProcess(),ERROR_TIMEOUT);
    return 0;
}

LRESULT CALLBACK screenCaptureKey(int code,WPARAM message,LPARAM data){
    if(code==HC_ACTION&&reinterpret_cast<const KBDLLHOOKSTRUCT*>(data)->vkCode==VK_SNAPSHOT){
        if(printScreenHeld){
            if(message==WM_KEYUP||message==WM_SYSKEYUP)printScreenHeld=false;
            return 1;
        }
        if(message==WM_KEYDOWN&&screenCaptureHost){
            DWORD foregroundPid{};
            const HWND foreground=GetForegroundWindow();
            GetWindowThreadProcessId(foreground,&foregroundPid);
            if(foregroundPid==GetCurrentProcessId()&&GetAsyncKeyState(VK_CONTROL)>=0&&GetAsyncKeyState(VK_SHIFT)>=0&&
               GetAsyncKeyState(VK_MENU)>=0&&GetAsyncKeyState(VK_LWIN)>=0&&GetAsyncKeyState(VK_RWIN)>=0&&
               PostMessageW(screenCaptureHost,SCREEN_CAPTURE,reinterpret_cast<WPARAM>(foreground),0)){
                printScreenHeld=true;
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr,code,message,data);
}
bool copyScreenToClipboard(HWND owner){
    const int width=GetSystemMetrics(SM_CXVIRTUALSCREEN),height=GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if(width<=0||height<=0)return false;
    HDC screen=GetDC(nullptr);
    if(!screen)return false;
    HDC buffer=CreateCompatibleDC(screen);
    HBITMAP image=CreateCompatibleBitmap(screen,width,height);
    bool copied=false;
    if(buffer&&image){
        auto old=SelectObject(buffer,image);
        copied=BitBlt(buffer,0,0,width,height,screen,GetSystemMetrics(SM_XVIRTUALSCREEN),
                      GetSystemMetrics(SM_YVIRTUALSCREEN),SRCCOPY|CAPTUREBLT)!=FALSE;
        SelectObject(buffer,old);
    }
    if(buffer)DeleteDC(buffer);
    ReleaseDC(nullptr,screen);
    bool saved=false;
    if(copied&&OpenClipboard(owner)){
        saved=EmptyClipboard()&&SetClipboardData(CF_BITMAP,image);
        CloseClipboard();
    }
    if(image&&!saved)DeleteObject(image);
    return saved;
}

HICON loadTrayGlyph(HINSTANCE instance,int resource){
    constexpr int sourceSize=64;
    const int size=std::clamp(GetSystemMetrics(SM_CXSMICON),16,64);
    const auto source=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(resource),IMAGE_ICON,sourceSize,sourceSize,LR_DEFAULTCOLOR));
    if(!source)return nullptr;
    auto bitmap=[](int width,DWORD*& pixels){
        BITMAPINFO info{};auto& hdr=info.bmiHeader;
        hdr.biSize=sizeof hdr;hdr.biWidth=width;hdr.biHeight=-width;hdr.biPlanes=1;hdr.biBitCount=32;hdr.biCompression=BI_RGB;
        void* data=nullptr;
        auto dib=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&data,nullptr,0);
        pixels=static_cast<DWORD*>(data);return dib;
    };
    DWORD *sourcePixels=nullptr,*resultPixels=nullptr;
    auto dc=CreateCompatibleDC(nullptr);
    auto image=bitmap(sourceSize,sourcePixels),result=bitmap(size,resultPixels);
    auto mask=CreateBitmap(size,size,1,1,nullptr);
    HICON icon=nullptr;
    if(dc&&image&&result&&mask){
        ZeroMemory(sourcePixels,sourceSize*sourceSize*sizeof(DWORD));
        auto old=SelectObject(dc,image);
        DrawIconEx(dc,0,0,source,sourceSize,sourceSize,0,nullptr,DI_NORMAL);
        SelectObject(dc,old);GdiFlush();
        int left=sourceSize,top=sourceSize,right=0,bottom=0;
        for(int y=0;y<sourceSize;++y)for(int x=0;x<sourceSize;++x)
            if((sourcePixels[y*sourceSize+x]>>24)>8){left=std::min(left,x);top=std::min(top,y);right=std::max(right,x+1);bottom=std::max(bottom,y+1);}
        if(right>left&&bottom>top){
            const int extent=std::max(right-left,bottom-top);
            const int available=size-2;
            const int width=std::max(1,MulDiv(right-left,available,extent)),height=std::max(1,MulDiv(bottom-top,available,extent));
            const int offsetX=(size-width)/2,offsetY=(size-height)/2;
            ZeroMemory(resultPixels,size*size*sizeof(DWORD));
            // Average source pixels to keep the small tray glyph antialiased.
            for(int y=0;y<height;++y)for(int x=0;x<width;++x){
                DWORD output=0;
                for(int channel=0;channel<32;channel+=8){
                    unsigned sum=0;
                    for(int sy=0;sy<4;++sy)for(int sx=0;sx<4;++sx){
                        const int px=left+(x*8+sx*2+1)*(right-left)/(width*8);
                        const int py=top+(y*8+sy*2+1)*(bottom-top)/(height*8);
                        sum+=(sourcePixels[py*sourceSize+px]>>channel)&255;
                    }
                    output|=((sum+8)/16)<<channel;
                }
                resultPixels[(y+offsetY)*size+x+offsetX]=output;
            }
            old=SelectObject(dc,mask);PatBlt(dc,0,0,size,size,BLACKNESS);SelectObject(dc,old);
            ICONINFO info{TRUE,0,0,mask,result};icon=CreateIconIndirect(&info);
        }
    }
    if(mask)DeleteObject(mask);if(result)DeleteObject(result);if(image)DeleteObject(image);if(dc)DeleteDC(dc);
    if(icon){DestroyIcon(source);return icon;}
    // Keep the original icon if drawing the scaled glyph is unavailable.
    return source;
}
constexpr wchar_t settingsClass[]=L"miniWindowManager.Settings";
constexpr int SETTINGS_THEME=30;
constexpr int SETTINGS_STARTUP=31, SETTINGS_ADMIN=32, SETTINGS_LANGUAGE=33, SETTINGS_OPEN_HOTKEY=34;
constexpr int SETTINGS_EXCLUSIONS=35, SETTINGS_ADD_EXCLUSION=36, SETTINGS_REMOVE_EXCLUSION=37;
constexpr int SETTINGS_TRAY_MENUS=38;
constexpr int settingsContentWidth=420,settingsContentHeight=392;
constexpr int previousSettingsContentHeight=364;
constexpr int previousSettingsContentWidth=516;
// The same minimum is used for interactive resizing and saved placement.
// A short monitor is the only reason to retain vertical scrolling.
SIZE settingsMinimum(HWND window,UINT dpi){
    if(!dpi)dpi=96;
    RECT r{0,0,MulDiv(settingsContentWidth,dpi,96),MulDiv(settingsContentHeight,dpi,96)};
    const DWORD style=static_cast<DWORD>(GetWindowLongPtrW(window,GWL_STYLE))&~WS_VSCROLL;
    AdjustWindowRectExForDpi(&r,style,FALSE,static_cast<DWORD>(GetWindowLongPtrW(window,GWL_EXSTYLE)),dpi);
    SIZE result{r.right-r.left,r.bottom-r.top};
    MONITORINFO mi{sizeof mi};
    if(GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi)){
        const LONG workHeight=mi.rcWork.bottom-mi.rcWork.top;
        if(workHeight<result.cy){
            result.cy=workHeight;
            result.cx+=GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
        }
        result.cx=std::min(result.cx,mi.rcWork.right-mi.rcWork.left);
    }
    return result;
}
LRESULT CALLBACK settingsProc(HWND,UINT,WPARAM,LPARAM);

struct Editor {
    HWND hwnd{},edit{};
    std::wstring title,text;
    bool saved=false,singleLine=false;
    HWND owner{};
    HFONT font{};
    ~Editor(){if(font)DeleteObject(font);}
};

LRESULT CALLBACK editorProc(HWND h,UINT m,WPARAM w,LPARAM l){
    auto* e=(Editor*)GetWindowLongPtrW(h,GWLP_USERDATA);
    switch(m){
    case WM_NCCREATE:
        e=(Editor*)((CREATESTRUCTW*)l)->lpCreateParams;
        SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)e);
        e->hwnd=h;
        return DefWindowProcW(h,m,w,l);
    case WM_CREATE:{
        themeFrame(h);
        e->edit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",e->text.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL|(e->singleLine?0:(ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL|WS_HSCROLL)),0,0,0,0,h,(HMENU)100,GetModuleHandleW(nullptr),nullptr);
        e->font=uiFont(GetDpiForWindow(h));
        auto font=e->font;
        SendMessageW(e->edit,WM_SETFONT,(WPARAM)font,TRUE);
        for(int i=0;i<2;i++){
            auto b=CreateWindowW(L"BUTTON",i?tr(L"Cancel"):tr(L"Save"),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,0,0,0,0,h,(HMENU)(INT_PTR)(101+i),GetModuleHandleW(nullptr),nullptr);
            SendMessageW(b,WM_SETFONT,(WPARAM)font,TRUE);
        }
        themeChildren(h);SetFocus(e->edit);if(e->singleLine){SendMessageW(e->edit,EM_LIMITTEXT,128,0);SendMessageW(e->edit,EM_SETSEL,0,-1);}
        return 0;}
    case WM_SIZE:{
        int x=LOWORD(l),y=HIWORD(l);
        auto px=[&](int n){return MulDiv(n,GetDpiForWindow(h),96);};
        ChildLayout layout;
        const int editTop=px(8),editHeight=std::max(1,y-px(42));
        const int footerTop=editTop+editHeight,buttonHeight=px(24);
        // Centre within the actual space between the field and the client edge.
        const int buttonTop=footerTop+std::max(0,(y-footerTop-buttonHeight)/2);
        layout.add(e->edit,px(8),editTop,std::max(1,x-px(16)),editHeight);
        layout.add(GetDlgItem(h,101),x-px(168),buttonTop,px(76),buttonHeight);
        layout.add(GetDlgItem(h,102),x-px(84),buttonTop,px(76),buttonHeight);
        layout.apply();
        return 0;}
    case WM_SETTINGCHANGE:{auto old=e->font;e->font=uiFont(GetDpiForWindow(h));for(int id=100;id<=102;++id)SendMessageW(GetDlgItem(h,id),WM_SETFONT,(WPARAM)e->font,TRUE);if(old)DeleteObject(old);return 0;}
    case WM_DPICHANGED:{
        auto previous=e->font;
        e->font=uiFont(HIWORD(w));
        for(int id=100;id<=102;++id)SendMessageW(GetDlgItem(h,id),WM_SETFONT,(WPARAM)e->font,TRUE);
        if(previous)DeleteObject(previous);
        auto r=(RECT*)l;
        SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
        return 0;}
    case WM_ERASEBKGND:return themeBackground(h,w);
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:return themeControlColor(m,w,l);
    case WM_COMMAND:
        if(LOWORD(w)==101){
            int n=GetWindowTextLengthW(e->edit);
            if(n>1000000){themedMessage(h,tr(L"Input is too large."),tr(L"Editor"),MB_ICONWARNING);return 0;}
            e->text.resize(n+1);GetWindowTextW(e->edit,e->text.data(),n+1);e->text.resize(n);e->saved=true;EnableWindow(e->owner,TRUE);DestroyWindow(h);return 0;}
        if(LOWORD(w)==102){EnableWindow(e->owner,TRUE);DestroyWindow(h);return 0;}
        break;
    case WM_CLOSE:EnableWindow(e->owner,TRUE);DestroyWindow(h);return 0;
    case WM_NCDESTROY:e->hwnd=nullptr;break;
    }
    return DefWindowProcW(h,m,w,l);
}

bool editText(HWND parent,std::wstring title,std::wstring& text,bool singleLine=false){
    static bool registered=false;
    if(!registered){WNDCLASSW c{};c.lpfnWndProc=editorProc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"mwm.editor";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);registered=RegisterClassW(&c)!=0;if(!registered)return false;}
    Editor e;e.title=std::move(title);e.text=text;e.singleLine=singleLine;e.owner=parent;
    RECT r{};GetWindowRect(parent,&r);
    const UINT dpi=GetDpiForWindow(parent);RECT size{0,0,MulDiv(330,dpi,96),MulDiv(72,dpi,96)};
    const DWORD style=singleLine?WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN:WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN;
    AdjustWindowRectExForDpi(&size,style,FALSE,WS_EX_DLGMODALFRAME,dpi);
    HWND h=CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_COMPOSITED,L"mwm.editor",e.title.c_str(),style,r.left+40,r.top+35,singleLine?size.right-size.left:650,singleLine?size.bottom-size.top:560,parent,nullptr,GetModuleHandleW(nullptr),&e);
    if(!h)return false;
    EnableWindow(parent,FALSE);
    ShowWindow(h,appWindowShowMode(h,SW_SHOW));
    MSG msg{};
    while(e.hwnd){
        int rc=GetMessageW(&msg,nullptr,0,0);
        if(rc<=0){if(rc==0)PostQuitMessage((int)msg.wParam);break;}
        if(msg.message==WM_KEYDOWN&&GetAncestor(msg.hwnd,GA_ROOT)==h){
            if(msg.wParam==VK_ESCAPE){EnableWindow(parent,TRUE);DestroyWindow(h);continue;}
            if(singleLine&&msg.wParam==VK_RETURN&&msg.hwnd==e.edit){SendMessageW(h,WM_COMMAND,101,0);continue;}
        }
        if(!IsDialogMessageW(h,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);} }
    EnableWindow(parent,TRUE);SetForegroundWindow(parent);
    if(e.saved)text=e.text;
    return e.saved;
}

struct ProfileSettingsDraft {
    Fields options;
    Fields extra;
    std::vector<std::string> displayIds;
    std::vector<std::pair<int,int>> resolutions;
};

void readResolutionSelection(HWND window,ProfileSettingsDraft& draft){
    const auto d=SendDlgItemMessageW(window,IDC_PROFILE_RESOLUTION_DISPLAY,CB_GETCURSEL,0,0);
    if(d>=0&&static_cast<size_t>(d)<draft.displayIds.size())draft.options["trigger.resolutionDisplay"]=draft.displayIds[static_cast<size_t>(d)];
    const auto r=SendDlgItemMessageW(window,IDC_PROFILE_RESOLUTION_SIZE,CB_GETCURSEL,0,0);
    if(r>=0&&static_cast<size_t>(r)<draft.resolutions.size()){
        const auto [width,height]=draft.resolutions[static_cast<size_t>(r)];
        draft.options["trigger.resolutionWidth"]=std::to_string(width);
        draft.options["trigger.resolutionHeight"]=std::to_string(height);
    }
}
void enableResolutionControls(HWND window){
    const BOOL enabled=IsDlgButtonChecked(window,IDC_PROFILE_RESOLUTION_SWITCH)==BST_CHECKED;
    EnableWindow(GetDlgItem(window,IDC_PROFILE_RESOLUTION_DISPLAY),enabled);
    EnableWindow(GetDlgItem(window,IDC_PROFILE_RESOLUTION_SIZE),enabled);
}
void populateResolutionControls(HWND window,ProfileSettingsDraft& draft){
    const auto displays=physicalDisplays();
    const auto wanted=get(draft.options,"trigger.resolutionDisplay");
    auto combo=GetDlgItem(window,IDC_PROFILE_RESOLUTION_DISPLAY);
    SendMessageW(combo,CB_RESETCONTENT,0,0);draft.displayIds.clear();
    // No implicit selection if a saved target is disconnected.
    int selected=-1;
    for(const auto& d:displays){
        if(d.geometry.id==wanted)selected=static_cast<int>(draft.displayIds.size());
        draft.displayIds.push_back(d.geometry.id);
        auto label=d.name+L" ("+std::to_wstring(d.geometry.right-d.geometry.x)+L" × "+std::to_wstring(d.geometry.bottom-d.geometry.y)+L")";
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    if(!wanted.empty()&&selected<0){
        selected=static_cast<int>(draft.displayIds.size());draft.displayIds.push_back(wanted);
        auto label=wide(get(draft.options,"trigger.resolutionDisplayName"));
        if(!label.empty())label+=L" — ";label+=tr(L"Display unavailable");
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    if(selected<0&&!draft.displayIds.empty())selected=0;
    SendMessageW(combo,CB_SETCURSEL,selected,0);
    SendMessageW(combo,CB_SETDROPPEDWIDTH,440,0);
    const PhysicalDisplay* target=nullptr;
    if(selected>=0){for(const auto& d:displays)if(d.geometry.id==draft.displayIds[static_cast<size_t>(selected)]){target=&d;break;}}
    // Common desktop resolutions, including portrait and ultrawide sizes;
    // add the monitor's driver-reported modes and its current resolution.
    draft.resolutions={{800,600},{1024,768},{1152,864},{1280,720},{1280,800},{1280,1024},{1360,768},{1366,768},{1440,900},{1600,900},{1600,1200},{1680,1050},{1920,1080},{1920,1200},{2048,1152},{2160,1440},{2560,1080},{2560,1440},{2560,1600},{2880,1800},{3200,1800},{3440,1440},{3840,1600},{3840,2160},{4096,2160},{5120,1440},{5120,2160},{5120,2880},{7680,4320}};
    const auto landscape=draft.resolutions;
    for(const auto& [x,y]:landscape)if(x!=y)draft.resolutions.emplace_back(y,x);
    int currentWidth=1920,currentHeight=1080;
    if(target){
        currentWidth=target->geometry.right-target->geometry.x;currentHeight=target->geometry.bottom-target->geometry.y;
        draft.resolutions.emplace_back(currentWidth,currentHeight);
        MONITORINFOEXW mi{};mi.cbSize=sizeof mi;
        if(GetMonitorInfoW(target->monitor,reinterpret_cast<MONITORINFO*>(&mi))){
            for(DWORD i=0;i<4096;++i){DEVMODEW mode{};mode.dmSize=sizeof mode;
                if(!EnumDisplaySettingsW(mi.szDevice,i,&mode))break;
                if(mode.dmPelsWidth&&mode.dmPelsHeight&&mode.dmPelsWidth<=32768&&mode.dmPelsHeight<=32768)
                    draft.resolutions.emplace_back(static_cast<int>(mode.dmPelsWidth),static_cast<int>(mode.dmPelsHeight));
            }
        }
        draft.options["trigger.resolutionDisplayName"]=narrow(target->name);
    }
    const std::pair<int,int> wantedSize{num(draft.options,"trigger.resolutionWidth",currentWidth),num(draft.options,"trigger.resolutionHeight",currentHeight)};
    if(wantedSize.first>0&&wantedSize.second>0)draft.resolutions.push_back(wantedSize);
    std::sort(draft.resolutions.begin(),draft.resolutions.end());
    draft.resolutions.erase(std::unique(draft.resolutions.begin(),draft.resolutions.end()),draft.resolutions.end());
    combo=GetDlgItem(window,IDC_PROFILE_RESOLUTION_SIZE);SendMessageW(combo,CB_RESETCONTENT,0,0);selected=-1;
    for(size_t i=0;i<draft.resolutions.size();++i){const auto [x,y]=draft.resolutions[i];
        auto label=std::to_wstring(x)+L" × "+std::to_wstring(y);
        if(draft.resolutions[i]==wantedSize)selected=static_cast<int>(i);
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendMessageW(combo,CB_SETCURSEL,selected,0);SendMessageW(combo,CB_SETDROPPEDWIDTH,145,0);
    enableResolutionControls(window);
}

INT_PTR CALLBACK profileSettingsProc(HWND window,UINT message,WPARAM w,LPARAM l){
    struct Check {int id;const char* key;};
    constexpr Check checks[]={
        {IDC_PROFILE_APP_START,"trigger.appStart"},
        {IDC_PROFILE_LOGON,"trigger.logon"},{IDC_PROFILE_UNLOCK,"trigger.unlock"},
        {IDC_PROFILE_RESUME,"trigger.resume"},{IDC_PROFILE_DISPLAY_ON,"trigger.displayOn"},
        {IDC_PROFILE_WAIT_DISPLAYS,"trigger.waitDisplays"},{IDC_PROFILE_DISPLAY_CHANGE,"trigger.displayChange"},
        {IDC_PROFILE_RESOLUTION_SWITCH,"trigger.resolutionSwitch"},
    };
    if(message==WM_INITDIALOG){
        auto& draft=*reinterpret_cast<ProfileSettingsDraft*>(l);
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(&draft));
        const auto title=tr(L"Profile settings — ")+wide(get(draft.options,"szGenName","Profile"));
        SetWindowTextW(window,title.c_str());
        for(const auto& item:checks)CheckDlgButton(window,item.id,num(draft.options,item.key)?BST_CHECKED:BST_UNCHECKED);
        EnumChildWindows(window,[](HWND child,LPARAM)->BOOL{
            wchar_t label[256]{};
            if(GetWindowTextW(child,label,256))SetWindowTextW(child,tr(label));
            wchar_t cls[16]{};GetClassNameW(child,cls,16);
            // A group box is a background, not an overlay above its checkboxes.
            if(!wcscmp(cls,L"Button")&&(GetWindowLongPtrW(child,GWL_STYLE)&BS_TYPEMASK)==BS_GROUPBOX)
                SetWindowPos(child,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            return TRUE;
        },0);
        populateResolutionControls(window,draft);
        themeFrame(window);themeChildren(window);
        const auto mode=appWindowShowMode(window,SW_SHOW);
        if(mode!=SW_SHOW)ShowWindow(window,mode);
        return TRUE;
    }
    if(message==WM_ERASEBKGND)return themeBackground(window,w);
    if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLORBTN||message==WM_CTLCOLORDLG)
        return themeControlColor(message,w,l);
    auto* draft=reinterpret_cast<ProfileSettingsDraft*>(GetWindowLongPtrW(window,DWLP_USER));
    if(!draft)return FALSE;
    if(message==WM_DISPLAYCHANGE||message==WM_DEVICECHANGE){invalidateDisplayCache();readResolutionSelection(window,*draft);populateResolutionControls(window,*draft);return TRUE;}
    if(message!=WM_COMMAND)return FALSE;
    switch(LOWORD(w)){
        case IDC_PROFILE_RESOLUTION_SWITCH:enableResolutionControls(window);return TRUE;
        case IDC_PROFILE_RESOLUTION_DISPLAY:
            if(HIWORD(w)==CBN_SELCHANGE){readResolutionSelection(window,*draft);populateResolutionControls(window,*draft);}return TRUE;
        case IDC_PROFILE_RULE_DEFAULTS:{
            auto defaults=newRuleFields(draft->options);
            if(get(defaults,"name")=="New rule")defaults["name"]=narrow(tr(L"New rule"));
            Profile categorySource;categorySource.extra=draft->extra;
            if(editRuleDialog(window,defaults,RuleEditorMode::Defaults,categorySource)){
                if(get(defaults,"name")==narrow(tr(L"New rule")))defaults["name"]="New rule";
                for(auto& [key,value]:defaults)if(key!="mwmEnabled"&&key!="mwmSafetyBlocked")draft->options["default."+key]=std::move(value);
            }
            return TRUE;
        }
        case IDOK:
            readResolutionSelection(window,*draft);
            if(IsDlgButtonChecked(window,IDC_PROFILE_RESOLUTION_SWITCH)==BST_CHECKED&&
                (get(draft->options,"trigger.resolutionDisplay").empty()||num(draft->options,"trigger.resolutionWidth")<=0||num(draft->options,"trigger.resolutionHeight")<=0)){
                themedMessage(window,tr(L"Select a display and resolution."),tr(L"Profile settings"),MB_ICONWARNING);return TRUE;
            }
            for(const auto& item:checks)draft->options[item.key]=IsDlgButtonChecked(window,item.id)==BST_CHECKED?"1":"0";
            EndDialog(window,IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(window,IDCANCEL);
            return TRUE;
    }
    return FALSE;
}

struct RuleRow {
    size_t index{}; std::wstring name,created,iconId; bool inUse{};
    int category{}; bool folder{},collapsed{};
    bool operator==(const RuleRow&) const = default;
};
struct App {
    HWND h{}, tabs{}, settingsBtn{}, list{}, searchEdit{}, newRuleBtn{}, statusBar{}, profileMore{}, profileEdit{};
    HWND settings{};
    HFONT settingsFont{};
    int settingsScroll=0,newRuleWidth=0;
    bool settingsGeometryReady=false,settingsLayingOut=false;
    HPOWERNOTIFY displayNotification{};
    HDEVNOTIFY monitorDeviceNotification{};
    HHOOK screenCaptureHook{};
    displays::ConsoleDisplayPower displayPower;
    ULONGLONG lastProfileTrigger{},nextDisplayPoll{};
    displays::WakeWait displayWait;
    resolution::Tracker autoResolution;
    bool autoResolutionSleeping=false;
    bool settleTimerArmed=false;
    recovery::TrayHealth trayHealth;bool trayMissing=false;
    size_t editingTab=SIZE_MAX; bool sizingColumns=false, closingProfileEdit=false;
    HINSTANCE inst{}; UINT taskbar{}; HICON icon{},lightIcon{},darkIcon{}; HANDLE mutex{}; HFONT ui{}, tabBold{}, ruleBold{};
    bool readOnly=false, initializing=true, refreshing=false, refreshPosted=false,quitting=false;
    bool startWithWindows=false;
    bool recordingOpenHotkey=false,openHotkeyRegistered=false;
    HRESULT startupStatus=S_OK;
    float scale=1.f; UINT currentDpi=96; int sel=-1; std::wstring status=tr(L"Ready"), renderedStatus;
    Config c; Engine engine; size_t pausedByMigration{};
    std::vector<RuleRow> renderedRows;
    int pendingCategorySelection=0;
    std::vector<size_t> pendingDragSelection;
    size_t pendingDragFocus=SIZE_MAX;
    struct BodyColumnResize {
        int column=-1, startX=0, startWidth=0;
    } bodyColumnResize;
    // Arrow presses are independent of list selection and reorder capture.
    bool categoryArrowPressed=false;
    int pressedCategory=0;
    size_t pressedCategoryProfile=SIZE_MAX;
    int armedDragRow=-1; POINT armedDragPoint{};
    std::vector<bool> armedDragSelection;
    WPARAM armedDragModifiers=0; int armedDragAnchor=-1;
    RuleIcons ruleIcons;
    std::unordered_map<size_t,HWND> liveWindows;
    struct RuleFlash {unsigned phases;ULONGLONG next;};
    std::unordered_map<size_t,RuleFlash> ruleFlashes;
    struct RuleDrag {
        int source=-1,target=-1,height{},offset{};
        bool dropping{},categoryMode{},into{},after{};
        int span=1,hit=-1,dropCategory=0;
        POINT pointer{};
        double floating{};
        std::vector<double> positions;
        std::vector<int> moving; // sorted original rows, including folder descendants
        bool group=false, hasFolder=false, validDrop=true, manualCapture=false;
        std::vector<bool> selected; // snapshot, indexed by original row
        ULONGLONG frame{},scroll{},released{};
    } ruleDrag;
    std::set<size_t> liveRules;
    size_t liveProfile=SIZE_MAX;
    // While an order change is being committed, an empty engine tracking table
    // is not evidence that the formerly assigned windows have gone away.
    bool committingRuleOrder=false;
    struct ReorderAssignment {DWORD pid;uint64_t born;std::string ruleId;};
    std::unordered_map<HWND,ReorderAssignment> reorderAssignments;
    size_t reorderProfile=SIZE_MAX;
    ULONGLONG reorderUntil=0;
    ULONGLONG nextLiveRefresh=0;
    void refreshLiveRules(bool force=false){
        if(!list||!engine.config||committingRuleOrder)return;
        if(!force&&(!h||!IsWindowVisible(h)||IsIconic(h)))return;
        auto now=GetTickCount64();if(!force&&now<nextLiveRefresh)return;nextLiveRefresh=now+160;
        std::set<size_t> next;
        std::unordered_map<size_t,HWND> windows;
        if(engine.enabled&&!engine.readOnly&&num(profile().options,"bGenEnabled",1))for(const auto& [hw,tracked]:engine.track){
            if(tracked.rule>=profile().rules.size()||!tracked.applied||!num(profile().rules[tracked.rule],"mwmEnabled",1))continue;
            DWORD pid=0;
            if(IsWindowVisible(hw)&&GetWindowThreadProcessId(hw,&pid)&&pid==tracked.pid){
                next.insert(tracked.rule);
                windows.try_emplace(tracked.rule,hw);
            }
        }
        // Preserve only assignments still awaiting a delayed rematch. Once the
        // engine has decided (even on a different rule), its result wins.
        if(reorderProfile!=engine.active||!engine.enabled||engine.readOnly||
           !num(profile().options,"bGenEnabled",1)||now>=reorderUntil)reorderAssignments.clear();
        for(auto it=reorderAssignments.begin();it!=reorderAssignments.end();){
            const auto hw=it->first;const auto& old=it->second;
            const auto tracked=engine.track.find(hw);
            DWORD pid=0;
            if(!engine.pending.contains(hw)||!IsWindowVisible(hw)||!GetWindowThreadProcessId(hw,&pid)||pid!=old.pid||
               tracked==engine.track.end()||tracked->second.born!=old.born||
               (tracked->second.rule!=SIZE_MAX&&tracked->second.applied)){
                it=reorderAssignments.erase(it);continue;
            }
            const auto& rules=profile().rules;
            auto rule=std::find_if(rules.begin(),rules.end(),[&](const Fields& r){return get(r,"mwmIconId")==old.ruleId&&num(r,"mwmEnabled",1);});
            if(rule==rules.end()){it=reorderAssignments.erase(it);continue;}
            const auto idx=static_cast<size_t>(rule-rules.begin());
            next.insert(idx);windows.try_emplace(idx,hw);++it;
        }
        const bool changed=windows!=liveWindows||liveProfile!=engine.active;
        if(!changed&&next==liveRules)return;
        liveWindows=std::move(windows);
        liveRules=std::move(next);liveProfile=engine.active;
        syncRuleIcons();
        if(!force)invalidate();
    }
    std::vector<std::wstring> renderedTabs;
    size_t renderedProfile=SIZE_MAX, renderedActiveTab=SIZE_MAX;
    int tabContentWidth=0;
    size_t renameProfileIndex=SIZE_MAX, renameRuleIndex=SIZE_MAX;
    bool explicitRename=false;
    bool useFilterPressed=false;
    int categoryHeaderPressed=-1;
    bool highContrast=false;
    RECT ruleListFrame{};
    void updateContrast(){HIGHCONTRASTW hc{sizeof hc};highContrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON);}
    void invalidate(){if(quitting)return;refreshSettings();if(h&&!initializing&&!refreshPosted){refreshPosted=PostMessageW(h,UI_REFRESH,0,0)!=FALSE;}}
    void say(std::wstring s){if(status!=s)status=std::move(s);invalidate();}
    void save(){syncRuleIcons();if(readOnly||!engine.persist())say(tr(L"Configuration was not saved — inspect Diagnostics."));}
    void syncRuleIcons(){
        if(quitting||!engine.config||readOnly)return;
        std::set<std::string> ids;
        std::vector<RuleIconSource> sources;
        bool assigned=false;
        for(size_t p=0;p<c.profiles.size();++p){
            auto& profile=c.profiles[p];
            for(size_t i=0;i<profile.rules.size();++i){
                auto& rule=profile.rules[i];
                auto id=get(rule,"mwmIconId");
                if(id.empty()||ids.contains(id)){
                    GUID guid{};wchar_t text[40]{};
                    if(FAILED(CoCreateGuid(&guid))||!StringFromGUID2(guid,text,ARRAYSIZE(text)))continue;
                    id=narrow(text);rule["mwmIconId"]=id;assigned=true;
                }
                ids.insert(id);
                RuleIconSource source{wide(id),ruleTitle(rule),wide(get(rule,"program"))};
                source.customIcon=wide(get(rule,"mwmCustomIcon"));
                const auto literalProgram=singleMatchLiteral(source.executable);
                if((num(rule,"cmpprogram")&&num(rule,"notprogram"))||!literalProgram||literalProgram->find(L'|')!=std::wstring::npos)source.executable.clear();
                else source.executable=*literalProgram;
                if(source.customIcon.empty()&&p==engine.active){
                    const auto live=liveWindows.find(i);
                    if(liveProfile==p&&live!=liveWindows.end()){
                        source.window=live->second;
                        GetWindowThreadProcessId(source.window,&source.pid);
                    }
                }
                sources.push_back(std::move(source));
            }
        }
        ruleIcons.synchronize(std::move(sources),c);
        if(assigned&&!readOnly)engine.persist();
    }
    UINT openModifiers() const {
        return static_cast<UINT>(num(c.options,"openHotkeyModifiers",MOD_CONTROL|MOD_ALT))&
               (MOD_CONTROL|MOD_ALT|MOD_SHIFT|MOD_WIN);
    }
    UINT openKey() const {
        return static_cast<UINT>(std::clamp(num(c.options,"openHotkeyKey",'W'),1,254));
    }
    bool registerOpenHotkey(UINT modifiers,UINT key){
        openHotkeyRegistered=RegisterHotKey(h,HK_OPEN,modifiers|MOD_NOREPEAT,key)!=FALSE;
        return openHotkeyRegistered;
    }
    std::wstring openHotkeyLabel() const {
        if(recordingOpenHotkey)return tr(L"Press a shortcut (Esc cancels)");
        if(!openHotkeyRegistered)return tr(L"Record hotkey…");
        std::wstring label;
        const auto mods=openModifiers(),key=openKey();
        if(mods&MOD_CONTROL)label+=L"Ctrl + ";
        if(mods&MOD_ALT)label+=L"Alt + ";
        if(mods&MOD_SHIFT)label+=L"Shift + ";
        if(mods&MOD_WIN)label+=L"Win + ";
        wchar_t name[64]{};
        const UINT scan=MapVirtualKeyW(key,MAPVK_VK_TO_VSC_EX);
        const LONG keyData=static_cast<LONG>(((scan&255)<<16)|((scan&0xff00)?0x01000000:0));
        if(GetKeyNameTextW(keyData,name,ARRAYSIZE(name)))label+=name;
        else label+=L"VK "+std::to_wstring(key);
        return label;
    }
    void updateOpenHotkeyLabel(){
        if(settings)SetDlgItemTextW(settings,SETTINGS_OPEN_HOTKEY,openHotkeyLabel().c_str());
    }
    void stopOpenHotkeyRecording(){
        if(!recordingOpenHotkey)return;
        recordingOpenHotkey=false;
        if(quitting)return;
        registerOpenHotkey(openModifiers(),openKey());
        updateOpenHotkeyLabel();
    }
    void beginOpenHotkeyRecording(){
        if(!permitted())return;
        if(recordingOpenHotkey){stopOpenHotkeyRecording();return;}
        if(openHotkeyRegistered)UnregisterHotKey(h,HK_OPEN);
        openHotkeyRegistered=false;
        recordingOpenHotkey=true;
        updateOpenHotkeyLabel();
        SetFocus(GetDlgItem(settings,SETTINGS_OPEN_HOTKEY));
    }
    void recordOpenHotkey(UINT key){
        if(key==VK_ESCAPE){stopOpenHotkeyRecording();return;}
        if(key==VK_CONTROL||key==VK_SHIFT||key==VK_MENU||key==VK_LWIN||key==VK_RWIN||
           (key>=VK_LSHIFT&&key<=VK_RMENU))return;
        UINT modifiers=0;
        if(GetKeyState(VK_CONTROL)<0)modifiers|=MOD_CONTROL;
        if(GetKeyState(VK_MENU)<0)modifiers|=MOD_ALT;
        if(GetKeyState(VK_SHIFT)<0)modifiers|=MOD_SHIFT;
        if(GetKeyState(VK_LWIN)<0||GetKeyState(VK_RWIN)<0)modifiers|=MOD_WIN;
        if(key==VK_SNAPSHOT||(!modifiers&&(key<VK_F1||key>VK_F24))){
            SetDlgItemTextW(settings,SETTINGS_OPEN_HOTKEY,tr(L"Use a modifier or a function key"));
            return;
        }
        if(!registerOpenHotkey(modifiers,key)){
            SetDlgItemTextW(settings,SETTINGS_OPEN_HOTKEY,tr(L"Shortcut unavailable. Try another"));
            return;
        }
        recordingOpenHotkey=false;
        c.options["openHotkeyModifiers"]=std::to_string(modifiers);
        c.options["openHotkeyKey"]=std::to_string(key);
        save();
        updateOpenHotkeyLabel();
    }
    void updateScreenCaptureHook(){
        // The Windows Snipping Tool hotkey may not activate from an elevated foreground window.
        DWORD useSnipping=0,size=sizeof useSnipping;
        RegGetValueW(HKEY_CURRENT_USER,L"Control Panel\\Keyboard",L"PrintScreenKeyForSnippingEnabled",
                     RRF_RT_REG_DWORD,nullptr,&useSnipping,&size);
        if(useSnipping&&elevated()){
            if(!screenCaptureHook){
                screenCaptureHost=h;
                screenCaptureHook=SetWindowsHookExW(WH_KEYBOARD_LL,screenCaptureKey,inst,0);
            }
        }else stopScreenCaptureHook();
    }
    void stopScreenCaptureHook(){
        screenCaptureHost=nullptr;
        printScreenHeld=false;
        if(screenCaptureHook){
            UnhookWindowsHookEx(screenCaptureHook);
            screenCaptureHook=nullptr;
        }
    }
    void screenshot(HWND owner){
        if(!IsWindow(owner))owner=h;
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",L"ms-screenclip:",nullptr,nullptr,SW_SHOWNORMAL))<=32)
            say(copyScreenToClipboard(owner)?tr(L"Screenshot copied to the clipboard."):tr(L"Could not capture the screen."));
    }
    void prepareExit(){
        if(quitting)return;
        quitting=true;
        finishBodyColumnResize(false);
        cancelRuleDrag();
        if(auto watchdog=CreateThread(nullptr,0,shutdownDeadline,nullptr,0,nullptr))CloseHandle(watchdog);
        ruleIcons.detach();
        stopScreenCaptureHook();
        KillTimer(h,RULE_FLASH_TIMER);
    }
    void exit(){
        runtime::intentionalExit();
        prepareExit();
        DestroyWindow(h);
    }
    void error(const std::exception& e,HWND parent=nullptr){say(wide(e.what()));themedMessage(parent?parent:h,wide(e.what()).c_str(),L"miniWindowManager",MB_ICONERROR);}    
    Profile& profile(){return engine.profile();}
    const Profile& profile() const {return engine.profile();}

    void load(){
        c.options={{"theme","system"},{"language","system"},{"enabled","1"},{"active","0"},{"mwmUnnumberedNames","1"},{"mwmPipeAnd","1"},{"mwmCommaOr","1"}};
        Profile defaultProfile; defaultProfile.options={{"szGenName",narrow(tr(L"Default"))},{"bGenEnabled","1"}}; c.profiles.push_back(std::move(defaultProfile));
        try{
            auto path=configPath();
            if(std::filesystem::exists(path)){
                auto b=readFile(path);
                auto d=decode(std::string(b.begin(),b.end()),&pausedByMigration);
                if(d.profiles.empty())throw std::runtime_error("No profiles in configuration");
                c=std::move(d);
                migrateUnnumberedRules(c);
                migrateMatchExpressions(c);
                for(auto& p:c.profiles){
                    const auto cats=categories::read(p);
                    if(!categories::find(cats,num(p.options,"default.mwmCategory")))p.options.erase("default.mwmCategory");
                    for(auto& r:p.rules)if(!categories::find(cats,num(r,"mwmCategory")))categories::setMembership(r,0);
                }
                // User-level enable switches are retired. Preserve safety blocks
                // for legacy restricted/imported rules and unsupported modes.
                migrateAlwaysEnabledRules(c,canRunRule);
                setLanguage(get(c.options,"language","system"));
            }
        }catch(const std::exception& e){
            readOnly=true;c.options["enabled"]="0";
            themedMessage(nullptr,(tr(L"Settings cannot be loaded. The engine is disabled and the original file will not be overwritten.\n\n")+wide(e.what())).c_str(),L"miniWindowManager",MB_ICONERROR);
        }
    }

    void theme(){
        updateContrast();
        auto mode=get(c.options,"theme","system");
        DWORD light=1,size=sizeof light;
        RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size);
        setDarkTheme(mode=="dark"||(mode=="system"&&!light));
        for(HWND window:{h,settings})if(window){
            themeFrame(window);themeChildren(window);
        }
        if(list){ListView_SetBkColor(list,themeColor(COLOR_WINDOW));ListView_SetTextBkColor(list,themeColor(COLOR_WINDOW));ListView_SetTextColor(list,themeColor(COLOR_WINDOWTEXT));if(auto header=ListView_GetHeader(list)){SetWindowTheme(header,L"",L"");InvalidateRect(header,nullptr,FALSE);}}
        // Rounded frame changes the list's client bounds; recompute columns
        // once after theme application, not during each nonclient repaint.
        layoutChildControls();invalidate();
    }

    HICON trayIcon(){DWORD light=0,n=sizeof light;RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"SystemUsesLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&n);return light?lightIcon:darkIcon;}
    void tray(bool shellRecreated){
        if(quitting||!h)return;
        NOTIFYICONDATAW info{};
        info.cbSize=sizeof info;info.hWnd=h;info.uID=1;info.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP|NIF_SHOWTIP;
        info.uCallbackMessage=TRAY;info.hIcon=trayIcon();if(!info.hIcon)info.hIcon=icon;
        if(!info.hIcon)return;
        const auto tip=std::wstring(L"miniWindowManager ")+appVersion;
        wcscpy_s(info.szTip,tip.c_str());
        const bool present=trayHealth.ensure(GetTickCount64(),shellRecreated,
            [&]{return Shell_NotifyIconW(NIM_MODIFY,&info)!=FALSE;},
            [&]{return Shell_NotifyIconW(NIM_ADD,&info)!=FALSE;},
            [&]{info.uVersion=NOTIFYICON_VERSION_4;return Shell_NotifyIconW(NIM_SETVERSION,&info)!=FALSE;});
        if(!present&&!trayMissing)runtime::log("tray-registration-lost");
        if(present&&trayMissing)runtime::log("tray-registration-recovered");
        trayMissing=!present;
    }
    void pollTray(){if(trayHealth.due(GetTickCount64()))tray(false);}
    bool displayCurrentlyOff() const noexcept {return displayPower.last==0;}
    void toggle(){engine.enabled=!engine.enabled;autoResolution={};nextDisplayPoll=0;disarmSettleTimer();if(!engine.enabled){engine.restoreStyles();engine.reset();}else {engine.reset();engine.execute(true);}save();tray(false);say(engine.enabled?tr(L"Window engine enabled"):tr(L"Window engine paused"));}
    void show(){ShowWindow(h,IsIconic(h)?SW_RESTORE:appWindowShowMode(h,SW_SHOW));if(!pre::backgroundDesktopMovePending(h))SetForegroundWindow(h);refreshLiveRules(true);invalidate();}
    void hideMainWindow(){finishBodyColumnResize(false);cancelRuleDrag();finishProfileRename(true);ShowWindow(h,SW_HIDE);}
    void toggleMainWindow(){if(IsWindowVisible(h)&&!IsIconic(h))hideMainWindow();else show();}
    void pauseRestore(){engine.enabled=false;autoResolution={};nextDisplayPoll=0;disarmSettleTimer();engine.restoreStyles();save();tray(false);say(tr(L"Engine suspended; window styles restored."));}
    bool displayEngineActive() const {
        return engine.config&&engine.enabled&&!readOnly&&num(engine.profile().options,"bGenEnabled",1);
    }
    bool waitForDisplays() const {return displayEngineActive()&&num(engine.profile().options,"trigger.waitDisplays");}
    bool reapplyOnDisplayChange() const {return displayEngineActive()&&num(engine.profile().options,"trigger.displayChange");}
    bool monitorDisplays() const {return waitForDisplays()||reapplyOnDisplayChange();}
    bool autoResolutionEnabled() const {
        return engine.config&&engine.enabled&&!readOnly&&std::any_of(c.profiles.begin(),c.profiles.end(),[](const Profile& p){return resolution::configured(p.options);});
    }
    bool autoResolutionWaitAll() const {
        return waitForDisplays()||std::any_of(c.profiles.begin(),c.profiles.end(),[](const Profile& p){return resolution::configured(p.options)&&num(p.options,"trigger.waitDisplays");});
    }
    void disarmSettleTimer(){
        if(settleTimerArmed&&h){KillTimer(h,DISPLAY_SETTLE_TIMER);settleTimerArmed=false;}
    }
    void scheduleDisplaySettleTimer(uint64_t now){
        if(!h||quitting){disarmSettleTimer();return;}
        uint64_t delay=UINT64_MAX;
        if(displayWait.holding){
            delay=std::min(delay,displayWait.remainingMs(now,waitForDisplays(),displayWait.effectiveTimeout()));
        }
        if(autoResolution.pending&&!autoResolutionSleeping&&!displayCurrentlyOff()){
            const uint64_t autoMax=(displayWait.holding&&!displayWait.powerWake)?displays::hotChangeTimeoutMs:displays::timeoutMs;
            delay=std::min(delay,autoResolution.remainingMs(now,autoResolutionWaitAll(),autoMax));
        }
        if(delay==UINT64_MAX){disarmSettleTimer();return;}
        const UINT ms=static_cast<UINT>(std::clamp<uint64_t>(delay,10,1000));
        if(SetTimer(h,DISPLAY_SETTLE_TIMER,ms,nullptr))settleTimerArmed=true;
    }
    void signalAutoResolution(){if(autoResolutionEnabled()){autoResolution.signal(GetTickCount64());nextDisplayPoll=0;}}
    void wakeAutoResolution(){if(autoResolutionEnabled()){autoResolution.wake(GetTickCount64());nextDisplayPoll=0;}}
    void beginDisplayWait(bool waking,bool fromPower=true){
        if(!waitForDisplays()&&!engine.displayHold)return;
        const auto now=GetTickCount64();
        if(displayWait.settled.empty())displayWait.observe(currentDisplayLayout(),now);
        displayWait.begin(now,waking,fromPower);
        if(!engine.displayHold){engine.displayRecovery.cancel();engine.moveEnded.clear();engine.displayHold=true;engine.note(L"Waiting for displays to return and stabilize");publishPrePlacement(engine);}
        nextDisplayPoll=0;
        scheduleDisplaySettleTimer(now);
    }
    void signalDisplayChange(const displays::Layout& current,uint64_t now,bool fromPower=false){
        const bool wait=waitForDisplays(),reapply=reapplyOnDisplayChange();
        if(!wait&&!reapply&&!engine.displayHold)return;
        const bool missing=!displayWait.settled.empty()&&!displays::includes(current,displayWait.settled);
        if(reapply||engine.displayHold||(wait&&(displayCurrentlyOff()||missing))){
            displayWait.begin(now,!wait||!displayCurrentlyOff(),fromPower||displayPower.wasOff);
            displayWait.signal(now);displayWait.requested|=reapply;
            if(!engine.displayHold){engine.displayRecovery.cancel();engine.moveEnded.clear();engine.displayHold=true;runtime::log("display-layout-changed");engine.note(L"Display layout changed; waiting for stable geometry");publishPrePlacement(engine);}
            nextDisplayPoll=0;
        }
        displayWait.observe(current,now);
        scheduleDisplaySettleTimer(now);
    }
    void pollDisplays(bool forceRead=false){
        const auto now=GetTickCount64();
        const bool monitor=monitorDisplays()||engine.displayHold;
        const bool autoRes=autoResolutionEnabled();
        if(!monitor&&!autoRes){
            if(engine.displayHold){displayWait.finish();engine.displayHold=false;engine.displayExecutePending=false;engine.moveEnded.clear();publishPrePlacement(engine);engine.wake();}
            displayWait={};autoResolution={};disarmSettleTimer();return;
        }
        if(!forceRead&&!displayWait.holding&&!autoResolution.pending&&now<nextDisplayPoll)return;
        nextDisplayPoll=now+1000;
        const auto current=currentDisplayLayout(forceRead);
        if(autoRes){
            if(!autoResolutionSleeping&&!displayCurrentlyOff()){
                if(!autoResolution.prime(current))autoResolution.observe(current,now);
            }
        }else autoResolution={};

        if(!monitorDisplays()){
            if(engine.displayHold){displayWait.finish();engine.displayHold=false;engine.displayExecutePending=false;engine.moveEnded.clear();publishPrePlacement(engine);engine.wake();}
            displayWait={};
        }else{
            // Catch secondary monitor changes and missed broadcasts as well as
            // WM_DISPLAYCHANGE. Never replace a settled layout with an empty query.
            if(!displayWait.holding&&!current.empty()&&!displayWait.settled.empty()&&current!=displayWait.candidate&&(reapplyOnDisplayChange()||(waitForDisplays()&&!displays::includes(current,displayWait.settled))))
                signalDisplayChange(current,now,false);
            else displayWait.observe(current,now);
        }

        const bool waitAll=autoResolutionWaitAll();
        const uint64_t holdMax=displayWait.effectiveTimeout();
        const uint64_t autoMax=(displayWait.holding&&!displayWait.powerWake)?displays::hotChangeTimeoutMs:displays::timeoutMs;
        const bool canAutoEval=autoRes&&!autoResolutionSleeping&&!displayCurrentlyOff();
        const bool pendingProfileSwitch=canAutoEval&&autoResolution.wouldSwitch(c.profiles,engine.active);

        if(displayWait.holding&&displayWait.ready(now,waitForDisplays(),holdMax)){
            // Avoid applying the old profile first when a resolution-triggered
            // profile switch is about to settle on the same topology change.
            if(pendingProfileSwitch&&!autoResolution.ready(now,waitAll,autoMax)&&IsWindowEnabled(h)){
                scheduleDisplaySettleTimer(now);
                return;
            }
            if(engine.dispatching){scheduleDisplaySettleTimer(now);return;}
            const bool timeout=waitForDisplays()&&displayWait.timedOut(now,holdMax),reapply=displayWait.requested,full=engine.displayExecutePending;
            displayWait.finish();engine.displayHold=false;engine.displayExecutePending=false;engine.moveEnded.clear();engine.nextDisplayRetry=0;
            runtime::log(timeout?"display-wait-timeout":"display-layout-stable");
            engine.note(timeout?L"Display wait timed out; unavailable explicit destinations remain deferred":L"Display layout stabilized");
            if(canAutoEval&&autoResolution.ready(now,waitAll,autoMax)&&IsWindowEnabled(h)){
                const auto target=autoResolution.initialized?resolution::choose(c.profiles,engine.active,autoResolution.candidate,autoResolution.settled):c.profiles.size();
                autoResolution.finish();
                if(target<c.profiles.size()&&target!=engine.active){
                    lastProfileTrigger=now;
                    activate(target,true);
                    engine.beginDisplayRecovery(true);
                    refreshLiveRules(true);
                    engine.note(L"Profile switched after stable display resolution: "+wide(get(profile().options,"szGenName")));
                    runtime::log("profile-resolution-switch");
                    scheduleDisplaySettleTimer(now);
                    return;
                }
            }
            if(full){lastProfileTrigger=now;engine.execute(true);}
            if(reapply||full){engine.beginDisplayRecovery(full);refreshLiveRules(true);}
            else{publishPrePlacement(engine);engine.wake();}
        }

        if(!engine.displayHold&&canAutoEval&&autoResolution.ready(now,waitAll,autoMax)){
            if(!engine.dispatching&&IsWindowEnabled(h)){
                const auto target=autoResolution.initialized?resolution::choose(c.profiles,engine.active,autoResolution.candidate,autoResolution.settled):c.profiles.size();
                autoResolution.finish();
                if(target<c.profiles.size()&&target!=engine.active){
                    activate(target,true);
                    engine.beginDisplayRecovery(true);
                    refreshLiveRules(true);
                    engine.note(L"Profile switched after stable display resolution: "+wide(get(profile().options,"szGenName")));
                    runtime::log("profile-resolution-switch");
                }
            }
        }
        scheduleDisplaySettleTimer(now);
    }
    void runProfileTrigger(const char* setting,const wchar_t* reason){
        if(!engine.config||!engine.enabled||readOnly||!num(profile().options,"bGenEnabled",1)||!num(profile().options,setting))return;
        if(engine.displayHold){engine.displayExecutePending=true;return;}
        const auto now=GetTickCount64();
        if(lastProfileTrigger&&now-lastProfileTrigger<500)return;
        lastProfileTrigger=now;
        engine.execute(true);
        engine.note(tr(L"Active profile reapplied after ")+std::wstring(reason));
        refreshLiveRules(true);
    }
    bool permitted(){if(!readOnly)return true;say(tr(L"Read-only recovery mode: original configuration protected."));return false;}
    void activate(size_t n,bool asyncSave=false){if(n>=c.profiles.size())return;pendingCategorySelection=0;cancelRuleDrag();clearRuleFlashes();cancelRename();if(searchEdit)SetWindowTextW(searchEdit,L"");renderedProfile=SIZE_MAX;engine.switchProfile(n);if(engine.displayHold&&!monitorDisplays()){displayWait.finish();engine.displayHold=false;engine.displayExecutePending=false;}if(!engine.displayHold&&monitorDisplays()){displayWait={};displayWait.observe(currentDisplayLayout(),GetTickCount64());if(displayCurrentlyOff())beginDisplayWait(false,true);}engine.execute(true);sel=-1;if(asyncSave){syncRuleIcons();if(!readOnly)engine.persistAsync();}else save();invalidate();say(tr(L"Active profile: ")+wide(get(profile().options,"szGenName")));}

    void addProfile(HWND parent){
        if(!permitted())return;
        std::wstring name=tr(L"New profile");
        if(editText(parent,tr(L"New profile name"),name)&&!name.empty()){
            Profile p; p.options={{"szGenName",narrow(name)},{"bGenEnabled","1"}}; c.profiles.push_back(std::move(p)); activate(c.profiles.size()-1);
        }
    }
    void positionProfileEdit(){
        if(!profileEdit||editingTab>=renderedTabs.size())return;
        RECT r{},area{};if(!SendMessageW(tabs,TB_GETITEMRECT,editingTab,reinterpret_cast<LPARAM>(&r)))return;
        MapWindowPoints(tabs,h,reinterpret_cast<POINT*>(&r),2);GetClientRect(h,&area);
        RECT settingsButton{};GetWindowRect(settingsBtn,&settingsButton);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&settingsButton),2);
        int right=std::max(px(40),int(settingsButton.left)-px(6));
        int left=std::min(int(r.left),std::max(px(10),right-px(100)));
        int width=std::max(1,std::min(std::max(int(r.right-r.left),px(100)),right-left));
        SetWindowPos(profileEdit,HWND_TOP,left,r.top+px(1),width,std::max(1,int(r.bottom-r.top)-px(2)),SWP_NOACTIVATE);
    }
    void finishProfileRename(bool commit){
        if(!profileEdit||closingProfileEdit)return;closingProfileEdit=true;
        HWND edit=profileEdit;auto idx=editingTab;std::wstring name;
        if(commit){int n=GetWindowTextLengthW(edit);name.resize(n+1);GetWindowTextW(edit,name.data(),n+1);name.resize(n);}
        profileEdit=nullptr;editingTab=SIZE_MAX;DestroyWindow(edit);closingProfileEdit=false;
        if(commit&&!readOnly&&idx<c.profiles.size()){
            auto first=name.find_first_not_of(L" \t\r\n"),last=name.find_last_not_of(L" \t\r\n");
            if(first!=std::wstring::npos){name=name.substr(first,last-first+1);c.profiles[idx].options["szGenName"]=narrow(name);save();say(tr(L"Profile renamed."));}
        }invalidate();
    }
    void beginProfileRename(size_t idx){
        if(!permitted()||idx>=c.profiles.size()||idx>=renderedTabs.size())return;
        finishProfileRename(true);if(ListView_GetEditControl(list))SendMessageW(list,LVM_CANCELEDITLABEL,0,0);
        editingTab=idx;auto name=wide(get(c.profiles[idx].options,"szGenName","Profile"));
        profileEdit=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",name.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,0,0,1,1,h,nullptr,inst,nullptr);
        if(!profileEdit){editingTab=SIZE_MAX;return;}
        themeControl(profileEdit);
        if(!SetWindowSubclass(profileEdit,profileEditProc,1,0)){finishProfileRename(false);return;}SendMessageW(profileEdit,WM_SETFONT,reinterpret_cast<WPARAM>(ui),TRUE);SendMessageW(profileEdit,EM_LIMITTEXT,4096,0);
        positionProfileEdit();SetFocus(profileEdit);SendMessageW(profileEdit,EM_SETSEL,0,-1);
    }
    void deleteProfileAt(size_t idx){
        if(!permitted()||c.profiles.size()<2||idx>=c.profiles.size())return;cancelRename();
        cancelRuleDrag();
        clearRuleFlashes();
        const auto old=engine.active; c.profiles.erase(c.profiles.begin()+idx);
        engine.active=idx<old?old-1:std::min(old,c.profiles.size()-1);
        engine.reset();renderedProfile=SIZE_MAX;
        if(idx==old){sel=-1;if(searchEdit)SetWindowTextW(searchEdit,L"");engine.execute(true);}
        save();say(tr(L"Profile deleted."));
    }
    void showProfileSettings(size_t index){
        if(!permitted()||index>=c.profiles.size())return;
        finishProfileRename(true);
        const auto count=c.profiles.size();
        ProfileSettingsDraft draft{c.profiles[index].options,c.profiles[index].extra};
        const auto name=get(draft.options,"szGenName");
        if(DialogBoxParamW(inst,MAKEINTRESOURCEW(IDD_PROFILE_SETTINGS),h,profileSettingsProc,reinterpret_cast<LPARAM>(&draft))!=IDOK)return;
        if(c.profiles.size()!=count||get(c.profiles[index].options,"szGenName")!=name)return;
        for(auto& [key,value]:draft.options)if(key.starts_with("trigger.")||key.starts_with("default."))c.profiles[index].options[key]=std::move(value);
        save();nextDisplayPoll=0;if(autoResolutionEnabled()&&!autoResolution.initialized&&!autoResolutionSleeping&&!displayCurrentlyOff())autoResolution.prime(currentDisplayLayout());if(index==engine.active){if(monitorDisplays()&&!engine.displayHold){displayWait={};displayWait.observe(currentDisplayLayout(),GetTickCount64());if(displayCurrentlyOff())beginDisplayWait(false,true);}nextDisplayPoll=0;pollDisplays(false);}say(tr(L"Profile settings saved."));
    }
    void profileContext(POINT pt){
        size_t idx=engine.active;
        if(pt.x!=-1||pt.y!=-1){POINT local=pt;ScreenToClient(tabs,&local);auto hit=SendMessageW(tabs,TB_HITTEST,0,reinterpret_cast<LPARAM>(&local));if(hit<0)return;idx=static_cast<size_t>(hit);}
        else {RECT r{};if(!SendMessageW(tabs,TB_GETITEMRECT,idx,reinterpret_cast<LPARAM>(&r)))return;pt={r.left,r.bottom};ClientToScreen(tabs,&pt);}
        if(idx>=c.profiles.size())return;auto menu=CreatePopupMenu();if(!menu)return;
        AppendMenuW(menu,MF_STRING|(readOnly?MF_GRAYED:0),3,tr(L"Profile settings..."));
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING|(readOnly?MF_GRAYED:0),1,tr(L"Rename\tF2"));AppendMenuW(menu,MF_STRING|((readOnly||c.profiles.size()<2)?MF_GRAYED:0),2,tr(L"Delete"));
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(menu,MF_STRING|(readOnly?MF_GRAYED:0),4,tr(L"New profile"));
        auto cmd=themeMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,h);DestroyMenu(menu);
        if(cmd==3)showProfileSettings(idx);else if(cmd==1)beginProfileRename(idx);else if(cmd==2)deleteProfileAt(idx);else if(cmd==4)addProfile(h);
    }

    std::wstring searchText() const {
        if(!searchEdit)return L"";
        int n=GetWindowTextLengthW(searchEdit);
        std::wstring s(n+1,L'\0');
        if(n) GetWindowTextW(searchEdit,s.data(),n+1);
        s.resize(n);
        return s;
    }
    static std::wstring lower(std::wstring s){ for(auto& ch:s) ch=(wchar_t)towlower(ch); return s; }
    static bool containsI(const std::wstring& hay,const std::wstring& needle){ if(needle.empty()) return true; return lower(hay).find(needle)!=std::wstring::npos; }

    std::vector<size_t> orderedRules(){
        std::vector<size_t> out(profile().rules.size());
        std::iota(out.begin(),out.end(),size_t{0});
        const int mode=num(c.options,"ruleSort",-1);
        const bool descending=num(c.options,"ruleSortDescending",0)!=0;
        if(mode==0){
            std::vector<std::wstring> titles;titles.reserve(out.size());for(const auto& rule:profile().rules)titles.push_back(ruleTitle(rule));
            std::stable_sort(out.begin(),out.end(),[&](size_t a,size_t b){
                const auto& x=titles[a];const auto& y=titles[b];
                int result=CompareStringEx(LOCALE_NAME_USER_DEFAULT,NORM_IGNORECASE,x.c_str(),-1,y.c_str(),-1,nullptr,nullptr,0);
                if(!result)result=x<y?CSTR_LESS_THAN:x>y?CSTR_GREATER_THAN:CSTR_EQUAL;
                return descending?result==CSTR_GREATER_THAN:result==CSTR_LESS_THAN;
            });
        }else if(mode==1){
            std::vector<uint64_t> dates;dates.reserve(out.size());for(const auto& rule:profile().rules)dates.push_back(ruleCreatedAt(rule));
            std::stable_sort(out.begin(),out.end(),[&](size_t a,size_t b){
                if(dates[a]==dates[b])return descending?a>b:a<b;
                return descending?dates[a]>dates[b]:dates[a]<dates[b];
            });
        }else if(mode==2){
            std::stable_sort(out.begin(),out.end(),[&](size_t a,size_t b){
                const bool active=liveProfile==engine.active&&liveRules.contains(a);
                const bool other=liveProfile==engine.active&&liveRules.contains(b);
                return descending?active<other:active>other;
            });
        }
        return out;
    }

    void editRule(size_t i){
        if(!permitted()||i>=profile().rules.size())return;
        cancelRuleDrag();
        auto f=profile().rules[i];const auto active=engine.active;
        if(editRuleDialog(h,f,RuleEditorMode::Edit,profile(),i)&&engine.active==active&&i<profile().rules.size()){ auto missing=unsupported(f); profile().rules[i]=std::move(f); engine.reset(); engine.execute(true); save(); if(!missing.empty())say(tr(L"Rule saved; unsupported options remain inactive: ")+wide(missing)); else say(tr(L"Rule saved.")); }
    }
    bool categoryMemberAt(int row) const {
        return renderedProfile==engine.active&&row>=0&&static_cast<size_t>(row)<renderedRows.size()&&!renderedRows[row].folder&&renderedRows[row].category!=0;
    }
    int categoryArrowInset() const {return px(5)+px(2);}
    int categoryArrowSize() const {return px(8);}
    int categoryFolderInset() const {return categoryArrowInset()+categoryArrowSize()+px(4);}
    int ruleIconLeft(int row,LONG columnLeft) const {
        return static_cast<int>(columnLeft)+(categoryMemberAt(row)?categoryFolderInset():px(5));
    }
    bool editRuleAt(POINT point){
        if(initializing||refreshing||renderedProfile!=engine.active)return false;
        LVHITTESTINFO hit{};hit.pt=point;
        int row=ListView_SubItemHitTest(list,&hit);
        if(auto cat=categoryAt(row)){toggleCategory(cat);return true;}
        if(row<0){
            // Owner-drawn rows extend beyond the last column when columns are narrowed.
            RECT client{},topRow{};GetClientRect(list,&client);
            const int top=ListView_GetTopIndex(list);
            if(!PtInRect(&client,point)||!ListView_GetItemRect(list,top,&topRow,LVIR_BOUNDS)||point.y<topRow.top)return false;
            const LONG height=topRow.bottom-topRow.top;
            if(height<=0)return false;
            row=top+(point.y-topRow.top)/height;
        }
        if(auto cat=categoryAt(row)){toggleCategory(cat);return true;}
        const auto index=indexAt(row);
        if(index>=profile().rules.size())return false;
        SetFocus(list);
        if(!(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED))ListView_SetItemState(list,-1,0,LVIS_SELECTED);
        ListView_SetItemState(list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        editRule(index);
        return true;
    }
    void addRule(const WindowInfo* target=nullptr){
        if(!permitted())return;
        cancelRuleDrag();
        const auto active=engine.active;
        auto f=newRuleFields(profile().options);
        if(get(f,"name")=="New rule")f["name"]=narrow(tr(L"New rule"));
        f["item"]="00";
        if(target){
            const auto captured=capture(*target);
            for(const auto* key:{"name","caption","wndclss","program","cmpprogram","x","y","w","h",
                                "moveto","sizeto","movetomode","sizetomode"})f[key]=get(captured,key);
            captureDisplayPosition(f,captured);
            f["cmpcaption"]=target->title.empty()?"0":"1";
            f["cmpwndclss"]=target->cls.empty()?"0":"1";
            f["notcaption"]=f["notwndclss"]=f["notprogram"]="0";
            if(target->title.empty())f["name"]=narrow(target->cls.empty()?tr(L"New rule"):target->cls);
        }
        if(!editRuleDialog(h,f,RuleEditorMode::Create,profile())||engine.active!=active){
            if(target)say(tr(L"Window selection cancelled."));
            return;
        }
        auto missing=unsupported(f);
        markRuleCreated(f);
        profile().rules.push_back(std::move(f));
        sel=static_cast<int>(profile().rules.size()-1);
        renderedProfile=SIZE_MAX;
        if(!target){engine.reset();engine.execute(true);}
        say(missing.empty()?tr(L"Rule created."):tr(L"Rule saved; unsupported options remain inactive: ")+wide(missing));
        save();
    }

    void dropRuleTarget(const WindowInfo& window){
        if(!permitted())return;
        auto& rules=profile().rules;
        auto tracked=engine.track.find(window.hwnd);
        auto rule=rules.end();
        if(tracked!=engine.track.end()&&tracked->second.pid==window.pid&&tracked->second.born==window.born&&
           tracked->second.rule<rules.size()){
            rule=rules.begin()+tracked->second.rule;
        }else{
            for(const auto& ranked:engine.matchOrder){
                if(ranked.index>=rules.size())continue;
                const auto& candidate=rules[ranked.index];
                if(canRunRule(candidate)&&matches(candidate,window)){rule=rules.begin()+ranked.index;break;}
            }
        }
        if(rule==rules.end()){addRule(&window);return;}

        auto previous=*rule;
        const auto geometry=capture(window);
        for(const auto* key:{"x","y","w","h","moveto","sizeto","movetomode","sizetomode"})
            (*rule)[key]=get(geometry,key);
        captureDisplayPosition(*rule,geometry);
        (*rule)["offmode"]="0";
        if(!engine.persist()){
            *rule=std::move(previous);
            publishPrePlacement(engine);
            say(tr(L"Configuration was not saved — inspect Diagnostics."));
            return;
        }
        if(tracked!=engine.track.end()&&tracked->second.pid==window.pid&&tracked->second.born==window.born){
            tracked->second.retries=0;
            tracked->second.requestAt=0;
        }
        say(tr(L"Geometry saved for ")+ruleTitle(*rule));
        flashRule(static_cast<size_t>(rule-rules.begin()));
    }
    int displayedRow(size_t rule) const {
        if(renderedProfile==engine.active){
            for(int i=0;i<static_cast<int>(renderedRows.size());++i)if(renderedRows[i].index==rule)return i;
        }
        return -1;
    }
    void clearRuleFlashes(){
        if(ruleFlashes.empty())return;
        ruleFlashes.clear();
        KillTimer(h,RULE_FLASH_TIMER);
        invalidateRuleBody();
        invalidate();
    }
    void flashRule(size_t rule){
        if(ruleFlashes.empty()&&!SetTimer(h,RULE_FLASH_TIMER,40,nullptr))return;
        // Four highlighted phases separated by three normal phases.
        ruleFlashes.insert_or_assign(rule,RuleFlash{7,GetTickCount64()+flashInterval});
        int row=displayedRow(rule);
        if(row<0){refresh();row=displayedRow(rule);}
        if(row>=0){
            ListView_EnsureVisible(list,row,FALSE);
            ListView_RedrawItems(list,row,row);
            // Let the composited parent present the highlighted row in its next paint.
        }
    }
    void advanceRuleFlashes(){
        const auto now=GetTickCount64();
        bool expired=false;
        for(auto it=ruleFlashes.begin();it!=ruleFlashes.end();){
            if(now<it->second.next){++it;continue;}
            const auto row=displayedRow(it->first);
            if(row>=0)ListView_RedrawItems(list,row,row);
            if(--it->second.phases){
                it->second.next=now+flashInterval;
                ++it;
            }else{
                it=ruleFlashes.erase(it);
                expired=true;
            }
        }
        if(ruleFlashes.empty())KillTimer(h,RULE_FLASH_TIMER);
        if(expired&&(!searchText().empty()||!categories::read(profile()).empty()))invalidate();
    }
    void duplicateRule(size_t i){ if(!permitted()||i>=profile().rules.size())return;cancelRuleDrag();clearRuleFlashes();cancelRename(); auto copy=profile().rules[i]; copy["name"]=get(copy,"name",narrow(tr(L"Rule")))+narrow(tr(L" copy")); markRuleCreated(copy); profile().rules.insert(profile().rules.begin()+i+1,std::move(copy)); sel=static_cast<int>(i+1); renderedProfile=SIZE_MAX; engine.reset(); save(); invalidate(); }
    void deleteRules(std::vector<size_t> indices){
        if(!permitted()||indices.empty()||renderedProfile!=engine.active)return;
        cancelRuleDrag();
        clearRuleFlashes();
        auto& rules=profile().rules;std::sort(indices.begin(),indices.end());indices.erase(std::unique(indices.begin(),indices.end()),indices.end());
        if(indices.back()>=rules.size())return;cancelRename();
        for(auto it=indices.rbegin();it!=indices.rend();++it)rules.erase(rules.begin()+*it);
        sel=-1;renderedProfile=SIZE_MAX;ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);engine.reset();save();say(std::to_wstring(indices.size())+(indices.size()==1?tr(L" rule deleted."):tr(L" rules deleted.")));invalidate();
    }
    void deleteRule(size_t i){deleteRules({i});}

    void refreshSettings(){
        if(!settings||!GetDlgItem(settings,SETTINGS_THEME))return;
        auto setText=[&](int id,const wchar_t* text){auto child=GetDlgItem(settings,id);if(!child)return;std::wstring old(GetWindowTextLengthW(child)+1,L'\0');old.resize(GetWindowTextW(child,old.data(),static_cast<int>(old.size())));if(old!=text)SetWindowTextW(child,text);};
        auto setCheck=[&](int id,UINT value){if(IsDlgButtonChecked(settings,id)!=value)CheckDlgButton(settings,id,value);};
        auto setCombo=[&](int id,int value){if(SendDlgItemMessageW(settings,id,CB_GETCURSEL,0,0)!=value)SendDlgItemMessageW(settings,id,CB_SETCURSEL,value,0);};
        auto setEnabled=[&](int id,bool value){auto child=GetDlgItem(settings,id);if(child&&((IsWindowEnabled(child)!=FALSE)!=value))EnableWindow(child,value);};
        setText(101,engine.enabled?tr(L"Pause engine"):tr(L"Enable engine"));
        setCheck(24,num(c.options,"prePlacement",1)?BST_CHECKED:BST_UNCHECKED);
        auto mode=get(c.options,"theme","system");
        setCombo(SETTINGS_THEME,mode=="dark"?2:mode=="light"?1:0);
        auto language=get(c.options,"language","system");
        setCombo(SETTINGS_LANGUAGE,language=="en"?1:language=="pt-PT"?2:0);
        setCheck(SETTINGS_TRAY_MENUS,excludeTrayMenus?BST_CHECKED:BST_UNCHECKED);
        setCheck(SETTINGS_STARTUP,startWithWindows?BST_CHECKED:BST_UNCHECKED);
        setCheck(SETTINGS_ADMIN,num(c.options,"runAsAdmin")?BST_CHECKED:BST_UNCHECKED);
        for(int id:{101,24,SETTINGS_TRAY_MENUS,SETTINGS_THEME,SETTINGS_LANGUAGE,SETTINGS_OPEN_HOTKEY})setEnabled(id,!readOnly);
        for(int id:{SETTINGS_STARTUP,SETTINGS_ADMIN})setEnabled(id,!readOnly&&SUCCEEDED(startupStatus));
        setEnabled(102,engine.enabled&&!readOnly);
        setEnabled(SETTINGS_ADD_EXCLUSION,!readOnly&&compatibilityExclusions.size()<compatibility::capacity);
        const auto choice=SendDlgItemMessageW(settings,SETTINGS_EXCLUSIONS,CB_GETCURSEL,0,0);
        setEnabled(SETTINGS_REMOVE_EXCLUSION,!readOnly&&choice>=static_cast<LRESULT>(std::size(compatibility::builtIns))&&choice<static_cast<LRESULT>(std::size(compatibility::builtIns)+compatibilityExclusions.size()));
    }

    void localizeSettings();
    void localizeMain(){
        cancelRename();
        SetWindowTextW(settingsBtn,tr(L"Settings..."));
        SetWindowTextW(newRuleBtn,tr(L"New rule/Update rule"));
        newRuleWidth=themeTargetLabelWidth(newRuleBtn);
        SendMessageW(searchEdit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(tr(L"Search rules")));
        for(int index=0;index<3;++index){
            LVCOLUMNW label{};label.mask=LVCF_TEXT;label.pszText=const_cast<wchar_t*>(tr(index==0?L"Rules":index==1?L"Created":L"In use"));
            ListView_SetColumn(list,index,&label);
        }
        renderedRows.clear();
        if(auto header=ListView_GetHeader(list))InvalidateRect(header,nullptr,TRUE);
        layoutChildControls();tray(false);say(tr(L"Ready"));
    }

    void updateStartupSettings(int id){
        if(!permitted()||FAILED(startupStatus))return;
        const bool autostart=IsDlgButtonChecked(settings,SETTINGS_STARTUP)==BST_CHECKED;
        const bool admin=IsDlgButtonChecked(settings,SETTINGS_ADMIN)==BST_CHECKED;
        if(admin&&!canElevate()){
            refreshSettings();
            themedMessage(settings,tr(L"This Windows account cannot run the app as administrator."),tr(L"Settings"),MB_OK|MB_ICONWARNING);
            return;
        }
        if(id==SETTINGS_STARTUP||startWithWindows){
            const auto result=configureStartupTask(settings,autostart,admin);
            if(FAILED(result)){
                refreshSettings();
                if(result!=HRESULT_FROM_WIN32(ERROR_CANCELLED)){
                    wchar_t code[20]{};swprintf_s(code,L"0x%08lX",static_cast<unsigned long>(result));
                    auto message=std::wstring(tr(L"Could not update the Windows startup task."))+L"\n\n"+code;
                    themedMessage(settings,message.c_str(),tr(L"Settings"),MB_OK|MB_ICONERROR);
                }
                return;
            }
        }
        startWithWindows=autostart;
        c.options["runAsAdmin"]=admin?"1":"0";
        say(tr(L"Windows startup settings saved."));save();
    }

    void showSettings(){
        if(!settings){
            WNDCLASSW cls{};
            cls.lpfnWndProc=settingsProc;cls.hInstance=inst;cls.lpszClassName=settingsClass;
            cls.hIcon=LoadIconW(inst,MAKEINTRESOURCEW(101));cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
            cls.hbrBackground=themeBrush(COLOR_BTNFACE);
            if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return;
            MONITORINFO monitor{sizeof monitor};
            POINT pointer{};GetCursorPos(&pointer);
            const bool remembered=c.options.contains("settings.x")&&c.options.contains("settings.y");
            if(remembered)pointer={num(c.options,"settings.x"),num(c.options,"settings.y")};
            GetMonitorInfoW(MonitorFromPoint(pointer,MONITOR_DEFAULTTONEAREST),&monitor);
            const auto& work=monitor.rcWork;
            settingsGeometryReady=false;
            settings=CreateWindowExW(WS_EX_APPWINDOW|WS_EX_CONTROLPARENT|WS_EX_COMPOSITED,settingsClass,tr(L"Settings — miniWindowManager"),
                WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_THICKFRAME|WS_CLIPCHILDREN|WS_VSCROLL,
                work.left+(work.right-work.left)/2,work.top+(work.bottom-work.top)/2,
                1,1,nullptr,nullptr,inst,nullptr);
            if(!settings)return;
            scaleSettings(true);
            settingsGeometryReady=true;
            theme();
            localizeSettings();
        }
        startupStatus=startupTaskState(startWithWindows);
        SetDlgItemTextW(settings,224,tr(FAILED(startupStatus)?tr(L"Could not read the Windows startup task."):tr(L"Applies the next time the app starts.")));
        refreshSettings();
        ShowWindow(settings,IsIconic(settings)?SW_RESTORE:appWindowShowMode(settings,SW_SHOW));
        if(!pre::backgroundDesktopMovePending(settings))SetForegroundWindow(settings);
    }

    void rememberSettingsPlacement(){
        if(!settings||!settingsGeometryReady||IsIconic(settings))return;
        bool changed=rememberDialogPlacement(settings,c.options,"settings",true);
        if(!num(c.options,"settingsCompactLayout")){c.options["settingsCompactLayout"]="1";changed=true;}
        if(!num(c.options,"settingsNoProfileControls")){c.options["settingsNoProfileControls"]="1";changed=true;}
        if(changed&&!readOnly&&!quitting)save();
    }
    void scaleSettings(bool center=false);
    void layoutSettings();

    void populateCompatibilityExclusions(int selected=-1){
        if(!settings)return;
        auto combo=GetDlgItem(settings,SETTINGS_EXCLUSIONS);
        if(selected<0)selected=static_cast<int>(SendMessageW(combo,CB_GETCURSEL,0,0));
        SendMessageW(combo,CB_RESETCONTENT,0,0);
        for(auto name:compatibility::builtIns){auto text=std::wstring(name)+L" "+tr(L"(built-in)");SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text.c_str()));}
        for(const auto& name:compatibilityExclusions)SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));
        const int count=static_cast<int>(SendMessageW(combo,CB_GETCOUNT,0,0));
        if(count>0)SendMessageW(combo,CB_SETCURSEL,std::clamp(selected,0,count-1),0);
        refreshSettings();
    }
    void changeCompatibilityExclusions(std::vector<std::wstring> next,int selection){
        auto previous=compatibilityExclusions;auto old=c.options.find(compatibility::optionKey);
        const auto previousValue=old==c.options.end()?std::optional<std::string>{}:std::optional<std::string>{old->second};
        compatibilityExclusions=std::move(next);
        if(compatibilityExclusions.empty())c.options.erase(compatibility::optionKey);
        else c.options[compatibility::optionKey]=narrow(compatibility::serialize(compatibilityExclusions));
        if(!engine.persist()){
            compatibilityExclusions=std::move(previous);
            if(previousValue)c.options[compatibility::optionKey]=*previousValue;else c.options.erase(compatibility::optionKey);
            publishPrePlacement(engine);say(tr(L"Configuration was not saved — inspect Diagnostics."));return;
        }
        // Clear obsolete retry and lifecycle state without resetting other rules.
        engine.refreshCompatibilityExclusions();populateCompatibilityExclusions(selection);invalidate();
        say(tr(L"Compatibility exclusions saved. Restart the affected application."));
    }
    void addCompatibilityExclusion(){
        if(!permitted()||compatibilityExclusions.size()>=compatibility::capacity)return;
        const HWND owner=settings;
        Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
        if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.GetAddressOf()))))return;
        FILEOPENDIALOGOPTIONS flags{};COMDLG_FILTERSPEC types[]={{tr(L"Applications (*.exe)"),L"*.exe"}};
        if(FAILED(dialog->GetOptions(&flags))||FAILED(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR))||FAILED(dialog->SetFileTypes(ARRAYSIZE(types),types)))return;
        dialog->SetTitle(tr(L"Choose an application to exclude"));
        if(FAILED(dialog->Show(owner))||quitting||settings!=owner||readOnly)return;
        Microsoft::WRL::ComPtr<IShellItem> item;PWSTR raw{};
        if(FAILED(dialog->GetResult(item.GetAddressOf()))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))||!raw)return;
        struct FreePath {void operator()(wchar_t* p)const{CoTaskMemFree(p);}};
        std::unique_ptr<wchar_t,FreePath> selected(raw);
        const std::wstring name=std::filesystem::path(selected.get()).filename().wstring();
        auto next=compatibilityExclusions;
        if(!compatibility::add(next,name,executableEqual)){say(tr(L"This executable is already excluded or is not valid."));return;}
        const int index=static_cast<int>(std::size(compatibility::builtIns)+next.size()-1);
        changeCompatibilityExclusions(std::move(next),index);
    }
    void removeCompatibilityExclusion(){
        if(!permitted())return;
        const auto choice=SendDlgItemMessageW(settings,SETTINGS_EXCLUSIONS,CB_GETCURSEL,0,0);
        const auto fixed=static_cast<LRESULT>(std::size(compatibility::builtIns));
        if(choice<fixed||choice-fixed>=static_cast<LRESULT>(compatibilityExclusions.size()))return;
        auto next=compatibilityExclusions;next.erase(next.begin()+(choice-fixed));
        changeCompatibilityExclusions(std::move(next),static_cast<int>(choice));
    }
    void settingsCommand(int cmd){
        switch(cmd){
            case 101: toggle(); break;
            case 102: engine.execute(true); say(tr(L"Executed active profile.")); break;
            case 23: {std::wstring logs=std::wstring(L"miniWindowManager ")+appVersion+L"\r\n"+prePlacementDiagnostics()+L"\r\n"+virtualDesktopDiagnostics()+tr(L"\r\nHost engine events\r\n");for(const auto& line:engine.log)logs+=line+L"\r\n";logs=redactDiagnostic(std::move(logs));editText(settings,tr(L"Engine diagnostics (read only)"),logs);break;}
            case 24: if(permitted()){c.options["prePlacement"]=IsDlgButtonChecked(settings,24)==BST_CHECKED?"1":"0";save();say(num(c.options,"prePlacement")?tr(L"Instant placement enabled (where supported)."):tr(L"Instant placement disabled."));} break;
            case SETTINGS_TRAY_MENUS: {
                if(!permitted())break;
                const bool next=IsDlgButtonChecked(settings,cmd)==BST_CHECKED;
                if(next==excludeTrayMenus)break;
                const bool hadKey=c.options.contains(trayMenu::optionKey);
                const auto old=get(c.options,trayMenu::optionKey);
                c.options[trayMenu::optionKey]=next?"1":"0";
                excludeTrayMenus=next;
                if(!engine.persist()){
                    excludeTrayMenus=!next;
                    if(hadKey)c.options[trayMenu::optionKey]=old;
                    else c.options.erase(trayMenu::optionKey);
                    publishPrePlacement(engine);
                    say(tr(L"Configuration was not saved — inspect Diagnostics."));
                    break;
                }
                engine.refreshCompatibilityExclusions();
                break;
            }
            case SETTINGS_THEME: {
                const auto index=SendDlgItemMessageW(settings,SETTINGS_THEME,CB_GETCURSEL,0,0);
                constexpr const char* modes[]={"system","light","dark"};
                if(permitted()&&index>=0&&index<static_cast<LRESULT>(std::size(modes))){
                    c.options["theme"]=modes[index];theme();save();
                }
                break;
            }
            case SETTINGS_LANGUAGE:{
                const auto index=SendDlgItemMessageW(settings,SETTINGS_LANGUAGE,CB_GETCURSEL,0,0);
                constexpr const char* languages[]={"system","en","pt-PT"};
                if(permitted()&&index>=0&&index<static_cast<LRESULT>(std::size(languages))){
                    c.options["language"]=languages[index];setLanguage(languages[index]);localizeSettings();localizeMain();save();
                }
                break;
            }
            case SETTINGS_STARTUP:case SETTINGS_ADMIN:updateStartupSettings(cmd);break;
            case SETTINGS_OPEN_HOTKEY:beginOpenHotkeyRecording();break;
            case SETTINGS_ADD_EXCLUSION:addCompatibilityExclusion();break;
            case SETTINGS_REMOVE_EXCLUSION:removeCompatibilityExclusion();break;
        }
    }

    void trayMenu(){
        HMENU m=CreatePopupMenu();
        AppendMenuW(m,MF_STRING,1,tr(L"Open miniWindowManager"));
        AppendMenuW(m,MF_STRING,8,tr(L"Settings..."));
        AppendMenuW(m,MF_STRING,2,engine.enabled?tr(L"Pause engine"):tr(L"Enable engine"));
        AppendMenuW(m,MF_STRING,3,tr(L"Execute active profile"));
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        HMENU sub=CreatePopupMenu();
        if(sub){
            for(size_t i=0;i<c.profiles.size()&&i<PROFILE_LIMIT;i++){
                auto name=wide(get(c.profiles[i].options,"szGenName","Profile"));
                if(name.empty())name=tr(L"Profile");
                // Escape literal ampersands: profile names are data, not menu accelerators.
                for(size_t j=0;(j=name.find(L'&',j))!=std::wstring::npos;j+=2)name.insert(j,1,L'&');
                AppendMenuW(sub,MF_STRING|(i==engine.active?MF_CHECKED:0),100+static_cast<UINT>(i),name.c_str());
            }
            if(!AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(sub),tr(L"Profiles")))DestroyMenu(sub);
        }
        AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        AppendMenuW(m,MF_STRING,7,tr(L"Exit"));
        POINT p{};GetCursorPos(&p);SetForegroundWindow(h);
        // Keep the tray hierarchy native: USER32 owns submenu layout,
        // measurement and popup lifecycle, even when the main window is hidden.
        UINT cmd=TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,h,nullptr);
        DestroyMenu(m);PostMessageW(h,WM_NULL,0,0);
        if(cmd>=100&&static_cast<size_t>(cmd-100)<c.profiles.size())activate(cmd-100);
        else switch(cmd){case 1:show();break;case 2:toggle();break;case 3:engine.execute(true);break;case 7:exit();break;case 8:showSettings();break;}
    }

    void updateFonts(UINT dpi){
        currentDpi=dpi;
        auto previous=ui, previousBold=tabBold, previousRuleBold=ruleBold;ui=uiFont(dpi);tabBold=uiFont(dpi,FW_SEMIBOLD);ruleBold=uiFont(dpi,FW_BOLD);
        for(HWND child:{tabs,settingsBtn,list,searchEdit,newRuleBtn,statusBar,profileMore})if(child)SendMessageW(child,WM_SETFONT,(WPARAM)ui,TRUE);
        if(newRuleBtn)newRuleWidth=themeTargetLabelWidth(newRuleBtn);
        if(previous)DeleteObject(previous);if(previousBold)DeleteObject(previousBold);if(previousRuleBold)DeleteObject(previousRuleBold);
        if(profileEdit)SendMessageW(profileEdit,WM_SETFONT,reinterpret_cast<WPARAM>(ui),TRUE);
        if(statusBar)SendMessageW(statusBar,SB_SETMINHEIGHT,px(18),0);
        if(tabs){SendMessageW(tabs,TB_SETBUTTONSIZE,0,MAKELPARAM(px(24),px(29)));SendMessageW(tabs,TB_SETBUTTONWIDTH,0,MAKELPARAM(px(24),32767));SendMessageW(tabs,TB_SETPADDING,0,MAKELPARAM(px(18),px(6)));sizeProfileTabs();}
    }
    void sizeProfileTabs(){
        if(!tabs)return;
        HDC dc=GetDC(tabs);if(!dc)return;
        auto old=SelectObject(dc,tabBold?tabBold:ui);tabContentWidth=0;
        for(size_t i=0;i<renderedTabs.size()&&i<PROFILE_LIMIT;++i){
            SIZE extent{};const auto& name=renderedTabs[i];GetTextExtentPoint32W(dc,name.c_str(),static_cast<int>(name.size()),&extent);
            TBBUTTONINFOW bi{};bi.cbSize=sizeof bi;bi.dwMask=TBIF_SIZE;bi.cx=static_cast<WORD>(std::clamp(int(extent.cx)+px(18),px(24),32767));
            SendMessageW(tabs,TB_SETBUTTONINFOW,PROFILE_FIRST+static_cast<int>(i),reinterpret_cast<LPARAM>(&bi));tabContentWidth+=bi.cx;
        }
        SelectObject(dc,old);ReleaseDC(tabs,dc);
        if(!renderedTabs.empty()){RECT last{};if(SendMessageW(tabs,TB_GETITEMRECT,std::min(renderedTabs.size(),size_t(PROFILE_LIMIT))-1,reinterpret_cast<LPARAM>(&last)))tabContentWidth=std::max(tabContentWidth,int(last.right));}
    }
    void refreshProfileTabs(std::vector<std::wstring> names){
        const bool changed=names!=renderedTabs;
        if(changed){
            SendMessageW(tabs,WM_SETREDRAW,FALSE,0);
            while(SendMessageW(tabs,TB_BUTTONCOUNT,0,0)>0)if(!SendMessageW(tabs,TB_DELETEBUTTON,0,0))break;
            renderedTabs=std::move(names);
            for(size_t i=0;i<renderedTabs.size()&&i<PROFILE_LIMIT;++i){
                // The toolbar copies the text into its own storage via TB_ADDSTRING.
                auto name=renderedTabs[i];name.push_back(L'\0');
                auto str=SendMessageW(tabs,TB_ADDSTRINGW,0,reinterpret_cast<LPARAM>(name.c_str()));
                TBBUTTON b{};b.iBitmap=I_IMAGENONE;b.idCommand=PROFILE_FIRST+static_cast<int>(i);b.fsState=TBSTATE_ENABLED;b.fsStyle=BTNS_BUTTON|BTNS_SHOWTEXT|BTNS_NOPREFIX|BTNS_AUTOSIZE;b.iString=str;
                SendMessageW(tabs,TB_ADDBUTTONS,1,reinterpret_cast<LPARAM>(&b));
            }
            SendMessageW(tabs,TB_AUTOSIZE,0,0);sizeProfileTabs();SendMessageW(tabs,WM_SETREDRAW,TRUE,0);
        }
        if(changed||renderedActiveTab!=engine.active){
            renderedActiveTab=engine.active;sizeProfileTabs();InvalidateRect(tabs,nullptr,TRUE);
        }
        if(changed)layoutChildControls();
    }
    LRESULT drawProfileTab(NMTBCUSTOMDRAW* d){
        if(d->nmcd.dwDrawStage==CDDS_PREPAINT){
            RECT client{};GetClientRect(tabs,&client);FillRect(d->nmcd.hdc,&client,themeBrush(COLOR_BTNFACE));
            return CDRF_NOTIFYITEMDRAW;
        }
        if(d->nmcd.dwDrawStage!=CDDS_ITEMPREPAINT)return CDRF_DODEFAULT;
        auto idx=static_cast<size_t>(d->nmcd.dwItemSpec-PROFILE_FIRST);if(idx>=renderedTabs.size())return CDRF_DODEFAULT;
        const bool active=idx==engine.active;
        RECT face=d->nmcd.rc,client{};GetClientRect(tabs,&client);
        face.top=client.top;face.bottom=client.bottom;
        themeTab(d->nmcd.hdc,face,currentDpi,renderedTabs[idx],active&&tabBold?tabBold:ui,active,
                 (d->nmcd.uItemState&(CDIS_HOT|CDIS_SELECTED))!=0,0);
        return CDRF_SKIPDEFAULT;
    }
    void profileMenu(){
        HMENU menu=CreatePopupMenu();if(!menu)return;
        for(size_t i=0;i<c.profiles.size()&&i<PROFILE_LIMIT;++i){auto name=wide(get(c.profiles[i].options,"szGenName","Profile"));std::wstring escaped;for(auto ch:name){escaped+=ch;if(ch==L'&')escaped+=ch;}AppendMenuW(menu,MF_STRING|(i==engine.active?MF_CHECKED:0),PROFILE_FIRST+static_cast<UINT>(i),escaped.c_str());}
        RECT r{};GetWindowRect(profileMore,&r);auto cmd=themeMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,r.left,r.bottom,h);DestroyMenu(menu);
        if(cmd>=PROFILE_FIRST&&static_cast<size_t>(cmd-PROFILE_FIRST)<c.profiles.size()&&static_cast<size_t>(cmd-PROFILE_FIRST)!=engine.active)activate(cmd-PROFILE_FIRST);
    }
    std::wstring ruleTitle(const Fields& r){auto n=wide(get(r,"name","Rule"));return n.empty()?tr(L"Rule"):n;}
    std::wstring createdText(const Fields& r){
        auto ms=ruleCreatedAt(r);if(!ms||ms>253402300799999ULL)return L"—";
        ULARGE_INTEGER t{};t.QuadPart=ms*10000ULL+116444736000000000ULL;
        FILETIME ft{t.LowPart,t.HighPart};SYSTEMTIME utc{},local{};
        if(!FileTimeToSystemTime(&ft,&utc)||!SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local))return L"—";
        wchar_t date[80]{},time[40]{};
        if(!GetDateFormatEx(portuguese()?L"pt-PT":LOCALE_NAME_USER_DEFAULT,DATE_SHORTDATE,&local,nullptr,date,80,nullptr))return L"—";
        GetTimeFormatEx(portuguese()?L"pt-PT":LOCALE_NAME_USER_DEFAULT,TIME_NOSECONDS,&local,nullptr,time,40);
        return std::wstring(date)+L" "+time;
    }
    int px(int n) const {return MulDiv(n,currentDpi,96);}
    void paintMainBackground(HDC dc){
        RECT area{};GetClientRect(h,&area);
        bufferedDraw(dc,area,[&](HDC paint){
            themeFill(paint,area,themeColor(COLOR_BTNFACE));
            if(!highContrast&&!IsRectEmpty(&ruleListFrame))themeFieldFrame(paint,ruleListFrame,currentDpi);
        });
    }
    void layoutChildControls(){
        if(!list||!tabs||!statusBar||!profileMore)return;
        RECT r{};GetClientRect(h,&r);int w=r.right,ht=r.bottom;
        int m=px(10),gap=px(6),top=px(29),buttonW=px(100),statusH=px(27),searchH=px(26);
        int listY=m+top+gap,statusY=ht-statusH,searchY=statusY-gap-searchH;
        const int newRuleW=std::min(newRuleWidth>0?newRuleWidth:px(140),std::max(1,w-2*m-gap-px(80)));
        int tabW=std::max(1,w-2*m-buttonW-gap),moreW=px(30);
        bool overflow=tabContentWidth>tabW||renderedTabs.size()>PROFILE_LIMIT;
        // Keep the decorative frame outside the native list HWND. Its scroll
        // range and item viewport must be calculated from the same geometry.
        RECT frame{m,listY,std::max(m+1,w-m),std::max(listY+1,searchY-gap)};
        const int inset=highContrast?0:std::max(0,std::min({px(5),int(frame.right-frame.left-1)/2,int(frame.bottom-frame.top-1)/2}));
        const bool frameChanged=!EqualRect(&ruleListFrame,&frame);
        if(frameChanged){InvalidateRect(h,&ruleListFrame,FALSE);ruleListFrame=frame;InvalidateRect(h,&ruleListFrame,FALSE);}
        struct Placement{HWND child;int x,y,w,h;bool visible;};
        Placement positions[]={
            {tabs,m,m,tabW-(overflow?moreW+gap:0),top,true},
            {profileMore,m+tabW-moreW,m,moreW,top,overflow},
            {settingsBtn,w-m-buttonW,m,buttonW,top,true},
            {list,m+inset,listY+inset,int(frame.right-frame.left)-2*inset,int(frame.bottom-frame.top)-2*inset,true},
            {searchEdit,m,searchY,w-2*m-newRuleW-gap,searchH,true},
            {newRuleBtn,w-m-newRuleW,searchY,newRuleW,searchH,true},
            {statusBar,0,statusY,w,statusH,true}};
        constexpr UINT flags=SWP_NOZORDER|SWP_NOACTIVATE;
        auto stateFlags=[&](const Placement& p){bool was=(GetWindowLongPtrW(p.child,GWL_STYLE)&WS_VISIBLE)!=0;return flags|(was==p.visible?0u:p.visible?SWP_SHOWWINDOW:SWP_HIDEWINDOW);};
        // Compare coordinates in parent client space and don't repaint unchanged controls.
        std::vector<Placement> changed;for(auto p:positions){
            p.w=std::max(1,p.w);p.h=std::max(1,p.h);RECT old{};GetWindowRect(p.child,&old);MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&old),2);
            bool visible=(GetWindowLongPtrW(p.child,GWL_STYLE)&WS_VISIBLE)!=0;
            if(old.left!=p.x||old.top!=p.y||old.right-old.left!=p.w||old.bottom-old.top!=p.h||visible!=p.visible)changed.push_back(p);
        }
        if(!changed.empty()){
            HDWP batch=BeginDeferWindowPos(static_cast<int>(changed.size()));
            for(auto& p:changed){if(!batch)break;batch=DeferWindowPos(batch,p.child,nullptr,p.x,p.y,p.w,p.h,stateFlags(p));}
            if(!batch||!EndDeferWindowPos(batch))for(auto& p:changed)SetWindowPos(p.child,nullptr,p.x,p.y,p.w,p.h,stateFlags(p));
        }
        RECT lr{};GetClientRect(list,&lr);
        const int date=px(std::clamp(num(c.options,"ruleColumn1",154),40,2000));
        const int active=px(std::clamp(num(c.options,"ruleUseColumnWidth",148),100,2000));
        const int name=c.options.count("ruleColumn0")?px(std::clamp(num(c.options,"ruleColumn0",300),70,4000)):std::max(px(100),int(lr.right)-date-active-1);
        const int widths[]={name,date,active};
        sizingColumns=true;bool columnsChanged=false;
        for(int col=0;col<3;col++)if(bodyColumnResize.column<0&&ListView_GetColumnWidth(list,col)!=widths[col]){ListView_SetColumnWidth(list,col,widths[col]);columnsChanged=true;}
        sizingColumns=false;if(columnsChanged){InvalidateRect(list,nullptr,TRUE);if(auto header=ListView_GetHeader(list))InvalidateRect(header,nullptr,FALSE);}
        positionProfileEdit();
        // Explicitly end the version part before the native sizing grip. A -1
        // right edge extends to the control edge, where the grip can clip text.
        RECT sr{};GetClientRect(statusBar,&sr);
        const int grip=IsZoomed(h)?0:std::max(px(18),GetSystemMetricsForDpi(SM_CXVSCROLL,currentDpi));
        const int right=std::max(2,static_cast<int>(sr.right)-grip-px(6));
        int parts[]={std::max(1,right-px(115)),right},oldParts[2]{};
        if(SendMessageW(statusBar,SB_GETPARTS,2,reinterpret_cast<LPARAM>(oldParts))!=2||oldParts[0]!=parts[0]||oldParts[1]!=parts[1])
            SendMessageW(statusBar,SB_SETPARTS,2,reinterpret_cast<LPARAM>(parts));
        // Native controls invalidate only their changed regions. Do not redraw the entire tree on WM_SIZE.
    }
    void rememberColumn(int col,int width){
        if(sizingColumns||col<0||col>=3)return;
        const auto key=col==2?"ruleUseColumnWidth":"ruleColumn"+std::to_string(col);
        c.options[key]=std::to_string(std::clamp(MulDiv(width>0?width:ListView_GetColumnWidth(list,col),96,currentDpi),col==0?70:col==2?100:40,col==0?4000:2000));
        if(!readOnly)save();layoutChildControls();invalidateRuleBody();
    }
    void updateSortArrow(){
        HWND header=ListView_GetHeader(list);if(!header)return;
        int sorted=num(c.options,"ruleSort",-1);bool desc=num(c.options,"ruleSortDescending")!=0;
        for(int i=0;i<3;++i){HDITEMW hd{};hd.mask=HDI_FORMAT;if(Header_GetItem(header,i,&hd)){auto old=hd.fmt;hd.fmt&=~(HDF_SORTUP|HDF_SORTDOWN);if(i==sorted)hd.fmt|=desc?HDF_SORTDOWN:HDF_SORTUP;if(old!=hd.fmt){Header_SetItem(header,i,&hd);InvalidateRect(header,nullptr,FALSE);}}}
    }
    void restoreColumnOrder(){
        const auto stored=get(c.options,"ruleColumnOrder","012");
        if(stored.size()!=3)return;
        int order[3]{};
        unsigned seen=0;
        for(int i=0;i<3;++i){
            const int column=stored[i]-'0';
            if(column<0||column>=3||(seen&(1u<<column)))return;
            seen|=1u<<column;
            order[i]=column;
        }
        ListView_SetColumnOrderArray(list,3,order);
    }
    void rememberColumnOrder(){
        int order[3]{};
        if(!ListView_GetColumnOrderArray(list,3,order))return;
        std::string stored;
        for(int column:order)stored+=static_cast<char>('0'+column);
        c.options["ruleColumnOrder"]=stored;
        if(!readOnly)save();
        invalidateRuleBody();
        if(auto header=ListView_GetHeader(list))InvalidateRect(header,nullptr,FALSE);
    }
    // The header owns the extra strip so the native report control accounts
    // for it in item rectangles, hit testing and the vertical scroll range.
    int ruleHeaderGap() const {return px(4);}
    RECT ruleHeaderContent(RECT area) const {
        area.bottom=std::max<LONG>(area.top,area.bottom-ruleHeaderGap());
        return area;
    }
    RECT useFilterRect(HWND header) const {
        RECT column{};
        if(!Header_GetItemRect(header,2,&column))return {};
        column=ruleHeaderContent(column);
        const int size=std::min(px(22),static_cast<int>(column.bottom-column.top));
        return {column.right-size,column.top,column.right,column.bottom};
    }
    // Reserve the column divider for native resizing, and keep the two
    // actions inside the logical Rules column even after column reordering.
    RECT categoryHeaderRect(HWND header,int action) const {
        RECT column{};
        if(action<0||action>1||!Header_GetItemRect(header,0,&column))return {};
        column=ruleHeaderContent(column);
        const int size=std::min(px(19),int(column.bottom-column.top)-px(2));
        const int right=int(column.right)-px(5)-(1-action)*(size+px(2));
        if(size<px(10)||right-size<column.left)return {};
        const int top=int(column.top)+(int(column.bottom-column.top)-size)/2;
        return {right-size,top,right,top+size};
    }
    void setAllCategoriesCollapsed(bool collapsed){
        if(!permitted()||!engine.config||quitting)return;
        const auto cats=categories::read(profile());
        if(std::none_of(cats.begin(),cats.end(),[&](const auto& cat){return cat.collapsed!=collapsed;}))return;
        cancelRuleDrag();cancelRename();
        auto& extra=profile().extra;auto previous=extra;
        for(const auto& cat:cats)extra[categories::key(cat.id,"collapsed")]=collapsed?"1":"0";
        if(!engine.persist()){
            extra=std::move(previous);
            say(tr(L"Configuration was not saved — inspect Diagnostics."));return;
        }
        // A single buffered refresh; the engine's rules and order are untouched.
        refresh();
    }
    void toggleUseFilter(){
        cancelRuleDrag();
        c.options["onlyRulesInUse"]=num(c.options,"onlyRulesInUse")?"0":"1";
        if(!readOnly)save();
        invalidate();
        if(auto header=ListView_GetHeader(list))InvalidateRect(header,nullptr,FALSE);
    }
    void sortBy(int col){
        if(col<0||col>2)return;
        cancelRuleDrag();
        const bool same=num(c.options,"ruleSort",-1)==col;
        const bool descending=num(c.options,"ruleSortDescending")!=0;
        c.options["ruleSort"]=std::to_string(col!=2&&same&&descending?-1:col);
        c.options["ruleSortDescending"]=same&&!descending?"1":"0";
        if(!readOnly)save();
        invalidate();
    }
    int categoryAt(int row) const {
        return renderedProfile==engine.active&&row>=0&&static_cast<size_t>(row)<renderedRows.size()&&renderedRows[row].folder?renderedRows[row].category:0;
    }
    int selectedCategory() const {
        int row=ListView_GetNextItem(list,-1,LVNI_FOCUSED|LVNI_SELECTED);
        if(row<0)row=ListView_GetNextItem(list,-1,LVNI_SELECTED);
        return categoryAt(row);
    }
    std::wstring cleanCategoryName(std::wstring text){
        const auto first=text.find_first_not_of(L" \t\r\n"),last=text.find_last_not_of(L" \t\r\n");
        if(first==std::wstring::npos)return {};
        text=text.substr(first,last-first+1);for(auto& ch:text)if(ch==L'\r'||ch==L'\n'||ch==L'\t')ch=L' ';
        return text;
    }
    bool categoryNameAvailable(const std::vector<categories::Category>& cats,const std::wstring& name,int except=0){
        if(name.empty())return false;
        for(const auto& cat:cats)if(cat.id!=except&&lower(wide(cat.name))==lower(name))return false;
        return true;
    }
    void toggleCategory(int id){
        if(!permitted())return;
        auto cats=categories::read(profile());auto cat=categories::find(cats,id);if(!cat)return;
        cancelRuleDrag();cancelRename();
        auto& extra=profile().extra;auto key=categories::key(id,"collapsed");auto previous=get(extra,key,"0");
        extra[key]=cat->collapsed?"0":"1";
        if(!engine.persist()){extra[key]=previous;say(tr(L"Configuration was not saved — inspect Diagnostics."));return;}
        pendingCategorySelection=id;refresh();
    }
    void addCategory(){
        if(!permitted())return;cancelRuleDrag();cancelRename();const size_t active=engine.active;
        std::wstring name=tr(L"New category");if(!editText(h,tr(L"Add new category"),name,true)||quitting||engine.active!=active)return;
        name=cleanCategoryName(std::move(name));auto cats=categories::read(profile());
        if(!categoryNameAvailable(cats,name)){say(tr(L"Category name is empty or already exists."));return;}
        auto old=profile().extra;int id=categories::add(profile(),narrow(name));if(!id)return;
        if(!engine.persist()){profile().extra=std::move(old);say(tr(L"Configuration was not saved — inspect Diagnostics."));return;}
        SetWindowTextW(searchEdit,L"");pendingCategorySelection=id;say(tr(L"Category added."));refresh();
    }
    void renameCategory(int id){
        if(!permitted())return;auto cats=categories::read(profile());auto cat=categories::find(cats,id);if(!cat)return;
        cancelRuleDrag();cancelRename();const size_t active=engine.active;std::wstring name=wide(cat->name);
        if(!editText(h,tr(L"Rename category"),name,true)||quitting||engine.active!=active)return;
        name=cleanCategoryName(std::move(name));cats=categories::read(profile());cat=categories::find(cats,id);if(!cat)return;
        if(!categoryNameAvailable(cats,name,id)){say(tr(L"Category name is empty or already exists."));return;}
        auto key=categories::key(id,"name"),old=cat->name;profile().extra[key]=narrow(name);
        if(!engine.persist()){profile().extra[key]=old;say(tr(L"Configuration was not saved — inspect Diagnostics."));return;}
        pendingCategorySelection=id;say(tr(L"Category renamed."));refresh();
    }
    void deleteCategory(int id){
        if(!permitted())return;auto cats=categories::read(profile());if(!categories::find(cats,id))return;
        cancelRuleDrag();cancelRename();const size_t active=engine.active;
        if(themedMessage(h,tr(L"Delete this category? Its rules will be kept."),tr(L"Delete category"),MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES||quitting||engine.active!=active)return;
        cats=categories::read(profile());if(!categories::find(cats,id))return;
        auto& p=profile();auto old=p.extra;auto oldOptions=p.options;std::vector<size_t> members;for(size_t i=0;i<p.rules.size();++i)if(categories::membership(p,cats,i)==id)members.push_back(i);
        auto order=orderedRules();auto roots=categories::roots(p,cats,order);auto pos=std::find(roots.begin(),roots.end(),categories::Node{SIZE_MAX,id});if(pos!=roots.end())roots.erase(pos);
        // Releasing members must not reorder the rules or discard the other folders.
        // Insert freed rules before their next root neighbour in the existing sort.
        for(size_t i=0;i<order.size();++i)if(categories::membership(p,cats,order[i])==id){
            auto next=roots.end();for(size_t j=i+1;j<order.size();++j){next=std::find(roots.begin(),roots.end(),categories::Node{order[j],0});if(next!=roots.end())break;}
            roots.insert(next,{order[i],0});
        }
        categories::remove(p,id);
        categories::saveSlots(p,roots);
        if(!engine.persist()){p.extra=std::move(old);p.options=std::move(oldOptions);for(auto i:members)categories::setMembership(p.rules[i],id);say(tr(L"Configuration was not saved — inspect Diagnostics."));return;}
        pendingCategorySelection=0;sel=-1;say(tr(L"Category deleted."));refresh();
    }
    size_t indexAt(int row) const {if(row<0)return SIZE_MAX;LVITEMW item{};item.mask=LVIF_PARAM;item.iItem=row;return ListView_GetItem(list,&item)?static_cast<size_t>(item.lParam):SIZE_MAX;}
    std::vector<size_t> selectedIndices() const {std::vector<size_t> out;if(!list||renderedProfile!=engine.active)return out;for(int row=-1;(row=ListView_GetNextItem(list,row,LVNI_SELECTED))>=0;){auto i=indexAt(row);if(i<profile().rules.size())out.push_back(i);}return out;}
    size_t selectedIndex() const {int row=ListView_GetNextItem(list,-1,LVNI_FOCUSED|LVNI_SELECTED);if(row<0)row=ListView_GetNextItem(list,-1,LVNI_SELECTED);return indexAt(row);}
    void cancelRename(){finishProfileRename(false);if(list&&ListView_GetEditControl(list))SendMessageW(list,LVM_CANCELEDITLABEL,0,0);renameProfileIndex=renameRuleIndex=SIZE_MAX;}
    // The native label edit assumes the default list-view text position.
    // Our owner-drawn rows have a custom application icon and indentation.
    // Use the same geometry as paintRuleRow, and span the text column so
    // native autosizing cannot expose an old label as the new name shrinks.
    bool ruleRenameRect(int row,RECT& result) const {
        RECT bounds{},column{},client{};auto header=ListView_GetHeader(list);
        if(row<0||!header||!Header_GetItemRect(header,0,&column)||
           !ListView_GetItemRect(list,row,&bounds,LVIR_BOUNDS)||!GetClientRect(list,&client))return false;
        MapWindowPoints(header,list,reinterpret_cast<POINT*>(&column),2);
        const LONG textLeft=ruleIconLeft(row,column.left)+px(16)+px(6);
        result={std::max(client.left,textLeft-px(3)),bounds.top,std::min(client.right,column.right-px(2)),bounds.bottom};
        return result.right>result.left+px(8)&&result.bottom>result.top;
    }
    void beginRename(size_t idx){
        if(!permitted()||idx>=profile().rules.size()||renderedProfile!=engine.active)return;
        for(int i=0;i<ListView_GetItemCount(list);++i)if(indexAt(i)==idx){
            SetFocus(list);ListView_EnsureVisible(list,i,FALSE);explicitRename=true;
            auto edit=ListView_EditLabel(list,i);explicitRename=false;
            if(edit&&IsWindow(edit)&&renameRuleIndex==idx){
                SetWindowSubclass(edit,ruleRenameProc,1,static_cast<DWORD_PTR>(i));
                RECT r{};if(ruleRenameRect(i,r))SetWindowPos(edit,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
                ListView_RedrawItems(list,i,i);
                InvalidateRect(edit,nullptr,FALSE);
            }
            return;
        }
    }
    LRESULT onBeginRename(NMLVDISPINFOW* info){
        auto idx=indexAt(info->item.iItem);
        if(!explicitRename||readOnly||renderedProfile!=engine.active||idx>=profile().rules.size())return TRUE;
        renameProfileIndex=engine.active;renameRuleIndex=idx;
        if(auto edit=ListView_GetEditControl(list)){
            themeControl(edit);
            SetWindowTextW(edit,ruleTitle(profile().rules[idx]).c_str());
            SendMessageW(edit,EM_LIMITTEXT,4096,0);SendMessageW(edit,EM_SETSEL,0,-1);
        }
        return FALSE;
    }
    LRESULT onEndRename(NMLVDISPINFOW* info){
        const auto idx=renameRuleIndex,prof=renameProfileIndex;renameProfileIndex=renameRuleIndex=SIZE_MAX;
        invalidate();
        if(info->item.iItem>=0)ListView_RedrawItems(list,info->item.iItem,info->item.iItem);
        if(!info->item.pszText||readOnly||prof!=engine.active||idx!=indexAt(info->item.iItem)||idx>=profile().rules.size())return FALSE;
        std::wstring name=info->item.pszText;
        auto first=name.find_first_not_of(L" \t\r\n"),last=name.find_last_not_of(L" \t\r\n");
        if(first==std::wstring::npos){say(tr(L"Rule name cannot be empty."));return FALSE;}
        name=name.substr(first,last-first+1);
        auto& rule=profile().rules[idx];if(get(rule,"name")==narrow(name))return FALSE;
        rule["name"]=narrow(name);sel=static_cast<int>(idx);save();say(tr(L"Rule renamed."));
        // Refresh updates the displayed label and re-sorts after the native editor closes.
        return FALSE;
    }
    RECT ruleListBody() const {
        RECT area{};
        GetClientRect(list,&area);
        if(auto header=ListView_GetHeader(list)){
            RECT heading{};
            GetClientRect(header,&heading);
            MapWindowPoints(header,list,reinterpret_cast<POINT*>(&heading),2);
            area.top=std::max(area.top,heading.bottom);
        }
        return area;
    }
    void invalidateRuleBody(){
        if(!list)return;
        const auto area=ruleListBody();
        InvalidateRect(list,&area,FALSE);
    }
    // Use the very same header rectangles as paintRuleSeparators. This also
    // handles reordered columns, horizontal scrolling and empty list space.
    int bodyColumnAt(POINT point,bool includeHeaderGap=false) const {
        if(!list||ruleDrag.source>=0||armedDragRow>=0||ListView_GetEditControl(list))return -1;
        RECT area=ruleListBody();
        if(includeHeaderGap)area.top-=ruleHeaderGap();
        if(!PtInRect(&area,point))return -1;
        const HWND header=ListView_GetHeader(list);if(!header)return -1;
        const int slop=std::max(3,px(4));
        int best=-1,bestDistance=slop+1;
        for(int col=0;col<Header_GetItemCount(header);++col){
            RECT column{};if(!Header_GetItemRect(header,col,&column))continue;
            MapWindowPoints(header,list,reinterpret_cast<POINT*>(&column),2);
            if(column.right<=area.left||column.right-px(1)>=area.right)continue;
            const int distance=std::abs(int(point.x-column.right+px(1)));
            if(distance<bestDistance){best=col;bestDistance=distance;}
        }
        return best;
    }
    bool beginBodyColumnResize(POINT point,bool includeHeaderGap=false){
        if(bodyColumnResize.column>=0||GetCapture())return false;
        const int col=bodyColumnAt(point,includeHeaderGap);if(col<0||col>=3)return false;
        const int width=ListView_GetColumnWidth(list,col);if(width<=0)return false;
        ClientToScreen(list,&point);
        SetFocus(list);
        bodyColumnResize={col,int(point.x),width};
        SetCapture(list);
        if(GetCapture()!=list){bodyColumnResize={};return false;}
        SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));
        return true;
    }
    void setBodyColumnWidth(int col,int width){
        if(!list||ListView_GetColumnWidth(list,col)==width)return;
        // Keep native column/scrollbar geometry authoritative. Its existing
        // header notifications invalidate the buffered painters without erase.
        ListView_SetColumnWidth(list,col,width);
        invalidateRuleBody();
        if(auto header=ListView_GetHeader(list))InvalidateRect(header,nullptr,FALSE);
    }
    void moveBodyColumnResize(POINT point){
        if(bodyColumnResize.column<0)return;
        ClientToScreen(list,&point);
        const auto drag=bodyColumnResize;
        const int delta=int(point.x)-drag.startX;
        // Identical limits to the stored/native column widths; leave an
        // unusually wide automatic column intact if no movement occurred.
        const int width=delta==0?drag.startWidth:std::clamp(drag.startWidth+delta,
            px(drag.column==0?70:drag.column==2?100:40),px(drag.column==0?4000:2000));
        setBodyColumnWidth(drag.column,width);
    }
    bool finishBodyColumnResize(bool commit){
        if(bodyColumnResize.column<0)return false;
        const auto drag=bodyColumnResize;
        const int width=ListView_GetColumnWidth(list,drag.column);
        if(!commit)setBodyColumnWidth(drag.column,drag.startWidth);
        // Clear before releasing capture; WM_CAPTURECHANGED is synchronous.
        bodyColumnResize={};
        if(GetCapture()==list)ReleaseCapture();
        if(commit&&width!=drag.startWidth)rememberColumn(drag.column,width);
        invalidate();
        return true;
    }
    // Owner-drawn full-width rows can extend beyond the native label hit area.
    int dragRowAt(POINT point) const {
        const auto area=ruleListBody();
        if(!PtInRect(&area,point))return -1;
        RECT first{};const int top=ListView_GetTopIndex(list);
        if(top<0||!ListView_GetItemRect(list,top,&first,LVIR_BOUNDS)||first.bottom<=first.top||point.y<first.top)return -1;
        const int row=top+(point.y-first.top)/(first.bottom-first.top);
        return row>=0&&static_cast<size_t>(row)<renderedRows.size()&&row<ListView_GetItemCount(list)?row:-1;
    }
    int categoryArrowAt(POINT point) const {
        if(!list||initializing||refreshing||renderedProfile!=engine.active||
           ruleDrag.source>=0||armedDragRow>=0||bodyColumnResize.column>=0||ListView_GetEditControl(list))return 0;
        const int row=dragRowAt(point);
        const int category=categoryAt(row);if(!category)return 0;
        RECT column{},bounds{};const HWND header=ListView_GetHeader(list);
        if(!header||!Header_GetItemRect(header,0,&column)||!ListView_GetItemRect(list,row,&bounds,LVIR_BOUNDS))return 0;
        MapWindowPoints(header,list,reinterpret_cast<POINT*>(&column),2);
        // Use the entire row height and a four-DIP horizontal slop, ending
        // at the folder's left edge. This never steals a folder/title drag.
        const LONG arrowLeft=column.left+categoryArrowInset();
        RECT hit{std::max<LONG>(column.left,arrowLeft-px(4)),bounds.top,
                 std::min<LONG>(column.right,column.left+categoryFolderInset()),bounds.bottom};
        return PtInRect(&hit,point)?category:0;
    }
    bool beginCategoryArrow(POINT point,bool doubleClick){
        if(GetCapture())return false;
        const int category=categoryArrowAt(point);if(!category)return false;
        SetFocus(list);
        // A double click on the arrow must not undo the first click.
        categoryArrowPressed=true;pressedCategory=doubleClick?0:category;
        pressedCategoryProfile=engine.active;
        SetCapture(list);
        if(GetCapture()!=list){categoryArrowPressed=false;pressedCategory=0;pressedCategoryProfile=SIZE_MAX;return true;}
        return true;
    }
    void finishCategoryArrow(bool commit,POINT point={}){
        if(!categoryArrowPressed)return;
        const int category=pressedCategory;
        const bool same=commit&&category&&pressedCategoryProfile==engine.active&&categoryArrowAt(point)==category;
        categoryArrowPressed=false;pressedCategory=0;pressedCategoryProfile=SIZE_MAX;
        if(GetCapture()==list)ReleaseCapture();
        if(same)toggleCategory(category);
    }
    bool armGroupDrag(POINT point,WPARAM modifiers){
        if(readOnly||refreshing||initializing||renderedProfile!=engine.active||ListView_GetEditControl(list))return false;
        const int row=dragRowAt(point);
        if(row<0||ListView_GetSelectedCount(list)<2||!(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED))return false;
        armedDragSelection.assign(renderedRows.size(),false);
        for(int i=-1;(i=ListView_GetNextItem(list,i,LVNI_SELECTED))>=0;)
            if(static_cast<size_t>(i)<armedDragSelection.size())armedDragSelection[i]=true;
        armedDragRow=row;armedDragPoint=point;armedDragModifiers=modifiers&(MK_CONTROL|MK_SHIFT);
        armedDragAnchor=ListView_GetSelectionMark(list);
        SetFocus(list);SetCapture(list);
        if(GetCapture()==list)return true;
        armedDragRow=-1;armedDragSelection.clear();return false;
    }
    void beginRuleDrag(int source,POINT point,std::vector<bool> selection={}){
        if(readOnly||ruleDrag.source>=0||source<0||renderedRows.size()<2||
           static_cast<size_t>(source)>=renderedRows.size()||ListView_GetEditControl(list))return;
        RECT row{};
        if(!ListView_GetItemRect(list,source,&row,LVIR_BOUNDS)||row.bottom<=row.top)return;
        if(!SetTimer(h,RULE_DRAG_TIMER,16,nullptr))return;
        ruleDrag.source=ruleDrag.target=source;
        ruleDrag.categoryMode=!categories::read(profile()).empty();
        ruleDrag.height=row.bottom-row.top;
        ruleDrag.offset=std::clamp(int(point.y-row.top),0,ruleDrag.height-1);
        ruleDrag.pointer=point;ruleDrag.floating=row.top;ruleDrag.hit=source;
        ruleDrag.frame=ruleDrag.scroll=GetTickCount64();
        ruleDrag.positions.resize(renderedRows.size());
        std::iota(ruleDrag.positions.begin(),ruleDrag.positions.end(),0.0);
        if(selection.size()==renderedRows.size()){ruleDrag.manualCapture=true;ruleDrag.selected=std::move(selection);}
        else{
            ruleDrag.selected.resize(renderedRows.size());
            for(int i=0;i<static_cast<int>(renderedRows.size());++i)
                ruleDrag.selected[i]=(ListView_GetItemState(list,i,LVIS_SELECTED)&LVIS_SELECTED)!=0;
        }
        // The native drag notification may originate from an unselected row.
        if(!ruleDrag.selected[source]){std::fill(ruleDrag.selected.begin(),ruleDrag.selected.end(),false);ruleDrag.selected[source]=true;}
        ruleDrag.group=std::count(ruleDrag.selected.begin(),ruleDrag.selected.end(),true)>1;
        std::vector<categories::Node> nodes;nodes.reserve(renderedRows.size());
        for(const auto& r:renderedRows)nodes.push_back({r.folder?SIZE_MAX:r.index,r.category});
        ruleDrag.moving=categories::movingRows(nodes,ruleDrag.selected);
        ruleDrag.span=static_cast<int>(ruleDrag.moving.size());
        for(int i:ruleDrag.moving)ruleDrag.hasFolder|=renderedRows[i].folder;
        const int sourceOffset=static_cast<int>(std::lower_bound(ruleDrag.moving.begin(),ruleDrag.moving.end(),source)-ruleDrag.moving.begin());
        ruleDrag.offset+=sourceOffset*ruleDrag.height;
        ruleDrag.floating=row.top-sourceOffset*ruleDrag.height;
        ruleDrag.target=ruleDrag.moving.front();
        if(GetCapture()!=list)SetCapture(list);
        if(GetCapture()!=list){cancelRuleDrag();return;}
        SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));
        invalidateRuleBody();
    }
    bool cancelRuleDrag(){
        const bool armed=armedDragRow>=0;armedDragRow=-1;armedDragSelection.clear();
        if(ruleDrag.source<0){if(armed){if(GetCapture()==list)ReleaseCapture();invalidate();}return armed;}
        ruleDrag={};
        KillTimer(h,RULE_DRAG_TIMER);
        if(GetCapture()==list)ReleaseCapture();
        invalidateRuleBody();
        invalidate();
        return true;
    }
    void moveRuleDrag(POINT point){
        if(ruleDrag.source<0||ruleDrag.dropping)return;
        ruleDrag.pointer=point;
        RECT first{};
        if(!ListView_GetItemRect(list,0,&first,LVIR_BOUNDS))return;
        const auto area=ruleListBody();
        const int top=std::clamp(int(point.y)-ruleDrag.offset,int(area.top)-(ruleDrag.span-1)*ruleDrag.height,
                                 std::max(int(area.top),int(area.bottom)-ruleDrag.height));
        ruleDrag.floating=top;
        if(ruleDrag.categoryMode||ruleDrag.group){
            const int count=static_cast<int>(renderedRows.size());
            int hit=std::clamp((int(point.y)-int(first.top))/ruleDrag.height,0,count-1);
            const bool beyond=point.y>=first.top+count*ruleDrag.height;
            const int local=std::clamp(int(point.y-first.top)-hit*ruleDrag.height,0,ruleDrag.height-1);
            auto& target=renderedRows[hit];const bool folder=ruleDrag.hasFolder;
            const bool insideSource=std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),hit);
            ruleDrag.validDrop=beyond||!insideSource;
            ruleDrag.hit=hit;ruleDrag.after=beyond||local>=ruleDrag.height/2;ruleDrag.into=false;ruleDrag.dropCategory=0;
            int boundary=hit+(ruleDrag.after?1:0);
            // A folder's middle accepts a rule; its top/bottom edges are insertion targets.
            if(!folder&&!beyond&&target.folder&&local>=ruleDrag.height/4&&local<ruleDrag.height-ruleDrag.height/4){
                ruleDrag.into=true;ruleDrag.dropCategory=target.category;ruleDrag.after=true;
                boundary=hit+1;while(boundary<count&&!renderedRows[boundary].folder&&renderedRows[boundary].category==target.category)++boundary;
            }else if(!folder&&!beyond&&!target.folder&&target.category&&point.x>=area.left+px(20)){
                ruleDrag.into=true;ruleDrag.dropCategory=target.category;
            }else if(target.category){
                int head=hit;while(head>0&&!renderedRows[head].folder&&renderedRows[head-1].category==target.category)--head;
                int end=head+1;while(end<count&&!renderedRows[end].folder&&renderedRows[end].category==target.category)++end;
                boundary=ruleDrag.after?end:head;ruleDrag.hit=head;
            }
            if(beyond){boundary=count;ruleDrag.hit=-1;ruleDrag.into=false;ruleDrag.dropCategory=0;}
            if(ruleDrag.group&&!beyond&&(!ruleDrag.validDrop||std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),ruleDrag.hit))){
                // The moving block may cover several old rows. Resolve a drop
                // at their insertion boundary against stationary rows instead
                // of cancelling it merely because the pointer is over one.
                const int intendedCategory=ruleDrag.into?ruleDrag.dropCategory:0;
                const auto anchor=categories::groupAnchor(boundary,ruleDrag.moving,count);
                ruleDrag.validDrop=anchor.valid;
                ruleDrag.hit=anchor.row;ruleDrag.after=anchor.after;
                ruleDrag.into=false;ruleDrag.dropCategory=0;
                if(intendedCategory){
                    // Preserve the actual category under the pointer. A
                    // selected member is not a reason to eject the group.
                    int head=hit;while(head>0&&!renderedRows[head].folder&&renderedRows[head-1].category==intendedCategory)--head;
                    int end=head+1;while(end<count&&!renderedRows[end].folder&&renderedRows[end].category==intendedCategory)++end;
                    ruleDrag.validDrop=renderedRows[head].folder&&!std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),head);
                    if(ruleDrag.validDrop){
                        ruleDrag.into=true;ruleDrag.dropCategory=intendedCategory;
                        int next=std::clamp(boundary,head+1,end);
                        while(next<end&&std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),next))++next;
                        if(next<end){ruleDrag.hit=next;ruleDrag.after=false;boundary=next;}
                        else{
                            int prev=std::min(boundary-1,end-1);
                            while(prev>head&&std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),prev))--prev;
                            if(prev>head){ruleDrag.hit=prev;ruleDrag.after=true;boundary=prev+1;}
                            else{ruleDrag.hit=head;ruleDrag.after=true;boundary=end;}
                        }
                    }
                }else if(anchor.valid&&anchor.row>=0&&renderedRows[anchor.row].category){
                    const auto& stationary=renderedRows[anchor.row];
                    int head=anchor.row;while(head>0&&!renderedRows[head].folder&&renderedRows[head-1].category==stationary.category)--head;
                    int end=head+1;while(end<count&&!renderedRows[end].folder&&renderedRows[end].category==stationary.category)++end;
                    ruleDrag.hit=head;boundary=anchor.after?end:head;
                }
            }else if(insideSource&&!beyond){ruleDrag.hit=ruleDrag.source;ruleDrag.into=false;ruleDrag.dropCategory=0;boundary=ruleDrag.moving.front();}
            ruleDrag.target=categories::groupInsertion(boundary,ruleDrag.moving,count);
            invalidateRuleBody();return;
        }
        ruleDrag.target=std::clamp(static_cast<int>(std::lround(double(top-first.top)/ruleDrag.height)),
                                   0,static_cast<int>(ruleDrag.positions.size())-1);
        invalidateRuleBody();
    }
    void dropRuleDrag(POINT point){
        if(ruleDrag.source<0||ruleDrag.dropping)return;
        const auto area=ruleListBody();
        if(!PtInRect(&area,point)){cancelRuleDrag();return;}
        moveRuleDrag(point);
        if(!ruleDrag.validDrop){cancelRuleDrag();return;}
        ruleDrag.dropping=true;
        ruleDrag.released=GetTickCount64();
        if(GetCapture()==list)ReleaseCapture();
    }
    void commitRuleDrag(){
        const auto sourceRow=renderedRows[ruleDrag.source];
        const auto source=sourceRow.index;
        const int top=ListView_GetTopIndex(list);
        if(renderedProfile!=engine.active){cancelRuleDrag();return;}
        KillTimer(h,RULE_DRAG_TIMER);
        auto order=orderedRules();auto originalOrder=order;
        auto& p=profile();auto& rules=p.rules;
        auto previousExtra=(ruleDrag.categoryMode||ruleDrag.group)?p.extra:Fields{};
        int oldMembership=sourceRow.category,newMembership=oldMembership;
        bool metadataChanged=false;
        std::vector<std::pair<size_t,std::optional<std::string>>> oldMemberships;
        if(ruleDrag.group){
            auto cats=categories::read(p);std::vector<categories::Node> selected;
            for(int i=0;i<static_cast<int>(renderedRows.size());++i)if(ruleDrag.selected[i]){
                const auto& r=renderedRows[i];selected.push_back({r.folder?SIZE_MAX:r.index,r.category});
            }
            const bool atEnd=ruleDrag.hit<0;
            const auto targetRow=atEnd?RuleRow{}:renderedRows[ruleDrag.hit];
            const categories::Node target=atEnd?categories::Node{}:categories::Node{targetRow.folder?SIZE_MAX:targetRow.index,targetRow.category};
            const int dest=ruleDrag.into?ruleDrag.dropCategory:0;
            auto plan=categories::planGroupDrop(p,cats,order,selected,target,dest,ruleDrag.after);
            if(!plan.valid){cancelRuleDrag();return;}
            for(auto i:plan.members){const int old=categories::membership(p,cats,i);auto entry=rules[i].find("mwmCategory");oldMemberships.emplace_back(i,entry==rules[i].end()?std::optional<std::string>{}:std::optional<std::string>{entry->second});metadataChanged|=old!=dest;categories::setMembership(rules[i],dest);}
            if(dest)p.extra[categories::key(dest,"collapsed")]="0";
            categories::saveSlots(p,plan.roots);
            metadataChanged|=p.extra!=previousExtra;
            // A folder-only move must not turn a sorted presentation into a
            // new execution order. Rules remain in their original vector.
            order=std::move(plan.order);
        }else if(ruleDrag.categoryMode){
            auto cats=categories::read(p);auto roots=categories::roots(p,cats,order);
            const bool atEnd=ruleDrag.hit<0;
            const auto targetRow=atEnd?RuleRow{}:renderedRows[ruleDrag.hit];
            if(!atEnd&&ruleDrag.hit>=ruleDrag.source&&ruleDrag.hit<ruleDrag.source+ruleDrag.span){cancelRuleDrag();return;}
            auto rootTarget=atEnd?categories::Node{SIZE_MAX,0}:targetRow.category?categories::Node{SIZE_MAX,targetRow.category}:categories::Node{targetRow.index,0};
            if(sourceRow.folder){
                if(!categories::moveRoot(roots,{SIZE_MAX,sourceRow.category},rootTarget,ruleDrag.after)){cancelRuleDrag();return;}
                categories::saveSlots(p,roots);
                if(!engine.persist()){p.extra=std::move(previousExtra);say(tr(L"Configuration was not saved — inspect Diagnostics."));}
                else say(tr(L"Category order saved."));
                pendingCategorySelection=sourceRow.category;refresh(true,top);return;
            }
            newMembership=ruleDrag.into?ruleDrag.dropCategory:0;
            const categories::Node target=atEnd?categories::Node{}:categories::Node{targetRow.folder?SIZE_MAX:targetRow.index,targetRow.category};
            auto plan=categories::planRuleDrop(p,cats,std::move(order),source,target,newMembership,ruleDrag.after);
            order=std::move(plan.order);
            if(newMembership)if(auto cat=categories::find(cats,newMembership);cat&&cat->collapsed)p.extra[categories::key(newMembership,"collapsed")]="0";
            categories::setMembership(rules[source],newMembership);
            categories::saveSlots(p,plan.roots);
            metadataChanged=oldMembership!=newMembership||p.extra!=previousExtra;
        }else{
            const auto target=renderedRows[ruleDrag.target].index;
            if(source==target){cancelRuleDrag();return;}
            auto from=std::find(order.begin(),order.end(),source),to=std::find(order.begin(),order.end(),target);
            if(from==order.end()||to==order.end()){cancelRuleDrag();return;}
            if(from<to)std::rotate(from,from+1,to+1);else std::rotate(to,from,from+1);
        }
        auto restoreMembership=[&]{if(ruleDrag.group){for(const auto& [i,old]:oldMemberships){if(old)rules[i]["mwmCategory"]=*old;else rules[i].erase("mwmCategory");}}else if(ruleDrag.categoryMode)categories::setMembership(rules[source],oldMembership);};
        auto preserveGroupSelection=[&](bool reordered){
            if(!ruleDrag.group)return;
            pendingDragSelection.clear();pendingDragFocus=SIZE_MAX;
            auto mapped=[&](size_t i){if(!reordered||i>=order.size())return i;return static_cast<size_t>(std::find(order.begin(),order.end(),i)-order.begin());};
            for(size_t i=0;i<renderedRows.size();++i)if(ruleDrag.selected[i])pendingDragSelection.push_back(mapped(renderedRows[i].index));
            pendingDragFocus=mapped(source);
        };
        if(order==originalOrder){
            if(!metadataChanged){cancelRuleDrag();return;}
            if(!engine.persist()){p.extra=std::move(previousExtra);restoreMembership();say(tr(L"Configuration was not saved — inspect Diagnostics."));}
            else say(tr(L"Rule category saved."));
            preserveGroupSelection(false);if(source<rules.size())sel=static_cast<int>(source);refresh(true,top);return;
        }
        // Keep the buffered preview alive until the reordered list is ready.
        // The engine reconciliation path is identical to the existing manual reorder.
        reorderAssignments.clear();reorderProfile=engine.active;
        reorderUntil=GetTickCount64()+11000;
        for(const auto& [hw,t]:engine.track){
            if(t.rule>=rules.size()||!t.applied||!IsWindowVisible(hw))continue;
            auto ruleId=get(rules[t.rule],"mwmIconId");
            if(!ruleId.empty())reorderAssignments.emplace(hw,ReorderAssignment{t.pid,t.born,std::move(ruleId)});
        }
        committingRuleOrder=true;
        struct CommitGuard{bool& flag;~CommitGuard(){flag=false;}} commitGuard{committingRuleOrder};
        auto previous=std::move(rules);
        rules.reserve(order.size());
        for(auto index:order)rules.push_back(std::move(previous[index]));
        clearRuleFlashes();
        const auto previousSort=get(c.options,"ruleSort","-1");
        c.options["ruleSort"]="-1";
        engine.reset();
        if(!engine.persist()){
            for(size_t i=0;i<order.size();++i)previous[order[i]]=std::move(rules[i]);
            rules=std::move(previous);
            if(ruleDrag.categoryMode||ruleDrag.group){p.extra=std::move(previousExtra);restoreMembership();}
            c.options["ruleSort"]=previousSort;
            engine.reset();
            engine.tick();committingRuleOrder=false;refreshLiveRules(true);
            say(tr(L"Configuration was not saved — inspect Diagnostics."));
            preserveGroupSelection(false);refresh(true,top);return;
        }
        engine.tick();committingRuleOrder=false;
        refreshLiveRules(true);
        preserveGroupSelection(true);
        sel=source<rules.size()?static_cast<int>(std::find(order.begin(),order.end(),source)-order.begin()):-1;
        renderedProfile=SIZE_MAX;
        say(tr(L"Rule order saved."));
        refresh(true,top);
    }
    void animateRuleDrag(){
        if(ruleDrag.source<0)return;
        const auto now=GetTickCount64();
        RECT first{};
        if(!ListView_GetItemRect(list,0,&first,LVIR_BOUNDS)){cancelRuleDrag();return;}
        const auto area=ruleListBody();
        if(!ruleDrag.dropping&&now-ruleDrag.scroll>=75){
            int direction=0;
            if(ruleDrag.pointer.y<area.top+ruleDrag.height/2)direction=-1;
            else if(ruleDrag.pointer.y>=area.bottom-ruleDrag.height/2)direction=1;
            const int top=ListView_GetTopIndex(list);
            RECT last{};
            const bool canScroll=direction<0?top>0:direction>0&&
                ListView_GetItemRect(list,ListView_GetItemCount(list)-1,&last,LVIR_BOUNDS)&&last.bottom>area.bottom;
            if(canScroll){
                // Don't let native scroll copy the already animated pixels to
                // another position. Publish the newly computed preview instead.
                SendMessageW(list,WM_SETREDRAW,FALSE,0);
                ListView_Scroll(list,0,direction*ruleDrag.height);
                moveRuleDrag(ruleDrag.pointer);
                ListView_GetItemRect(list,0,&first,LVIR_BOUNDS);
                SendMessageW(list,WM_SETREDRAW,TRUE,0);
                invalidateRuleBody();
            }
            ruleDrag.scroll=now;
        }
        const double easing=std::min(0.65,double(now-ruleDrag.frame)/55.0);
        ruleDrag.frame=now;
        bool moving=false,changed=false;
        for(int i=0;i<static_cast<int>(ruleDrag.positions.size());++i){
            if(std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),i))continue;
            const int slot=categories::groupSlot(i,ruleDrag.moving,ruleDrag.target);
            double& position=ruleDrag.positions[i];
            const auto previous=std::lround(position*ruleDrag.height);
            position+=(slot-position)*easing;
            if(std::abs(slot-position)*ruleDrag.height>0.5)moving=true;
            else position=slot;
            changed|=previous!=std::lround(position*ruleDrag.height);
        }
        if(ruleDrag.dropping){
            const int target=first.top+ruleDrag.target*ruleDrag.height;
            ruleDrag.floating+=(target-ruleDrag.floating)*easing;
            if((!moving&&std::abs(target-ruleDrag.floating)<=0.5)||now-ruleDrag.released>=250){commitRuleDrag();return;}
        }
        if(moving||ruleDrag.dropping||changed)invalidateRuleBody();
    }
    // Native report control retains hit testing, keyboard handling,
    // accessibility and inline editing. Draw only the row content explicitly;
    // themed list-view custom draw can ignore per-item background colours.
    void paintRuleRow(const DRAWITEMSTRUCT& d,bool preview=false,bool dragged=false){
        if(d.itemID==UINT(-1))return;
        if(ruleDrag.source>=0&&!preview)return;
        HDC dc=d.hDC;RECT row=d.rcItem;RECT client{};GetClientRect(list,&client);row.left=client.left;row.right=client.right;if(!RectVisible(dc,&row))return;int saved=SaveDC(dc);
        const int index=static_cast<int>(d.itemID);
        const bool selected=dragged||(preview&&static_cast<size_t>(index)<ruleDrag.selected.size()?
            static_cast<bool>(ruleDrag.selected[index]):(ListView_GetItemState(list,index,LVIS_SELECTED)&LVIS_SELECTED)!=0);
        COLORREF bg=selected?themeColor(COLOR_HIGHLIGHT):themeColor(COLOR_WINDOW);
        if(!selected&&!highContrast&&(index&1))bg=themePalette().alternateRow;
        COLORREF fg=themeColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);
        const RuleRow* dataRow=index>=0&&static_cast<size_t>(index)<renderedRows.size()?&renderedRows[index]:nullptr;
        const bool folder=dataRow&&dataRow->folder;
        const bool inUse=static_cast<size_t>(index)<renderedRows.size()?renderedRows[index].inUse:
                         liveProfile==renderedProfile&&liveRules.contains(indexAt(index));
        if(!inUse&&!folder&&!highContrast){
            const auto blend=[](int foreground,int background){return (foreground*60+background*40+50)/100;};
            fg=RGB(blend(GetRValue(fg),GetRValue(bg)),blend(GetGValue(fg),GetGValue(bg)),blend(GetBValue(fg),GetBValue(bg)));
            // Darken the existing inactive text by 10%; preserve selected text and high contrast.
            if(!selected){
                const auto darker=[](int channel){return (channel*90+50)/100;};
                fg=RGB(darker(GetRValue(fg)),darker(GetGValue(fg)),darker(GetBValue(fg)));
            }
        }

        SetDCBrushColor(dc,bg);FillRect(dc,&row,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,fg);if(ui)SelectObject(dc,ui);
        HWND header=ListView_GetHeader(list);
        for(int col=0;col<3;++col){RECT cell{};if(!header||!Header_GetItemRect(header,col,&cell))continue;
            MapWindowPoints(header,list,reinterpret_cast<POINT*>(&cell),2);
            cell.top=row.top;cell.bottom=row.bottom;cell.left+=px(5);cell.right-=px(5);
            if(folder){
                if(col!=0)continue;
                const int arrowSize=categoryArrowSize(),iconWidth=px(20),iconHeight=px(16);
                const int center=(row.top+row.bottom)/2;
                const int x=cell.left-px(5)+categoryArrowInset();
                drawCategoryFolder(dc,cell.left-px(5)+categoryFolderInset(),center-iconHeight/2,iconWidth,iconHeight,bg,
                                   highContrast?themeColor(COLOR_HIGHLIGHT):RGB(245,189,72));
                drawCategoryArrow(dc,x,center-arrowSize/2,arrowSize,fg,bg,dataRow->collapsed);
                cell.left=x+arrowSize+px(4)+iconWidth+px(5);
                if(ruleBold)SelectObject(dc,ruleBold);
                if(cell.right>cell.left){
                    const int labelInset=px(3);
                    const wchar_t* categoryText=dataRow->name.c_str();
                    const int categoryLen=static_cast<int>(wcslen(categoryText));
                    SIZE labelSize{};
                    GetTextExtentPoint32W(dc,categoryText,categoryLen,&labelSize);
                    const int padX=px(3), padY=px(1);
                    // RECT and SIZE use LONG; keep pixel geometry in that type
                    // to avoid mixed int/LONG deduction failures in MSVC.
                    const LONG maxBadgeWidth=std::max<LONG>(0,cell.right-cell.left-labelInset);
                    const LONG badgeWidth=std::min<LONG>(maxBadgeWidth,labelSize.cx+padX*2);
                    const LONG badgeHeight=std::min<LONG>(row.bottom-row.top-px(2),labelSize.cy+padY*2);
                    const LONG badgeTop=row.top+std::max<LONG>(px(1),(row.bottom-row.top-badgeHeight)/2);
                    RECT badge{cell.left+labelInset,badgeTop,cell.left+labelInset+std::max<LONG>(0,badgeWidth),badgeTop+std::max<LONG>(0,badgeHeight)};
                    if(!highContrast){
                        themeFill(dc,badge,themePalette().accent);
                        SetTextColor(dc,RGB(255,255,255));
                    }
                    RECT textCell{badge.left+padX,badge.top,badge.right-padX,badge.bottom};
                    DrawTextW(dc,categoryText,-1,&textCell,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS|DT_LEFT);
                    SetTextColor(dc,fg);
                }
                continue;
            }
            if(col==0){
                cell.left=ruleIconLeft(index,cell.left-px(5));
                const int size=px(16);
                if(cell.left+size<=cell.right&&static_cast<size_t>(index)<renderedRows.size())
                    ruleIcons.draw(dc,cell.left,row.top+(row.bottom-row.top-size)/2,size,renderedRows[index].iconId);
                cell.left+=size+px(6);
                // The editor is the sole source of name text until commit or
                // cancel. Never paint the old name or its flash underneath it.
                if(!preview&&renameProfileIndex==renderedProfile&&renameRuleIndex!=SIZE_MAX&&dataRow&&dataRow->index==renameRuleIndex)continue;
            }
            if(cell.right<=cell.left)continue;
            wchar_t buffer[4097];const wchar_t* text=buffer;
            if(static_cast<size_t>(index)<renderedRows.size()){const auto& data=renderedRows[index];text=col==0?data.name.c_str():col==1?data.created.c_str():tr(data.inUse?L"Yes":L"No");}
            else{buffer[0]=L'\0';ListView_GetItemText(list,index,col,buffer,4097);}
            // Bold means assigned to a currently existing window, not merely enabled.
            if(ui)SelectObject(dc,(ruleBold&&inUse)?ruleBold:ui);
            if(col==0&&renderedProfile==engine.active&&!ruleFlashes.empty()){
                const auto flash=ruleFlashes.find(indexAt(index));
                if(flash!=ruleFlashes.end()&&(flash->second.phases%2)){
                    SIZE labelSize{};
                    GetTextExtentPoint32W(dc,text,static_cast<int>(wcslen(text)),&labelSize);
                    const auto fill=highContrast?themeColor(COLOR_HIGHLIGHT):RGB(0,100,0);
                    const auto flashText=highContrast?themeColor(COLOR_HIGHLIGHTTEXT):RGB(255,255,255);
                    themeFill(dc,{cell.left-px(2),row.top+px(1),std::min(cell.right,cell.left+labelSize.cx+px(3)),row.bottom-px(1)},fill);
                    SetTextColor(dc,flashText);
                }
            }
            DrawTextW(dc,text,-1,&cell,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS|DT_LEFT);
            SetTextColor(dc,fg);
        }
        // Category accents cover only the title, so dividers continue across every row.
        if(header)paintRuleSeparators(header,list,dc,row);
        if(dragged){
            SetDCBrushColor(dc,highContrast?themeColor(COLOR_HIGHLIGHTTEXT):themePalette().accent);
            FrameRect(dc,&row,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
        if(saved)RestoreDC(dc,saved);
    }
    COLORREF ruleSeparatorColor() const {
        return highContrast?themeColor(COLOR_WINDOWTEXT):darkTheme()?RGB(74,74,74):RGB(224,224,224);
    }
    void paintRuleSeparators(HWND header,HWND target,HDC dc,const RECT& area){
        const auto color=ruleSeparatorColor();
        const int width=px(1);
        for(int i=0;i<Header_GetItemCount(header);++i){
            RECT column{};
            if(!Header_GetItemRect(header,i,&column))continue;
            if(header!=target)MapWindowPoints(header,target,reinterpret_cast<POINT*>(&column),2);
            const LONG x=column.right-width;
            if(x<area.left||x>=area.right)continue;
            themeFill(dc,{x,area.top,std::min(column.right,area.right),area.bottom},color);
        }
    }
    void paintRuleDragFrame(HDC target){
        const auto area=ruleListBody();
        if(!target||ruleDrag.source<0)return;
        bufferedDraw(target,area,[&](HDC dc){
            FillRect(dc,&area,themeBrush(COLOR_WINDOW));
            const int saved=SaveDC(dc);
            IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
            // Paint blank-space separators underneath the animated rows.
            if(auto header=ListView_GetHeader(list))paintRuleSeparators(header,list,dc,area);
            RECT first{};
            if(ListView_GetItemRect(list,0,&first,LVIR_BOUNDS)){
                const int top=std::max(0,ListView_GetTopIndex(list)-1-ruleDrag.span);
                const int bottom=std::min(static_cast<int>(ruleDrag.positions.size()),
                                          top+static_cast<int>(area.bottom-area.top)/ruleDrag.height+4+2*ruleDrag.span);
                auto paint=[&](int row,LONG y,bool dragged){
                    DRAWITEMSTRUCT item{};
                    item.itemID=static_cast<UINT>(row);
                    item.hDC=dc;
                    item.rcItem={area.left,y,area.right,y+ruleDrag.height};
                    paintRuleRow(item,true,dragged);
                };
                for(int i=top;i<bottom;++i)if(!std::binary_search(ruleDrag.moving.begin(),ruleDrag.moving.end(),i))
                    paint(i,first.top+std::lround(ruleDrag.positions[i]*ruleDrag.height),false);
                // Selected rows and visible folder children share the floating block.
                for(int i=0;i<ruleDrag.span;++i){const int row=ruleDrag.moving[i];paint(row,std::lround(ruleDrag.floating)+i*ruleDrag.height,row==ruleDrag.source); }
                if(ruleDrag.into&&ruleDrag.hit>=0&&renderedRows[ruleDrag.hit].folder){
                    const LONG y=first.top+std::lround(ruleDrag.positions[ruleDrag.hit]*ruleDrag.height);
                    RECT marker{area.left,y,area.right,y+ruleDrag.height};
                    SetDCBrushColor(dc,highContrast?themeColor(COLOR_HIGHLIGHTTEXT):themePalette().accent);FrameRect(dc,&marker,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                }
            }
            if(saved)RestoreDC(dc,saved);
        });
    }
    LRESULT drawRuleList(const NMCUSTOMDRAW& draw){
        // Any native repaint initiated internally (e.g. scrolling) must also
        // present only the preview, never the old native selection first.
        if(ruleDrag.source>=0){
            if(draw.dwDrawStage==CDDS_PREPAINT){paintRuleDragFrame(draw.hdc);return CDRF_SKIPDEFAULT;}
            return CDRF_DODEFAULT;
        }
        if(draw.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYPOSTPAINT;
        if(draw.dwDrawStage==CDDS_POSTPAINT){
            const HWND header=ListView_GetHeader(list);
            if(!header)return CDRF_DODEFAULT;
            const auto area=ruleListBody();

            // Row separators are painted with each row. Draw them here only
            // in the empty area.
            RECT empty=area,last{};
            const int count=ListView_GetItemCount(list);
            if(count&&ListView_GetItemRect(list,count-1,&last,LVIR_BOUNDS))empty.top=std::max(empty.top,last.bottom);
            if(empty.top<empty.bottom){
                FillRect(draw.hdc,&empty,themeBrush(COLOR_WINDOW));
                paintRuleSeparators(header,list,draw.hdc,empty);
            }
        }
        return CDRF_DODEFAULT;
    }
    void paintHeaderGlyph(HDC dc,const RECT& box,header_glyph_aa::Kind kind,COLORREF ink,COLORREF bg,int desired){
        const int size=std::min({64,desired,int(box.right-box.left),int(box.bottom-box.top)});
        if(size<3)return;
        struct Glyph {int size{};header_glyph_aa::Kind kind{};COLORREF ink{},bg{};std::array<unsigned,64*64> pixels{};};
        static std::array<Glyph,16> cache{};static size_t next{};
        Glyph* glyph=nullptr;
        for(auto& entry:cache)if(entry.size==size&&entry.kind==kind&&entry.ink==ink&&entry.bg==bg){glyph=&entry;break;}
        if(!glyph){
            glyph=&cache[next++%cache.size()];glyph->size=size;glyph->kind=kind;glyph->ink=ink;glyph->bg=bg;
            for(int y=0;y<size;++y)for(int x=0;x<size;++x){
                const int coverage=header_glyph_aa::coverage(kind,x,y,size);
                glyph->pixels[y*size+x]=rounded_aa::pixel(bg,ink,ink,coverage,coverage);
            }
        }
        category_icon::blit(dc,box.left+(box.right-box.left-size)/2,box.top+(box.bottom-box.top-size)/2,size,size,glyph->pixels.data());
    }
    void paintRuleHeader(HWND header,HDC dc){
        RECT area{};GetClientRect(header,&area);
        int saved=SaveDC(dc);FillRect(dc,&area,themeBrush(COLOR_WINDOW));
        auto font=reinterpret_cast<HFONT>(SendMessageW(header,WM_GETFONT,0,0));if(font)SelectObject(dc,font);
        SetBkMode(dc,TRANSPARENT);SetTextColor(dc,themeColor(COLOR_WINDOWTEXT));
        const int sorted=num(c.options,"ruleSort",-1);const bool desc=num(c.options,"ruleSortDescending")!=0;
        for(int i=0;i<3;++i){RECT item{};if(!Header_GetItemRect(header,i,&item))continue;
            item=ruleHeaderContent(item);
            const RECT collapseButton=i==0?categoryHeaderRect(header,0):RECT{};
            const int right=i==2?int(useFilterRect(header).left):i==0&&!IsRectEmpty(&collapseButton)?int(collapseButton.left):int(item.right);
            RECT text=item;text.left+=px(7);text.right=right-px(7);if(i==sorted)text.right-=px(14);
            DrawTextW(dc,i==0?tr(L"Rules"):i==1?tr(L"Created"):tr(L"In use"),-1,&text,DT_SINGLELINE|DT_VCENTER|DT_LEFT|DT_NOPREFIX|DT_END_ELLIPSIS);
            if(i==sorted){
                const RECT arrow{right-px(19),item.top,right-px(5),item.bottom};
                paintHeaderGlyph(dc,arrow,desc?header_glyph_aa::Kind::SortDown:header_glyph_aa::Kind::SortUp,themeColor(COLOR_GRAYTEXT),themeColor(COLOR_WINDOW),px(13));
            }
            if(i==0){
                // Paint the small header actions in the same buffered pass as
                // the text and sort arrow. No hover invalidation or child HWNDs.
                for(int action=0;action<2;++action){
                    const RECT button=categoryHeaderRect(header,action);
                    if(IsRectEmpty(&button))continue;
                    // Borderless glyphs: keep the original hit rectangle, but
                    // do not draw a frame or background even when pressed.
                    const bool pressed=categoryHeaderPressed==action;
                    const auto ink=themeColor(pressed&&!highContrast?COLOR_GRAYTEXT:COLOR_WINDOWTEXT);
                    paintHeaderGlyph(dc,button,action==0?header_glyph_aa::Kind::Collapse:header_glyph_aa::Kind::Expand,ink,themeColor(COLOR_WINDOW),px(13));
                }
            }
            if(i==2){
                RECT button=useFilterRect(header);
                const bool active=num(c.options,"onlyRulesInUse")!=0;
                InflateRect(&button,-px(2),-px(2));
                if(active)themeFill(dc,button,themeColor(COLOR_HIGHLIGHT));
                const auto ink=themeColor(active?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);
                paintHeaderGlyph(dc,button,header_glyph_aa::Kind::Filter,ink,themeColor(active?COLOR_HIGHLIGHT:COLOR_WINDOW),px(13));
            }
        }
        paintRuleSeparators(header,header,dc,area);
        // Keep the separator immediately below the labels, above the new gap.
        const RECT content=ruleHeaderContent(area);
        if(!IsRectEmpty(&content))themeFill(dc,{content.left,std::max<LONG>(content.top,content.bottom-px(1)),content.right,content.bottom},ruleSeparatorColor());
        if(saved)RestoreDC(dc,saved);
    }
    void refresh(bool finishDrag=false,int restoreTop=-1){
        refreshPosted=false;if(initializing||!list||!engine.config||committingRuleOrder)return;refreshLiveRules(true);
        syncRuleIcons();
        if(((ruleDrag.source>=0||armedDragRow>=0||bodyColumnResize.column>=0)&&!finishDrag)||profileEdit||renameRuleIndex!=SIZE_MAX||ListView_GetEditControl(list)){
            if(finishDrag)cancelRuleDrag();
            return;
        }
        refreshing=true;struct Guard{bool& flag;~Guard(){flag=false;}}guard{refreshing};
        std::vector<std::wstring> names;for(const auto& p:c.profiles)names.push_back(wide(get(p.options,"szGenName",narrow(tr(L"Profile")))));
        refreshProfileTabs(std::move(names));
        const auto ordered=orderedRules();
        const auto query=lower(searchText());
        const bool onlyInUse=num(c.options,"onlyRulesInUse")!=0;
        auto cats=categories::read(profile());
        std::vector<RuleRow> rows;rows.reserve(ordered.size()+cats.size());
        std::vector<RuleRow> rootRows;if(!cats.empty())rootRows.reserve(ordered.size());
        std::map<int,std::vector<RuleRow>> members;
        std::map<int,bool> categoryNameMatch,categoryFlash;
        for(const auto& cat:cats)categoryNameMatch[cat.id]=!query.empty()&&containsI(wide(cat.name),query);
        size_t visibleCount=0;
        for(const auto idx:ordered){
            const auto& rule=profile().rules[idx];
            const int cat=categories::membership(profile(),cats,idx);
            if(onlyInUse&&(liveProfile!=engine.active||!liveRules.contains(idx)))continue;
            auto label=ruleTitle(rule);
            if(!ruleFlashes.contains(idx)&&!query.empty()&&!(cat&&categoryNameMatch[cat])&&!containsI(label,query)&&
               !containsI(wide(get(rule,"caption")),query)&&!containsI(wide(get(rule,"wndclss")),query)&&
               !containsI(wide(get(rule,"program")),query))continue;
            RuleRow r{idx,std::move(label),createdText(rule),wide(get(rule,"mwmIconId")),
                      liveProfile==engine.active&&liveRules.contains(idx),cat,false,false};
            if(cat){members[cat].push_back(std::move(r));if(ruleFlashes.contains(idx))categoryFlash[cat]=true;}
            else if(cats.empty()){rows.push_back(std::move(r));++visibleCount;}else rootRows.push_back(std::move(r));
        }
        // Category slots count root rules before the folder, not native row indices.
        // Use the existing global sort; categories only organize the display.
        auto roots=cats.empty()?std::vector<categories::Node>{}:categories::roots(profile(),cats,ordered);
        size_t root=0;
        for(auto node:roots){
            if(!node.folder()){
                if(root<rootRows.size()&&rootRows[root].index==node.rule){rows.push_back(std::move(rootRows[root++]));++visibleCount;}
                continue;
            }
            auto cat=categories::find(cats,node.category);if(!cat)continue;
            auto& children=members[cat->id];
            if(!query.empty()&&children.empty()&&!categoryNameMatch[cat->id])continue;
            const bool collapsed=cat->collapsed&&query.empty()&&!categoryFlash[cat->id];
            rows.push_back({categories::encoded(cat->id),wide(cat->name),{},{},false,cat->id,true,collapsed});
            if(!collapsed)for(auto& child:children){rows.push_back(std::move(child));++visibleCount;}
        }
        bool sameRows=!finishDrag&&!pendingCategorySelection&&renderedProfile==engine.active&&rows.size()==renderedRows.size()&&static_cast<size_t>(ListView_GetItemCount(list))==rows.size();
        if(sameRows)for(size_t i=0;i<rows.size();++i){const auto& a=rows[i];const auto& b=renderedRows[i];if(a.index!=b.index||a.name!=b.name||a.created!=b.created||a.iconId!=b.iconId||a.category!=b.category||a.folder!=b.folder||a.collapsed!=b.collapsed){sameRows=false;break;}}
        if(sameRows){
            // Live status changes do not need to recreate the control's rows,
            // disturb focus or selection, or expose a temporarily hidden HWND.
            for(size_t i=0;i<rows.size();++i)if(rows[i].inUse!=renderedRows[i].inUse){
                renderedRows[i].inUse=rows[i].inUse;
                ListView_SetItemText(list,static_cast<int>(i),2,const_cast<wchar_t*>(tr(rows[i].inUse?L"Yes":L"No")));
                ListView_RedrawItems(list,static_cast<int>(i),static_cast<int>(i));
            }
        }else{
            int oldTop=ListView_GetTopIndex(list);bool sameProfile=renderedProfile==engine.active;auto selected=selectedIndices();auto focus=selectedIndex();if(sameProfile){for(int row=-1;(row=ListView_GetNextItem(list,row,LVNI_SELECTED))>=0;)if(categoryAt(row))selected.push_back(indexAt(row));}else{selected.clear();if(sel>=0)selected.push_back(static_cast<size_t>(sel));focus=sel>=0?static_cast<size_t>(sel):SIZE_MAX;}
            if(pendingCategorySelection){focus=categories::encoded(pendingCategorySelection);selected={focus};pendingCategorySelection=0;}
            if(!pendingDragSelection.empty()){selected=std::move(pendingDragSelection);pendingDragSelection.clear();focus=pendingDragFocus;pendingDragFocus=SIZE_MAX;}
            SendMessageW(list,WM_SETREDRAW,FALSE,0);
            // No paint can expose the old selection between preview and commit.
            if(finishDrag)ruleDrag={};
            ListView_DeleteAllItems(list);
            for(int i=0;i<static_cast<int>(rows.size());++i){auto& row=rows[i];LVITEMW it{};it.mask=LVIF_TEXT|LVIF_PARAM;it.iItem=i;it.pszText=row.name.data();it.lParam=static_cast<LPARAM>(row.index);if(ListView_InsertItem(list,&it)<0)continue;ListView_SetItemText(list,i,1,row.created.data());ListView_SetItemText(list,i,2,const_cast<wchar_t*>(row.folder?L"":tr(row.inUse?L"Yes":L"No")));if(std::find(selected.begin(),selected.end(),row.index)!=selected.end())ListView_SetItemState(list,i,LVIS_SELECTED|(row.index==focus?LVIS_FOCUSED:0),LVIS_SELECTED|LVIS_FOCUSED);}
            const int desiredTop=finishDrag?restoreTop:sameProfile?oldTop:0;
            if(desiredTop>0&&desiredTop<static_cast<int>(rows.size())){
                RECT row{};if(ListView_GetItemRect(list,0,&row,LVIR_BOUNDS))
                    ListView_Scroll(list,0,(desiredTop-ListView_GetTopIndex(list))*(row.bottom-row.top));
            }
            renderedRows=std::move(rows);renderedProfile=engine.active;
            if(finishDrag||focus>=profile().rules.size()){const int index=displayedRow(focus);if(index>=0)ListView_EnsureVisible(list,index,FALSE);}
            SendMessageW(list,WM_SETREDRAW,TRUE,0);invalidateRuleBody();layoutChildControls();
        }
        updateSortArrow();auto count=std::to_wstring(profile().rules.size());auto summary=(visibleCount==profile().rules.size()?count:std::to_wstring(visibleCount)+L"/"+count)+tr(profile().rules.size()==1?L" record  |  ":L" records  |  ")+status;
        summary=L"  "+summary;
        if(summary!=renderedStatus){renderedStatus=std::move(summary);SendMessageW(statusBar,SB_SETTEXTW,0|SBT_NOBORDERS,reinterpret_cast<LPARAM>(renderedStatus.c_str()));}
    }
    void changeRuleIcon(size_t idx){
        if(!permitted()||idx>=profile().rules.size())return;
        syncRuleIcons();
        const auto id=get(profile().rules[idx],"mwmIconId");
        if(id.empty())return;
        bool cancelled=false;
        const auto chosen=ruleIcons.chooseCustomIcon(h,tr(L"Change rule icon..."),tr(L"Icon files (*.ico)"),cancelled);
        if(quitting)return;
        if(chosen.empty()){if(!cancelled)say(tr(L"Could not load or save the selected icon."));return;}
        // The native dialog pumps messages. Resolve the original rule by stable
        // identity, not by a possibly changed profile or row index.
        for(auto& p:c.profiles)for(auto& r:p.rules){
            if(get(r,"mwmIconId")!=id)continue;
            const auto previous=r;
            r["mwmCustomIcon"]=narrow(chosen);
            if(!engine.persist()){
                r=previous;
                say(tr(L"Configuration was not saved — inspect Diagnostics."));
                return;
            }
            syncRuleIcons();
            invalidateRuleBody();
            say(tr(L"Rule icon changed."));
            return;
        }
    }
    void moveRulesToCategory(const std::vector<std::string>& ids,size_t active,int destination,bool create){
        if(!permitted()||ids.empty()||quitting||engine.active!=active)return;
        cancelRuleDrag();cancelRename();
        std::wstring name;
        if(create){name=tr(L"New category");if(!editText(h,tr(L"Move to new category"),name,true)||quitting||engine.active!=active||!permitted())return;name=cleanCategoryName(std::move(name));}
        auto& p=profile();auto cats=categories::read(p);
        if(create&&!categoryNameAvailable(cats,name)){say(tr(L"Category name is empty or already exists."));return;}
        const bool detach=!create&&destination==0;
        if(!create&&!detach&&!categories::find(cats,destination))return;
        std::vector<size_t> indices;for(size_t i=0;i<p.rules.size();++i){const auto id=get(p.rules[i],"mwmIconId");if(!id.empty()&&std::find(ids.begin(),ids.end(),id)!=ids.end())indices.push_back(i);}
        if(indices.empty())return;
        auto previousExtra=p.extra;
        // Save exact fields for rollback, including any legacy/orphan value.
        std::vector<Fields> previous;previous.reserve(indices.size());for(auto i:indices)previous.push_back(p.rules[i]);
        if(create)destination=categories::add(p,narrow(name));
        const auto order=orderedRules();
        const bool changed=detach?categories::removeMembers(p,order,indices):
            destination&&categories::moveMembers(p,order,indices,destination);
        if(!changed){p.extra=std::move(previousExtra);return;}
        if(!engine.persist()){
            p.extra=std::move(previousExtra);for(size_t i=0;i<indices.size();++i)p.rules[indices[i]]=std::move(previous[i]);
            say(tr(L"Configuration was not saved — inspect Diagnostics."));return;
        }
        say(tr(detach?L"Rules removed from all categories.":L"Rules moved to category."));refresh();
        // The native refresh restores the selected rule IDs across row changes.
        const int row=displayedRow(indices.front());if(row>=0)ListView_EnsureVisible(list,row,FALSE);
    }
    void copyToProfile(size_t active,size_t destination,const std::vector<std::pair<std::string,int>>& selectedRules,const std::vector<int>& folders){
        if(quitting||!permitted()||engine.active!=active||active>=c.profiles.size()||destination>=c.profiles.size()||destination==active)return;
        cancelRuleDrag();cancelRename();
        const auto& source=c.profiles[active];
        const auto sourceCats=categories::read(source);
        std::vector<categories::Node> selection;
        for(int folder:folders){
            if(!categories::find(sourceCats,folder)){say(tr(L"Could not copy selection to profile."));return;}
            selection.push_back({SIZE_MAX,folder});
        }
        for(size_t i=0;i<source.rules.size();++i){
            const auto id=get(source.rules[i],"mwmIconId");
            auto chosen=std::find_if(selectedRules.begin(),selectedRules.end(),[&](const auto& entry){return entry.first==id;});
            if(!id.empty()&&chosen!=selectedRules.end()){
                const int category=categories::membership(source,sourceCats,i);
                if(chosen->second!=category){say(tr(L"Could not copy selection to profile."));return;}
                selection.push_back({i,category});
            }
        }
        if(selection.size()!=selectedRules.size()+folders.size()){say(tr(L"Could not copy selection to profile."));return;}
        auto newIdentity=[]()->std::string{GUID guid{};wchar_t text[40]{};if(FAILED(CoCreateGuid(&guid))||!StringFromGUID2(guid,text,ARRAYSIZE(text)))return {};return narrow(text);};
        auto sameName=[](const std::string& a,const std::string& b){return lower(wide(a))==lower(wide(b));};
        bool saveFailed=false;
        auto write=[&](const Config& draft){
            // Inactive profile copy changes only configuration, not the live
            // placement snapshot. Avoid the engine/COM path during the save.
            try{saveFile(configPath(),encode(draft));return true;}
            catch(const std::exception& e){saveFailed=true;engine.note(wide(e.what()));return false;}
        };
        if(!categories::copyProfileSelection(c,active,destination,selection,sameName,newIdentity,write)){
            say(saveFailed?tr(L"Configuration was not saved — inspect Diagnostics."):tr(L"Could not copy selection to profile."));return;
        }
        // Refresh will synchronize icons using the newly committed profile.
        // The original profile's rules, category metadata and live engine
        // assignments remain untouched by the copy.
        say(tr(L"Copied selection to profile: ")+wide(get(c.profiles[destination].options,"szGenName",narrow(tr(L"Profile")))));
    }
    void ruleMenu(POINT pt){
        if(pt.x!=-1||pt.y!=-1){LVHITTESTINFO hit{};hit.pt=pt;ScreenToClient(list,&hit.pt);int row=ListView_SubItemHitTest(list,&hit);
            if(row<0){ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);}
            else{if(!(ListView_GetItemState(list,row,LVIS_SELECTED)&LVIS_SELECTED))ListView_SetItemState(list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
                ListView_SetItemState(list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);}}
        auto indices=selectedIndices();auto idx=selectedIndex();const int cat=selectedCategory();bool single=indices.size()==1&&idx<profile().rules.size();
        HMENU m=CreatePopupMenu();if(!m)return;
        if(single){AppendMenuW(m,MF_STRING,2,tr(L"Duplicate rule"));AppendMenuW(m,MF_STRING,1,tr(L"Edit rule"));AppendMenuW(m,MF_STRING,5,tr(L"Rename rule\tF2"));AppendMenuW(m,MF_STRING,6,tr(L"Change rule icon..."));}
        if(!indices.empty()&&!cat){auto label=single?std::wstring(tr(L"Delete rule\tDel")):tr(L"Delete ")+std::to_wstring(indices.size())+tr(L" selected rules\tDel");AppendMenuW(m,MF_STRING,3,label.c_str());}
        const size_t active=engine.active;std::vector<std::string> ids;ids.reserve(indices.size());
        for(auto i:indices){auto id=get(profile().rules[i],"mwmIconId");if(!id.empty())ids.push_back(std::move(id));}
        std::vector<int> selectedFolders;
        std::vector<std::pair<std::string,int>> copyRules;
        for(int row=-1;(row=ListView_GetNextItem(list,row,LVNI_SELECTED))>=0;){
            const int folder=categoryAt(row);if(folder){selectedFolders.push_back(folder);continue;}
            if(renderedProfile!=active||static_cast<size_t>(row)>=renderedRows.size())continue;
            const auto& item=renderedRows[row];
            if(!item.folder&&!item.iconId.empty())copyRules.emplace_back(narrow(item.iconId),item.category);
        }
        const auto cats=categories::read(profile());bool nativeSubmenu=false;
        constexpr UINT firstDestination=100;
        // Non-overlapping command ranges for the two native submenus.
        const UINT firstProfileDestination=firstDestination+static_cast<UINT>(cats.size());
        const size_t profileCount=c.profiles.size();
        std::vector<size_t> copyDestinations;
        if(!indices.empty()){
            if(GetMenuItemCount(m)>0)AppendMenuW(m,MF_SEPARATOR,0,nullptr);
            HMENU destinations=!cats.empty()&&!readOnly?CreatePopupMenu():nullptr;
            if(destinations){
                // Escape ampersands: category names are literal, not accelerators.
                for(size_t i=0;i<cats.size();++i){std::wstring title=wide(cats[i].name),escaped;for(auto ch:title){escaped+=ch;if(ch==L'&')escaped+=ch;}
                    AppendMenuW(destinations,MF_STRING,firstDestination+static_cast<UINT>(i),escaped.c_str());}
                if(GetMenuItemCount(destinations)>0&&AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(destinations),tr(L"Move to category")))nativeSubmenu=true;
                else DestroyMenu(destinations);
            }
            if(!nativeSubmenu)AppendMenuW(m,MF_STRING|MF_GRAYED,10,tr(L"Move to category"));
            AppendMenuW(m,MF_STRING|(readOnly?MF_GRAYED:0),11,tr(L"Move to new category"));
            const bool canDetach=std::any_of(indices.begin(),indices.end(),[&](size_t i){return profile().rules[i].contains("mwmCategory");});
            AppendMenuW(m,MF_STRING|(readOnly||!canDetach?MF_GRAYED:0),13,tr(L"Remove from all categories"));
        }
        if(!indices.empty()||!selectedFolders.empty()){
            if(GetMenuItemCount(m)>0)AppendMenuW(m,MF_SEPARATOR,0,nullptr);
            bool copySubmenu=false;
            HMENU destinations=!readOnly&&profileCount>1?CreatePopupMenu():nullptr;
            if(destinations){
                for(size_t i=0;i<profileCount&&i<PROFILE_LIMIT;++i){
                    if(i==active)continue;
                    auto name=wide(get(c.profiles[i].options,"szGenName"));if(name.empty())name=tr(L"Profile");
                    std::wstring escaped;for(auto ch:name){escaped+=ch;if(ch==L'&')escaped+=ch;}
                    if(AppendMenuW(destinations,MF_STRING,firstProfileDestination+static_cast<UINT>(copyDestinations.size()),escaped.c_str()))copyDestinations.push_back(i);
                }
                if(!copyDestinations.empty()&&AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(destinations),tr(L"Copy to profile"))){copySubmenu=true;nativeSubmenu=true;}
                else{DestroyMenu(destinations);copyDestinations.clear();}
            }
            if(!copySubmenu)AppendMenuW(m,MF_STRING|MF_GRAYED,12,tr(L"Copy to profile"));
        }
        if(GetMenuItemCount(m)>0)AppendMenuW(m,MF_SEPARATOR,0,nullptr);
        AppendMenuW(m,MF_STRING|(readOnly?MF_GRAYED:0),7,tr(L"Add new category"));
        AppendMenuW(m,MF_STRING|(!cat||readOnly?MF_GRAYED:0),8,tr(L"Rename category"));
        AppendMenuW(m,MF_STRING|(!cat||readOnly?MF_GRAYED:0),9,tr(L"Delete category"));
        if(pt.x==-1&&pt.y==-1){RECT r{};GetWindowRect(list,&r);pt={r.left+16,r.top+16};}// Use the same native submenu path as the repaired tray Profiles menu.
        auto cmd=nativeSubmenu?TrackPopupMenuEx(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,h,nullptr):themeMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,h);DestroyMenu(m);
        if(quitting||engine.active!=active)return;
        if(cmd>=firstProfileDestination&&static_cast<size_t>(cmd-firstProfileDestination)<copyDestinations.size()){
            if(c.profiles.size()==profileCount)copyToProfile(active,copyDestinations[cmd-firstProfileDestination],copyRules,selectedFolders);
            return;
        }
        if(cmd==11){moveRulesToCategory(ids,active,0,true);return;}
        if(cmd==13){moveRulesToCategory(ids,active,0,false);return;}
        if(cmd>=firstDestination&&static_cast<size_t>(cmd-firstDestination)<cats.size()){moveRulesToCategory(ids,active,cats[cmd-firstDestination].id,false);return;}
        if(cmd==1)editRule(idx);else if(cmd==2)duplicateRule(idx);else if(cmd==3)deleteRules(std::move(indices));else if(cmd==5)beginRename(idx);else if(cmd==6)changeRuleIcon(idx);
        else if(cmd==7)addCategory();else if(cmd==8)renameCategory(cat);else if(cmd==9)deleteCategory(cat);
    }
};

App app;

struct SettingsControl {
    int id;
    const wchar_t* type;
    const wchar_t* label;
    DWORD style;
    int x,y,width,height;
};
constexpr SettingsControl settingsControls[]={
    {222,L"STATIC",L"Theme",SS_CENTERIMAGE,12,12,188,24},
    {SETTINGS_THEME,L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,204,12,204,120},
    {223,L"STATIC",L"Language",SS_CENTERIMAGE,12,40,188,24},
    {SETTINGS_LANGUAGE,L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,204,40,204,120},
    {225,L"STATIC",L"Open main window hotkey",SS_CENTERIMAGE,12,68,188,24},
    {SETTINGS_OPEN_HOTKEY,L"BUTTON",L"",WS_TABSTOP|BS_PUSHBUTTON,204,68,204,24},
    {220,L"STATIC",L"Window engine",SS_CENTERIMAGE,12,104,396,20},
    {101,L"BUTTON",L"Pause engine",WS_TABSTOP,12,128,196,24},
    {102,L"BUTTON",L"Execute active profile",WS_TABSTOP,212,128,196,24},
    {24,L"BUTTON",L"Instant placement",WS_TABSTOP|BS_AUTOCHECKBOX,12,156,396,24},
    {SETTINGS_TRAY_MENUS,L"BUTTON",L"Exclude tray icon menus from resizing",WS_TABSTOP|BS_AUTOCHECKBOX,12,180,396,24},
    {SETTINGS_STARTUP,L"BUTTON",L"Start with Windows",WS_TABSTOP|BS_AUTOCHECKBOX,12,204,396,24},
    {SETTINGS_ADMIN,L"BUTTON",L"Run with administrator rights",WS_TABSTOP|BS_AUTOCHECKBOX,12,232,396,24},
    {224,L"STATIC",L"Applies the next time the app starts.",SS_CENTERIMAGE,34,256,374,20},
    {226,L"STATIC",L"Compatibility exclusions (all profiles)",SS_CENTERIMAGE,12,284,396,20},
    {SETTINGS_EXCLUSIONS,L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,12,308,224,144},
    {SETTINGS_ADD_EXCLUSION,L"BUTTON",L"Add...",WS_TABSTOP|BS_PUSHBUTTON,240,308,82,24},
    {SETTINGS_REMOVE_EXCLUSION,L"BUTTON",L"Remove",WS_TABSTOP|BS_PUSHBUTTON,326,308,82,24},
    {23,L"BUTTON",L"View engine diagnostics…",WS_TABSTOP,12,356,196,24},
    {IDCANCEL,L"BUTTON",L"Close",WS_TABSTOP,318,356,90,24},
};

void App::localizeSettings(){
    SetWindowTextW(settings,tr(L"Settings — miniWindowManager"));
    for(const auto& item:settingsControls)if(*item.label)SetDlgItemTextW(settings,item.id,tr(item.label));
    SetDlgItemTextW(settings,224,tr(FAILED(startupStatus)?tr(L"Could not read the Windows startup task."):tr(L"Applies the next time the app starts.")));
    const auto populate=[&](int id,std::initializer_list<const wchar_t*> choices){
        SendDlgItemMessageW(settings,id,CB_RESETCONTENT,0,0);
        for(const auto* choice:choices)SendDlgItemMessageW(settings,id,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(tr(choice)));
    };
    populate(SETTINGS_THEME,{tr(L"Follow system"),tr(L"Light"),tr(L"Dark")});
    populate(SETTINGS_LANGUAGE,{tr(L"Follow system"),tr(L"English"),L"Português (Portugal)"});
    updateOpenHotkeyLabel();
    populateCompatibilityExclusions();
    refreshSettings();
}

void App::scaleSettings(bool center){
    const auto dpi=GetDpiForWindow(settings);
    const auto px=[dpi](int value){return MulDiv(value,dpi,96);};
    auto old=settingsFont;
    settingsFont=uiFont(dpi);
    for(const auto& item:settingsControls){
        auto child=GetDlgItem(settings,item.id);
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(settingsFont),TRUE);
        if(item.id==SETTINGS_THEME||item.id==SETTINGS_LANGUAGE||item.id==SETTINGS_EXCLUSIONS){
            SendMessageW(child,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),px(17));
            SendMessageW(child,CB_SETITEMHEIGHT,0,px(21));
        }
    }
    if(old)DeleteObject(old);
    if(center){
        const SIZE minimum=settingsMinimum(settings,dpi);
        RECT rect{0,0,minimum.cx,minimum.cy};
        if(c.options.contains("settings.width")&&c.options.contains("settings.height")){
            int savedWidth=std::clamp(num(c.options,"settings.width"),1,12000);
            // Apply the new compact layout once, without losing any extra
            // width the user deliberately added to the previous layout.
            if(!num(c.options,"settingsCompactLayout"))savedWidth=std::max(1,savedWidth-(previousSettingsContentWidth-settingsContentWidth));
            rect.right=std::max<LONG>(px(savedWidth),minimum.cx);
            int savedHeight=std::clamp(num(c.options,"settings.height"),1,12000);
            if(!num(c.options,"settingsNoProfileControls"))savedHeight=std::max(1,savedHeight-(previousSettingsContentHeight-300));
            rect.bottom=std::max<LONG>(px(savedHeight),minimum.cy);
        }
        MONITORINFO monitor{sizeof monitor};
        if(GetMonitorInfoW(MonitorFromWindow(settings,MONITOR_DEFAULTTONEAREST),&monitor)){
            const auto& work=monitor.rcWork;
            const auto width=std::min(rect.right-rect.left,work.right-work.left);
            const auto height=std::min(rect.bottom-rect.top,work.bottom-work.top);
            const bool remembered=c.options.contains("settings.x")&&c.options.contains("settings.y");
            const LONG x=remembered?std::clamp(static_cast<LONG>(num(c.options,"settings.x")),work.left,std::max(work.left,work.right-width))
                                   :work.left+std::max(0L,(work.right-work.left-width)/2);
            const LONG y=remembered?std::clamp(static_cast<LONG>(num(c.options,"settings.y")),work.top,std::max(work.top,work.bottom-height))
                                   :work.top+std::max(0L,(work.bottom-work.top-height)/2);
            SetWindowPos(settings,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
        }
    }
    layoutSettings();
}

void App::layoutSettings(){
    if(!settings||settingsLayingOut)return;
    settingsLayingOut=true;struct LayoutGuard{bool& flag;~LayoutGuard(){flag=false;}} guard{settingsLayingOut};
    const UINT dpi=GetDpiForWindow(settings);
    const auto px=[dpi](int value){return MulDiv(value,dpi,96);};
    RECT client{};GetClientRect(settings,&client);
    const int height=static_cast<int>(client.bottom);
    const int content=px(settingsContentHeight);
    settingsScroll=std::clamp(settingsScroll,0,std::max(0,content-height));
    SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS,0,content-1,static_cast<UINT>(height),settingsScroll};
    SetScrollInfo(settings,SB_VERT,&info,TRUE);
    // SetScrollInfo may change whether the scrollbar occupies client space.
    GetClientRect(settings,&client);
    ChildLayout layout;
    // Distribute extra width between columns, keeping the original margins.
    const int available=std::max(1,static_cast<int>(client.right)-2*px(12));
    const auto x=[&](int value){return px(12)+MulDiv(value-12,available,settingsContentWidth-24);};
    for(const auto& item:settingsControls){
        const bool footer=item.id==23||item.id==IDCANCEL;
        // The footer is a fixed-height band anchored to the bottom of the
        // scrollable content (or to the window bottom when taller). Center
        // both controls in device pixels, including fractional DPI rounding.
        const int footerBottom=std::max(height,content)-settingsScroll;
        const int footerTop=footerBottom-(content-px(settingsContentHeight-48));
        const int controlHeight=px(item.height);
        const int y=footer?footerTop+(footerBottom-footerTop-controlHeight)/2:px(item.y)-settingsScroll;
        layout.add(GetDlgItem(settings,item.id),x(item.x),y,
                   x(item.x+item.width)-x(item.x),controlHeight,item.id==SETTINGS_THEME||item.id==SETTINGS_LANGUAGE||item.id==SETTINGS_EXCLUSIONS);
    }
    layout.apply();
}

LRESULT CALLBACK recordOpenHotkeyProc(HWND button,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(message==WM_NCDESTROY)RemoveWindowSubclass(button,recordOpenHotkeyProc,id);
    if(app.recordingOpenHotkey){
        if(message==WM_GETDLGCODE)return DLGC_WANTALLKEYS;
        if(message==WM_KEYDOWN||message==WM_SYSKEYDOWN){
            if(!(l&(1LL<<30)))app.recordOpenHotkey(static_cast<UINT>(w));
            return 0;
        }
        if(message==WM_KILLFOCUS)app.stopOpenHotkeyRecording();
    }
    return DefSubclassProc(button,message,w,l);
}
LRESULT CALLBACK settingsProc(HWND window,UINT message,WPARAM w,LPARAM l){
    try{
        switch(message){
        case WM_CREATE:
            for(const auto& item:settingsControls){
                if(!CreateWindowW(item.type,item.label,WS_CHILD|WS_VISIBLE|item.style,0,0,0,0,window,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(item.id)),app.inst,nullptr))return -1;
            }
            if(!SetWindowSubclass(GetDlgItem(window,SETTINGS_OPEN_HOTKEY),recordOpenHotkeyProc,1,0))return -1;
            return 0;
        case WM_ERASEBKGND:return themeBackground(window,w);
        case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:{
            const auto brush=themeControlColor(message,w,l);
            if(message==WM_CTLCOLORSTATIC&&reinterpret_cast<HWND>(l)==GetDlgItem(window,224))
                SetTextColor(reinterpret_cast<HDC>(w),themeColor(COLOR_GRAYTEXT));
            return brush;
        }
        case WM_DRAWITEM:if(themeCombo(*reinterpret_cast<DRAWITEMSTRUCT*>(l)))return TRUE;break;
        case WM_DPICHANGED:{
            const auto& rect=*reinterpret_cast<const RECT*>(l);
            const auto minimum=settingsMinimum(window,LOWORD(w));
            SetWindowPos(window,nullptr,rect.left,rect.top,std::max(rect.right-rect.left,minimum.cx),std::max(rect.bottom-rect.top,minimum.cy),SWP_NOZORDER|SWP_NOACTIVATE);
            app.scaleSettings();return 0;
        }
        case WM_SIZE:if(w!=SIZE_MINIMIZED)app.layoutSettings();return 0;
        case WM_GETMINMAXINFO:{
            UINT dpi=GetDpiForWindow(window);if(!dpi)dpi=GetDpiForSystem();
            const auto minimum=settingsMinimum(window,dpi);
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={minimum.cx,minimum.cy};
            return 0;
        }
        case WM_EXITSIZEMOVE:app.rememberSettingsPlacement();return 0;
        case WM_DESTROY:app.rememberSettingsPlacement();return 0;
        case WM_MOUSEWHEEL:
            app.settingsScroll-=GET_WHEEL_DELTA_WPARAM(w)/WHEEL_DELTA*MulDiv(72,GetDpiForWindow(window),96);
            app.layoutSettings();return 0;
        case WM_VSCROLL:{
            SCROLLINFO scroll{sizeof scroll,SIF_PAGE|SIF_TRACKPOS};GetScrollInfo(window,SB_VERT,&scroll);
            const int line=MulDiv(24,GetDpiForWindow(window),96);
            switch(LOWORD(w)){
                case SB_LINEUP:app.settingsScroll-=line;break;
                case SB_LINEDOWN:app.settingsScroll+=line;break;
                case SB_PAGEUP:app.settingsScroll-=static_cast<int>(scroll.nPage);break;
                case SB_PAGEDOWN:app.settingsScroll+=static_cast<int>(scroll.nPage);break;
                case SB_THUMBTRACK:app.settingsScroll=scroll.nTrackPos;break;
            }
            app.layoutSettings();return 0;
        }
        case WM_SETTINGCHANGE:app.scaleSettings();return 0;
        case WM_COMMAND:
            if(LOWORD(w)==IDCANCEL){DestroyWindow(window);return 0;}
            if(LOWORD(w)==SETTINGS_EXCLUSIONS&&HIWORD(w)==CBN_SELCHANGE){app.refreshSettings();return 0;}
            if((LOWORD(w)==SETTINGS_THEME||LOWORD(w)==SETTINGS_LANGUAGE)?HIWORD(w)==CBN_SELCHANGE:HIWORD(w)==BN_CLICKED){
                app.settingsCommand(LOWORD(w));app.refreshSettings();return 0;
            }
            break;
        case WM_CLOSE:DestroyWindow(window);return 0;
        case WM_NCDESTROY:
            app.stopOpenHotkeyRecording();
            if(app.settings==window){app.settings=nullptr;app.settingsScroll=0;app.settingsGeometryReady=false;}
            if(app.settingsFont){DeleteObject(app.settingsFont);app.settingsFont=nullptr;}
            break;
        }
    }catch(const std::exception& e){app.error(e,window);}
    return DefWindowProcW(window,message,w,l);
}
LRESULT CALLBACK ruleRenameProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR row){
    if(m==WM_NCDESTROY){RemoveWindowSubclass(h,ruleRenameProc,id);return DefSubclassProc(h,m,w,l);}
    if(m==WM_WINDOWPOSCHANGING&&l&&app.renameRuleIndex!=SIZE_MAX){
        const auto result=DefSubclassProc(h,m,w,l);
        auto& pos=*reinterpret_cast<WINDOWPOS*>(l);
        RECT bounds{};
        if(!(pos.flags&SWP_HIDEWINDOW)&&app.ruleRenameRect(static_cast<int>(row),bounds)){
            pos.x=bounds.left;pos.y=bounds.top;pos.cx=bounds.right-bounds.left;pos.cy=bounds.bottom-bounds.top;
            pos.flags&=~(SWP_NOMOVE|SWP_NOSIZE);
        }
        return result;
    }
    return DefSubclassProc(h,m,w,l);
}
LRESULT CALLBACK profileEditProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(m==WM_KEYDOWN&&(w==VK_RETURN||w==VK_ESCAPE)){PostMessageW(app.h,PROFILE_EDIT_DONE,w==VK_RETURN,reinterpret_cast<LPARAM>(h));return 0;}
    if(m==WM_CHAR&&(w==VK_RETURN||w==VK_ESCAPE))return 0;
    if(m==WM_KILLFOCUS)PostMessageW(app.h,PROFILE_EDIT_DONE,TRUE,reinterpret_cast<LPARAM>(h));
    if(m==WM_NCDESTROY)RemoveWindowSubclass(h,profileEditProc,id);
    return DefSubclassProc(h,m,w,l);
}
LRESULT CALLBACK profileTabsProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(m==WM_ERASEBKGND)return themeBackground(h,w);
    if(m==WM_KEYDOWN&&w==VK_F2){app.beginProfileRename(app.engine.active);return 0;}
    if(m==WM_RBUTTONUP){POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(h,&pt);app.profileContext(pt);return 0;}
    if(m==WM_CONTEXTMENU){app.profileContext({GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;}
    if(m==WM_NCDESTROY)RemoveWindowSubclass(h,profileTabsProc,id);
    return DefSubclassProc(h,m,w,l);
}
// Paint the actual header HWND, rather than relying on an NM_CUSTOMDRAW
// notification which themed common controls can route internally.
LRESULT CALLBACK rulesHeaderProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(m==HDM_LAYOUT){
        const auto result=DefSubclassProc(h,m,w,l);
        auto* layout=reinterpret_cast<HDLAYOUT*>(l);
        if(result&&layout&&layout->prc&&layout->pwpos&&layout->pwpos->cy>0){
            const int gap=app.ruleHeaderGap();
            layout->pwpos->cy+=gap;
            layout->prc->top+=gap;
        }
        return result;
    }
    if(m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK){
        const POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        RECT area{};GetClientRect(h,&area);const RECT content=app.ruleHeaderContent(area);
        if(PtInRect(&area,point)&&point.y>=content.bottom&&GetCapture()!=h){
            POINT bodyPoint=point;MapWindowPoints(h,app.list,&bodyPoint,1);
            app.beginBodyColumnResize(bodyPoint,true);return 0;
        }
        for(int action=0;action<2;++action){
            const auto button=app.categoryHeaderRect(h,action);
            if(PtInRect(&button,point)){
                app.categoryHeaderPressed=action;
                SetCapture(h);InvalidateRect(h,&button,FALSE);return 0;
            }
        }
        const auto button=app.useFilterRect(h);
        if(PtInRect(&button,point)){
            app.useFilterPressed=true;
            app.toggleUseFilter();
            return 0;
        }
    }
    if(app.categoryHeaderPressed>=0){
        if(m==WM_LBUTTONUP){
            const int action=app.categoryHeaderPressed;
            const POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            const RECT button=app.categoryHeaderRect(h,action);
            app.categoryHeaderPressed=-1;
            if(GetCapture()==h)ReleaseCapture();
            InvalidateRect(h,&button,FALSE);
            if(PtInRect(&button,point))app.setAllCategoriesCollapsed(action==0);
            return 0;
        }
        if(m==WM_CAPTURECHANGED||m==WM_CANCELMODE){
            const RECT button=app.categoryHeaderRect(h,app.categoryHeaderPressed);
            app.categoryHeaderPressed=-1;
            if(m==WM_CANCELMODE&&GetCapture()==h)ReleaseCapture();
            InvalidateRect(h,&button,FALSE);return 0;
        }
        if(m==WM_MOUSEMOVE)return 0;
    }
    if(m==WM_LBUTTONUP&&app.useFilterPressed){app.useFilterPressed=false;return 0;}
    // The custom header has no hover appearance. Native themed hover painting
    // can otherwise draw directly over our buffered header. Keep mouse handling
    // during capture so native column drag, resizing and sorting still work.
    if(m==WM_SETCURSOR&&reinterpret_cast<HWND>(w)==h&&GetCapture()!=h&&LOWORD(l)==HTCLIENT){
        HDHITTESTINFO hit{};GetCursorPos(&hit.pt);ScreenToClient(h,&hit.pt);SendMessageW(h,HDM_HITTEST,0,reinterpret_cast<LPARAM>(&hit));
        RECT area{};GetClientRect(h,&area);const RECT content=app.ruleHeaderContent(area);
        if(hit.pt.y>=content.bottom){
            POINT bodyPoint=hit.pt;MapWindowPoints(h,app.list,&bodyPoint,1);
            SetCursor(LoadCursorW(nullptr,app.bodyColumnAt(bodyPoint,true)>=0?IDC_SIZEWE:IDC_ARROW));return TRUE;
        }
        bool action=false;
        for(int i=0;i<2;++i){const auto button=app.categoryHeaderRect(h,i);if(PtInRect(&button,hit.pt)){action=true;break;}}
        SetCursor(LoadCursorW(nullptr,!action&&(hit.flags&(HHT_ONDIVIDER|HHT_ONDIVOPEN))?IDC_SIZEWE:IDC_ARROW));return TRUE;
    }
    if((m==WM_MOUSEMOVE||m==WM_MOUSELEAVE)&&GetCapture()!=h&&!(w&MK_LBUTTON))return 0;
    if(m==WM_PAINT||m==WM_PRINTCLIENT||(m==WM_PRINT&&(l&PRF_CLIENT))){
        PAINTSTRUCT ps{};const bool normalPaint=m==WM_PAINT&&!w;
        HDC dc=normalPaint?BeginPaint(h,&ps):reinterpret_cast<HDC>(w);
        RECT area{};GetClientRect(h,&area);
        bufferedDraw(dc,area,[&](HDC paint){app.paintRuleHeader(h,paint);});
        if(normalPaint)EndPaint(h,&ps);
        return 0;
    }
    if(m==WM_ERASEBKGND)return 1;
    if(m==WM_NCDESTROY){RemoveWindowSubclass(h,rulesHeaderProc,id);return DefSubclassProc(h,m,w,l);}
    const auto result=DefSubclassProc(h,m,w,l);
    if(m==WM_LBUTTONUP||m==WM_CAPTURECHANGED)InvalidateRect(h,nullptr,FALSE);
    return result;
}
LRESULT CALLBACK rulesListProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if((m==WM_CTLCOLOREDIT||m==WM_CTLCOLORSTATIC)&&l&&reinterpret_cast<HWND>(l)==ListView_GetEditControl(h))
        return themeControlColor(m,w,l);
    // Give dividers priority over row selection and both single/group drags.
    if(app.bodyColumnResize.column>=0){
        if(m==WM_MOUSEMOVE){
            if(!(w&MK_LBUTTON)){app.finishBodyColumnResize(true);return 0;}
            app.moveBodyColumnResize({GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;
        }
        if(m==WM_LBUTTONUP){app.moveBodyColumnResize({GET_X_LPARAM(l),GET_Y_LPARAM(l)});app.finishBodyColumnResize(true);return 0;}
        if(m==WM_CANCELMODE||(m==WM_CAPTURECHANGED&&GetCapture()!=h)||(m==WM_KEYDOWN&&w==VK_ESCAPE)){
            app.finishBodyColumnResize(false);return 0;
        }
        if(m==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));return TRUE;}
        if(m==WM_KEYDOWN||m==WM_KEYUP||m==WM_CHAR)return 0;
        if(m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK||m==WM_RBUTTONDOWN||m==WM_RBUTTONUP||m==WM_MOUSEWHEEL||m==WM_MOUSEHWHEEL)return 0;
        if(m==WM_NCDESTROY)app.bodyColumnResize={};
    }
    // Consume an arrow gesture before the native list can select or drag a row.
    if(app.categoryArrowPressed){
        if(m==WM_LBUTTONUP){app.finishCategoryArrow(true,{GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;}
        if(m==WM_CANCELMODE||(m==WM_CAPTURECHANGED&&GetCapture()!=h)||(m==WM_KEYDOWN&&w==VK_ESCAPE)||m==WM_NCDESTROY){
            app.finishCategoryArrow(false);
            if(m!=WM_NCDESTROY)return 0;
        }
        if(m==WM_MOUSEMOVE){if(!(w&MK_LBUTTON))app.finishCategoryArrow(false);return 0;}
        if(m==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}
        if(m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK||m==WM_RBUTTONDOWN||m==WM_RBUTTONUP)return 0;
    }
    if(app.ruleDrag.source>=0){
        // The animated body is a single buffered frame, not an overlay on
        // top of the native selection. Leave the child header independent.
        if(m==WM_PAINT||m==WM_PRINTCLIENT){
            PAINTSTRUCT ps{};const bool normalPaint=m==WM_PAINT&&!w;
            HDC dc=normalPaint?BeginPaint(h,&ps):reinterpret_cast<HDC>(w);
            app.paintRuleDragFrame(dc);
            if(normalPaint)EndPaint(h,&ps);
            return 0;
        }
        if(m==WM_ERASEBKGND)return 1;
        if(m==WM_MOUSELEAVE||m==WM_MOUSEHOVER)return 0;
        if(m==WM_MOUSEMOVE){app.moveRuleDrag({GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;}
        if(m==WM_LBUTTONUP){app.dropRuleDrag({GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;}
        if(m==WM_CAPTURECHANGED&&app.ruleDrag.manualCapture&&app.ruleDrag.dropping)return 0;
        if(m==WM_CANCELMODE||(m==WM_CAPTURECHANGED&&GetCapture()!=h&&!app.ruleDrag.dropping)||(m==WM_KEYDOWN&&w==VK_ESCAPE)){
            app.cancelRuleDrag();return 0;
        }
        if(m==WM_SETCURSOR){SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));return TRUE;}
        if(m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK||m==WM_RBUTTONDOWN||m==WM_RBUTTONUP)return 0;
    }
    if(app.armedDragRow>=0){
        if(m==WM_MOUSEMOVE){
            POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
            if(!(w&MK_LBUTTON)&&!(GetAsyncKeyState(VK_LBUTTON)&0x8000)){app.cancelRuleDrag();return 0;}
            if(std::abs(point.x-app.armedDragPoint.x)>=std::max(1,GetSystemMetrics(SM_CXDRAG))||std::abs(point.y-app.armedDragPoint.y)>=std::max(1,GetSystemMetrics(SM_CYDRAG))){
                const int source=app.armedDragRow;const auto start=app.armedDragPoint;app.armedDragRow=-1;
                auto selection=std::move(app.armedDragSelection);
                app.beginRuleDrag(source,start,std::move(selection));
                if(app.ruleDrag.source>=0)app.moveRuleDrag(point);else if(GetCapture()==h)ReleaseCapture();
            }
            return 0;
        }
        if(m==WM_LBUTTONUP){
            const int row=app.armedDragRow;const auto modifiers=app.armedDragModifiers;
            const int anchor=app.armedDragAnchor;app.armedDragRow=-1;app.armedDragSelection.clear();
            if(GetCapture()==h)ReleaseCapture();
            // A plain click collapses the selection. Do not synthesize a late
            // button-down (native list views may enter a drag-detection loop).
            if(row>=0&&row<ListView_GetItemCount(h)){
                SendMessageW(h,WM_SETREDRAW,FALSE,0);
                const int count=ListView_GetItemCount(h);
                // Only a release without a drag performs ordinary modifier
                // selection. Keeping Ctrl or Shift held while dragging is safe.
                if(modifiers&MK_SHIFT){
                    const int base=anchor>=0&&anchor<count?anchor:row;
                    if(!(modifiers&MK_CONTROL)){ListView_SetItemState(h,-1,0,LVIS_SELECTED);}
                    for(int i=std::min(base,row);i<=std::max(base,row);++i){ListView_SetItemState(h,i,LVIS_SELECTED,LVIS_SELECTED);}
                    ListView_SetItemState(h,row,LVIS_FOCUSED,LVIS_FOCUSED);
                }else if(modifiers&MK_CONTROL){
                    ListView_SetItemState(h,row,LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
                    ListView_SetSelectionMark(h,row);
                }else{
                    ListView_SetItemState(h,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
                    ListView_SetItemState(h,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
                    ListView_SetSelectionMark(h,row);
                }
                SendMessageW(h,WM_SETREDRAW,TRUE,0);
                app.invalidateRuleBody();
            }
            app.invalidate();return 0;
        }
        if((m==WM_CAPTURECHANGED&&GetCapture()!=h)||m==WM_CANCELMODE||(m==WM_KEYDOWN&&w==VK_ESCAPE)){app.cancelRuleDrag();app.invalidate();return 0;}
        if(m==WM_RBUTTONDOWN||m==WM_LBUTTONDBLCLK){app.cancelRuleDrag();}
    }
    if(m==WM_SIZE||m==WM_HSCROLL){auto result=DefSubclassProc(h,m,w,l);InvalidateRect(h,nullptr,FALSE);if(auto header=ListView_GetHeader(h))InvalidateRect(header,nullptr,FALSE);return result;}
    if(m==WM_NOTIFY&&l){auto* n=reinterpret_cast<NMHEADERW*>(l);if(n->hdr.hwndFrom==ListView_GetHeader(h)){
        if(n->hdr.code==HDN_BEGINDRAG){app.cancelRuleDrag();return FALSE;}
        if(n->hdr.code==HDN_ENDDRAG){
            const auto result=DefSubclassProc(h,m,w,l);
            PostMessageW(app.h,COLUMN_ORDER_CHANGED,0,0);
            return result;
        }
        if((n->hdr.code==HDN_TRACKW||n->hdr.code==HDN_ITEMCHANGINGW)&&!app.sizingColumns&&n->pitem&&(n->pitem->mask&HDI_WIDTH)&&n->iItem>=0&&n->iItem<3)n->pitem->cxy=std::max(n->pitem->cxy,app.px(n->iItem==0?70:n->iItem==2?100:40));
        if(n->hdr.code==HDN_ITEMCHANGEDW||n->hdr.code==HDN_TRACKW){auto result=DefSubclassProc(h,m,w,l);InvalidateRect(h,nullptr,FALSE);InvalidateRect(n->hdr.hwndFrom,nullptr,FALSE);return result;}
        if(n->hdr.code==HDN_ENDTRACKW){auto col=n->iItem;int width=n->pitem&&(n->pitem->mask&HDI_WIDTH)?n->pitem->cxy:0;auto result=DefSubclassProc(h,m,w,l);if(!app.sizingColumns)PostMessageW(app.h,COLUMN_RESIZE_DONE,static_cast<WPARAM>(col),width);return result;}
    }}
    if(m==WM_KEYDOWN&&w==VK_F2){if(auto cat=app.selectedCategory())app.renameCategory(cat);else if(app.selectedIndices().size()==1)app.beginRename(app.selectedIndex());return 0;}
    if(m==WM_KEYDOWN&&w==VK_DELETE){if(auto cat=app.selectedCategory())app.deleteCategory(cat);else app.deleteRules(app.selectedIndices());return 0;}
    if(m==WM_KEYDOWN&&w==VK_RETURN){if(auto cat=app.selectedCategory()){app.toggleCategory(cat);return 0;}}
    if(m==WM_KEYDOWN&&w=='A'&&(GetKeyState(VK_CONTROL)&0x8000)){
        ListView_SetItemState(h,-1,LVIS_SELECTED,LVIS_SELECTED);
        for(int i=0;i<ListView_GetItemCount(h);++i)if(app.categoryAt(i))ListView_SetItemState(h,i,0,LVIS_SELECTED|LVIS_FOCUSED);
        return 0;
    }
    if(m==WM_SETCURSOR&&reinterpret_cast<HWND>(w)==h&&LOWORD(l)==HTCLIENT){
        POINT point{};if(GetCursorPos(&point)){ScreenToClient(h,&point);if(app.bodyColumnAt(point)>=0){SetCursor(LoadCursorW(nullptr,IDC_SIZEWE));return TRUE;}if(app.categoryArrowAt(point)){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}}
    }
    if((m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK)&&app.beginBodyColumnResize({GET_X_LPARAM(l),GET_Y_LPARAM(l)}))return 0;
    if((m==WM_LBUTTONDOWN||m==WM_LBUTTONDBLCLK)&&app.beginCategoryArrow({GET_X_LPARAM(l),GET_Y_LPARAM(l)},m==WM_LBUTTONDBLCLK))return 0;
    if(m==WM_LBUTTONDOWN&&app.armGroupDrag({GET_X_LPARAM(l),GET_Y_LPARAM(l)},w))return 0;
    if(m==WM_LBUTTONDBLCLK&&app.editRuleAt({GET_X_LPARAM(l),GET_Y_LPARAM(l)}))return 0;
    if(m==WM_RBUTTONDOWN){LVHITTESTINFO hit{};hit.pt={GET_X_LPARAM(l),GET_Y_LPARAM(l)};int row=ListView_SubItemHitTest(h,&hit);if(row>=0&&(ListView_GetItemState(h,row,LVIS_SELECTED)&LVIS_SELECTED)){SetFocus(h);return 0;}}
    if(m==WM_RBUTTONUP){POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};ClientToScreen(h,&pt);app.ruleMenu(pt);return 0;}
    if(m==WM_NCDESTROY)RemoveWindowSubclass(h,rulesListProc,id);
    return DefSubclassProc(h,m,w,l);
}

LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    try{
        if(m==app.taskbar&&app.taskbar){app.tray(true);resetVirtualDesktops();return 0;}
        switch(m){
        case WM_CREATE:{
            app.h=h; app.currentDpi=GetDpiForWindow(h); app.scale=app.currentDpi/96.f;
            app.ruleIcons.attach(h,RULE_ICONS_READY);
            app.icon=(HICON)LoadImageW(app.inst,MAKEINTRESOURCEW(101),IMAGE_ICON,32,32,LR_DEFAULTCOLOR);
            app.lightIcon=loadTrayGlyph(app.inst,102);
            app.darkIcon=loadTrayGlyph(app.inst,103);
            SendMessageW(h,WM_SETICON,ICON_BIG,(LPARAM)app.icon); SendMessageW(h,WM_SETICON,ICON_SMALL,(LPARAM)app.icon);
            app.taskbar=RegisterWindowMessageW(L"TaskbarCreated");
            if(app.taskbar)ChangeWindowMessageFilterEx(h,app.taskbar,MSGFLT_ALLOW,nullptr);
            auto make=[&](DWORD ex,LPCWSTR cls,LPCWSTR text,DWORD style,int id){return CreateWindowExW(ex,cls,text,WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|style,0,0,0,0,h,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),app.inst,nullptr);};
            app.tabs=make(0,TOOLBARCLASSNAMEW,L"",WS_TABSTOP|TBSTYLE_FLAT|TBSTYLE_LIST|CCS_NOPARENTALIGN|CCS_NORESIZE|CCS_NODIVIDER,IDC_TABS);
            if(app.tabs){SetWindowSubclass(app.tabs,profileTabsProc,1,0);SendMessageW(app.tabs,TB_BUTTONSTRUCTSIZE,sizeof(TBBUTTON),0);SendMessageW(app.tabs,TB_SETEXTENDEDSTYLE,0,TBSTYLE_EX_MIXEDBUTTONS|TBSTYLE_EX_HIDECLIPPEDBUTTONS|TBSTYLE_EX_DOUBLEBUFFER);SendMessageW(app.tabs,TB_SETMAXTEXTROWS,1,0);}
            app.profileMore=make(0,L"BUTTON",L"…",WS_TABSTOP|BS_PUSHBUTTON,IDC_PROFILE_MORE);
            app.settingsBtn=make(0,L"BUTTON",tr(L"Settings..."),WS_TABSTOP|BS_PUSHBUTTON,IDC_SETTINGS);
            app.list=make(0,WC_LISTVIEWW,L"",WS_BORDER|WS_TABSTOP|LVS_REPORT|LVS_SHOWSELALWAYS|LVS_EDITLABELS|LVS_OWNERDRAWFIXED,IDC_RULES);
            if(app.list){SetWindowSubclass(app.list,rulesListProc,1,0);ListView_SetExtendedListViewStyle(app.list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP|LVS_EX_HEADERDRAGDROP);const wchar_t* labels[]={tr(L"Rules"),tr(L"Created"),tr(L"In use")};for(int i=0;i<3;++i){LVCOLUMNW col{};col.mask=LVCF_TEXT|LVCF_WIDTH|LVCF_FMT;col.pszText=const_cast<wchar_t*>(labels[i]);col.cx=app.px(i==0?300:i==1?154:148);col.fmt=LVCFMT_LEFT;ListView_InsertColumn(app.list,i,&col);}if(auto header=ListView_GetHeader(app.list)){SetWindowLongPtrW(header,GWL_STYLE,(GetWindowLongPtrW(header,GWL_STYLE)&~(HDS_NOSIZING|HDS_HOTTRACK))|HDS_FULLDRAG);SetWindowTheme(header,L"",L"");SetWindowSubclass(header,rulesHeaderProc,1,0);}}
            app.restoreColumnOrder();
            app.statusBar=make(0,STATUSCLASSNAMEW,L"",CCS_NORESIZE|CCS_NOPARENTALIGN|CCS_NODIVIDER|SBARS_SIZEGRIP,0);
            if(app.statusBar){int parts[]={1,-1};SendMessageW(app.statusBar,SB_SETPARTS,2,reinterpret_cast<LPARAM>(parts));SendMessageW(app.statusBar,SB_SETTEXTW,0|SBT_NOBORDERS,reinterpret_cast<LPARAM>(L""));SendMessageW(app.statusBar,SB_SETTEXTW,1|SBT_NOBORDERS,reinterpret_cast<LPARAM>((std::wstring(L"\t\t")+appVersion).c_str()));}
            app.searchEdit=make(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_TABSTOP|ES_AUTOHSCROLL,IDC_SEARCH);
            app.newRuleBtn=make(0,L"BUTTON",tr(L"New rule/Update rule"),WS_TABSTOP|BS_PUSHBUTTON,IDC_NEW_RULE);
            if(!app.newRuleBtn)return -1;
            themeTargetLabel(app.newRuleBtn,true);
            if(!attachWindowTargetDrag(app.newRuleBtn,
                [](const WindowInfo& window){app.dropRuleTarget(window);},
                [](bool active){app.say(tr(active?L"Drag onto a window and release. Esc cancels.":L"Window selection cancelled."));},
                []{app.say(tr(L"Ready"));app.addRule();}
            ))return -1;
            if(!app.tabs||!app.settingsBtn||!app.list||!app.statusBar||!app.profileMore||!app.searchEdit||!app.newRuleBtn)return -1;
            app.updateFonts(GetDpiForWindow(h));SendMessageW(app.searchEdit,EM_SETCUEBANNER,TRUE,(LPARAM)tr(L"Search rules"));app.layoutChildControls();app.theme();
            app.engine.readOnly=app.readOnly; app.engine.start(h,&app.c); if(app.monitorDisplays())app.displayWait.observe(currentDisplayLayout(),GetTickCount64()); if(app.readOnly)app.engine.enabled=false; if(app.autoResolutionEnabled())app.autoResolution.prime(currentDisplayLayout()); app.tray(true);
            if(!SetTimer(h,TRAY_HEALTH_TIMER,1000,nullptr))runtime::log("tray-timer-failed",GetLastError());
            app.updateScreenCaptureHook();
            WTSRegisterSessionNotification(h,NOTIFY_FOR_THIS_SESSION);
            app.displayNotification=RegisterPowerSettingNotification(h,&GUID_CONSOLE_DISPLAY_STATE,DEVICE_NOTIFY_WINDOW_HANDLE);
            {
                DEV_BROADCAST_DEVICEINTERFACE_W monitorFilter{};
                monitorFilter.dbcc_size=sizeof monitorFilter;
                monitorFilter.dbcc_devicetype=DBT_DEVTYP_DEVICEINTERFACE;
                monitorFilter.dbcc_classguid=monitorDeviceInterfaceGuid;
                app.monitorDeviceNotification=RegisterDeviceNotificationW(h,&monitorFilter,DEVICE_NOTIFY_WINDOW_HANDLE);
            }
            if(!app.registerOpenHotkey(app.openModifiers(),app.openKey()))app.engine.note(tr(L"Main window hotkey unavailable."));
            for(auto [id,key]:{std::pair<int,int>{HK_CAPTURE,'C'},{HK_RESTORE,'R'},{HK_PAUSE,'P'}}) if(!RegisterHotKey(h,id,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,key)) app.engine.note(tr(L"Global hotkey unavailable: ")+std::wstring(1,(wchar_t)key));
            if(!app.readOnly) app.save();
            int ready=0;for(auto& r:app.profile().rules)if(canRunRule(r))++ready;
            if(app.pausedByMigration){
                auto message=tr(L"Rules disabled because they used removed conditions: ")+std::to_wstring(app.pausedByMigration);
                app.engine.note(message);app.say(std::move(message));
            }else app.say((app.engine.enabled?tr(L"Engine running · "):tr(L"Engine paused · "))+std::to_wstring(ready)+tr(L" executable rules"));
            app.initializing=false; app.refresh(); return 0; }
        case UI_REFRESH: app.refresh();return 0;
        case SCREEN_CAPTURE:app.screenshot(reinterpret_cast<HWND>(w));return 0;
        case RULE_ICONS_READY:app.invalidateRuleBody();return 0;
        case COLUMN_RESIZE_DONE:app.rememberColumn(static_cast<int>(w),static_cast<int>(l));return 0;
        case COLUMN_ORDER_CHANGED:app.rememberColumnOrder();return 0;
        case PROFILE_EDIT_DONE:if(app.profileEdit==reinterpret_cast<HWND>(l)){bool focused=GetFocus()==app.profileEdit;app.finishProfileRename(w!=0);if(focused)SetFocus(app.tabs);}return 0;
        case WM_COMMAND:
            if(LOWORD(w)==IDC_PROFILE_MORE&&HIWORD(w)==BN_CLICKED){app.profileMenu();return 0;}
            if(reinterpret_cast<HWND>(l)==app.tabs&&LOWORD(w)>=PROFILE_FIRST){auto idx=static_cast<size_t>(LOWORD(w)-PROFILE_FIRST);app.finishProfileRename(true);if(idx<app.c.profiles.size()&&idx!=app.engine.active)app.activate(idx);SetFocus(app.tabs);return 0;}
            if(LOWORD(w)==IDC_NEW_RULE && HIWORD(w)==BN_CLICKED){app.addRule();return 0;}
            if(LOWORD(w)==IDC_SETTINGS && HIWORD(w)==BN_CLICKED){app.showSettings();return 0;}
            if(LOWORD(w)==IDC_SEARCH && HIWORD(w)==EN_CHANGE){app.invalidate();return 0;}
            break;
        case WM_MEASUREITEM:{auto* d=reinterpret_cast<MEASUREITEMSTRUCT*>(l);if(d&&d->CtlID==IDC_RULES){d->itemHeight=app.px(21);return TRUE;}break;}
        case WM_DRAWITEM:{auto* d=reinterpret_cast<DRAWITEMSTRUCT*>(l);if(d&&d->CtlID==IDC_RULES&&d->hwndItem==app.list){app.paintRuleRow(*d);return TRUE;}break;}
        // The parent-owned rounded list frame is painted with the background
        // in one buffered pass. WS_CLIPCHILDREN protects the native list.
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);app.paintMainBackground(dc);EndPaint(h,&ps);return 0;}
        case WM_PRINTCLIENT:app.paintMainBackground(reinterpret_cast<HDC>(w));return 0;
        case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:
            return themeControlColor(m,w,l);
        case WM_NOTIFY:{
            auto hdr=reinterpret_cast<NMHDR*>(l);if(!hdr)return 0;if(hdr->hwndFrom==app.tabs&&hdr->code==NM_CUSTOMDRAW)return app.drawProfileTab(reinterpret_cast<NMTBCUSTOMDRAW*>(l));
            if(hdr->hwndFrom==app.list&&hdr->code==NM_CUSTOMDRAW)return app.drawRuleList(*reinterpret_cast<NMCUSTOMDRAW*>(l));
            if(hdr->hwndFrom==app.list&&hdr->code==LVN_BEGINLABELEDITW)return app.onBeginRename(reinterpret_cast<NMLVDISPINFOW*>(l));
            if(hdr->hwndFrom==app.list&&hdr->code==LVN_ENDLABELEDITW)return app.onEndRename(reinterpret_cast<NMLVDISPINFOW*>(l));
            if(app.initializing||app.refreshing)return 0;
            if(hdr->hwndFrom!=app.list)break;
            if(app.renderedProfile!=app.engine.active)return 0;
            if(hdr->code==LVN_BEGINDRAG){
                auto* drag=reinterpret_cast<NMLISTVIEW*>(l);
                app.beginRuleDrag(drag->iItem,drag->ptAction);
                return 0;
            }
            if(hdr->code==LVN_COLUMNCLICK){app.sortBy(reinterpret_cast<NMLISTVIEW*>(l)->iSubItem);return 0;}
            if(hdr->code==LVN_ITEMCHANGED){auto* n=reinterpret_cast<NMLISTVIEW*>(l);if(n->iItem<0||!(n->uChanged&LVIF_STATE))return 0;auto idx=app.indexAt(n->iItem);
                if((n->uNewState^n->uOldState)&LVIS_SELECTED){RECT row{};if(ListView_GetItemRect(app.list,n->iItem,&row,LVIR_BOUNDS)){RECT client{};GetClientRect(app.list,&client);row.left=client.left;row.right=client.right;InvalidateRect(app.list,&row,FALSE);}}
                if(idx>=app.profile().rules.size()){
                    if((n->uNewState&LVIS_SELECTED)&&!(n->uOldState&LVIS_SELECTED))app.sel=-1;
                    return 0;
                }
                if((n->uNewState&LVIS_SELECTED)&&!(n->uOldState&LVIS_SELECTED))app.sel=static_cast<int>(idx);
                return 0;}
            if(hdr->code==LVN_KEYDOWN){auto* n=reinterpret_cast<NMLVKEYDOWN*>(l);auto idx=app.selectedIndex();if(idx<app.profile().rules.size()){if(n->wVKey==VK_F2)app.beginRename(idx);else if(n->wVKey==VK_RETURN)app.editRule(idx);else if(n->wVKey==VK_DELETE)app.deleteRules(app.selectedIndices());}return 0;}break;}
        case WM_CONTEXTMENU:if(reinterpret_cast<HWND>(w)==app.tabs){app.profileContext({GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;}if(reinterpret_cast<HWND>(w)==app.list){app.ruleMenu({GET_X_LPARAM(l),GET_Y_LPARAM(l)});return 0;}break;
        case WM_SIZE:if(w!=SIZE_MINIMIZED)app.layoutChildControls();return 0;
        case WM_EXITSIZEMOVE:app.layoutChildControls();app.invalidateRuleBody();return 0;
        case WM_GETMINMAXINFO:{auto p=(MINMAXINFO*)l;p->ptMinTrackSize={LONG(480*app.scale),LONG(300*app.scale)};return 0;}
        case WM_DPICHANGED:{invalidateDisplayCache();app.finishBodyColumnResize(false);app.cancelRuleDrag();publishPrePlacement(app.engine);app.scale=HIWORD(w)/96.f;app.updateFonts(HIWORD(w));auto r=(RECT*)l;SetWindowPos(h,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);app.layoutChildControls();return 0;}
        case WM_SETTINGCHANGE:{
            if(w==SPI_SETWORKAREA){
                invalidateDisplayCache();
                app.engine.nextDisplayRetry=0;
                app.pollDisplays(true);
                if(!app.engine.displayHold){publishPrePlacement(app.engine);app.engine.wake();}
                return 0;
            }
            app.updateScreenCaptureHook();
            const wchar_t* area=reinterpret_cast<const wchar_t*>(l);
            const bool metricsOrDpi=(w==SPI_SETNONCLIENTMETRICS||w==SPI_SETICONTITLELOGFONT||w==SPI_SETHIGHCONTRAST||w==SPI_SETLOGICALDPIOVERRIDE);
            const bool themeChanged=!area||!wcscmp(area,L"ImmersiveColorSet")||!wcscmp(area,L"WindowsThemeElement")||!wcscmp(area,L"Policy");
            if(metricsOrDpi){
                invalidateDisplayCache();
                publishPrePlacement(app.engine);
                app.updateFonts(GetDpiForWindow(h));
                app.layoutChildControls();
            }
            if(metricsOrDpi||themeChanged){app.theme();app.tray(false);}
            return 0;
        }
        case WM_SYSCOLORCHANGE:case WM_THEMECHANGED:case WM_DWMCOLORIZATIONCOLORCHANGED:app.theme();app.tray(false);return 0;
        case WM_KEYDOWN:if(w==VK_ESCAPE){if(app.finishBodyColumnResize(false)||app.cancelRuleDrag()||cancelWindowTargetDrag(app.newRuleBtn))return 0;if(ListView_GetEditControl(app.list)){app.cancelRename();return 0;}ShowWindow(h,SW_HIDE);return 0;}if(w==VK_F5){app.invalidate();return 0;}break;
        case ENGINE_DISPATCH: app.engine.tick();app.refreshLiveRules(); return 0;
        case WM_TIMER:
            if(w==RULE_DRAG_TIMER){app.animateRuleDrag();return 0;}
            if(w==RULE_FLASH_TIMER){app.advanceRuleFlashes();return 0;}
            if(w==TRAY_HEALTH_TIMER){app.pollTray();return 0;}
            if(w==DISPLAY_SETTLE_TIMER){app.pollDisplays(true);return 0;}
            if(w==1){ app.pollDisplays(false);app.engine.tick();app.refreshLiveRules(); }
            return 0;
        case WM_HOTKEY:{ auto f=GetForegroundWindow(); switch(w){ case HK_OPEN: app.show(); break; case HK_CAPTURE: if(app.permitted())app.engine.remember(f); break; case HK_RESTORE: app.pauseRestore(); break; case HK_PAUSE: app.toggle(); break; } app.invalidate(); return 0; }
        case WM_DEVICECHANGE:
            if(w==DBT_DEVICEARRIVAL||w==DBT_DEVICEREMOVECOMPLETE||w==DBT_DEVNODES_CHANGED){
                invalidateDisplayCache();
                app.engine.nextDisplayRetry=0;
                app.pollDisplays(true);
                if(!app.engine.displayHold&&!app.engine.displayWaiting.empty())app.engine.wake();
            }
            return TRUE;
        case WM_DISPLAYCHANGE:
            invalidateDisplayCache();
            app.engine.nextDisplayRetry=0;
            app.signalAutoResolution();
            if(app.monitorDisplays()||app.engine.displayHold)
                app.signalDisplayChange(currentDisplayLayout(true),GetTickCount64(),app.displayPower.wasOff||app.autoResolutionSleeping);
            else{publishPrePlacement(app.engine);app.engine.wake();}
            app.pollDisplays(false);
            return 0;
        case WM_POWERBROADCAST:
            if(w==PBT_APMSUSPEND){app.autoResolutionSleeping=true;app.beginDisplayWait(false,true);if(app.displayWait.holding)app.displayWait.awake=false;}
            if(w==PBT_APMRESUMEAUTOMATIC){invalidateDisplayCache();app.engine.nextDisplayRetry=0;app.autoResolutionSleeping=false;app.wakeAutoResolution();app.beginDisplayWait(true,true);app.runProfileTrigger("trigger.resume",tr(L"resuming from sleep"));app.pollDisplays(true);}
            if(w==PBT_APMRESUMESUSPEND){invalidateDisplayCache();app.autoResolutionSleeping=false;app.wakeAutoResolution();if(app.engine.displayHold)app.beginDisplayWait(true,true);app.pollDisplays(true);}
            if(w==PBT_POWERSETTINGCHANGE&&l){
                const auto& power=*reinterpret_cast<const POWERBROADCAST_SETTING*>(l);
                DWORD displayState=0;
                if(IsEqualGUID(power.PowerSetting,GUID_CONSOLE_DISPLAY_STATE)&&power.DataLength==sizeof displayState){
                    std::memcpy(&displayState,power.Data,sizeof displayState);
                    const auto action=app.displayPower.observe(displayState,app.engine.displayHold);
                    if(action.turnedOff){app.beginDisplayWait(false,true);if(app.displayWait.holding)app.displayWait.awake=false;}
                    if(action.wokeFromOff){invalidateDisplayCache();app.engine.nextDisplayRetry=0;app.wakeAutoResolution();app.beginDisplayWait(true,true);app.runProfileTrigger("trigger.displayOn",tr(L"the display waking up"));app.pollDisplays(true);}
                }
            }
            return TRUE;
        case WM_WTSSESSION_CHANGE:
            if(w==WTS_SESSION_LOGON)app.runProfileTrigger("trigger.logon",tr(L"sign-in"));
            if(w==WTS_SESSION_UNLOCK)app.runProfileTrigger("trigger.unlock",tr(L"session unlock"));
            return 0;
        case TRAY:
            switch(LOWORD(l)){
                // The Shell can also send NIN_SELECT for the same mouse click.
                case WM_LBUTTONUP:case NIN_KEYSELECT:app.toggleMainWindow();break;
                case WM_CONTEXTMENU:case WM_RBUTTONUP:app.trayMenu();break;
            }
            return 0;
        case INSTANCE: app.show(); return 0;
        case WM_CLOSE: app.hideMainWindow();return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION: if(w){runtime::intentionalExit();app.engine.restoreStyles();}return 0;
        case WM_DESTROY:
            KillTimer(h,TRAY_HEALTH_TIMER);
            app.disarmSettleTimer();
            app.prepareExit();
            if(app.settings)DestroyWindow(app.settings);
            app.finishProfileRename(false);
            app.engine.stop();
            if(app.engine.config&&!app.readOnly)app.save();
            { NOTIFYICONDATAW n{}; n.cbSize=sizeof n; n.hWnd=h; n.uID=1; Shell_NotifyIconW(NIM_DELETE,&n); }
            for(int i=1;i<=5;i++)UnregisterHotKey(h,i); WTSUnRegisterSessionNotification(h);
            if(app.monitorDeviceNotification)UnregisterDeviceNotification(app.monitorDeviceNotification);
            if(app.displayNotification)UnregisterPowerSettingNotification(app.displayNotification);
            if(app.icon)DestroyIcon(app.icon); if(app.lightIcon)DestroyIcon(app.lightIcon); if(app.darkIcon)DestroyIcon(app.darkIcon); if(app.ui)DeleteObject(app.ui); if(app.tabBold)DeleteObject(app.tabBold);if(app.ruleBold)DeleteObject(app.ruleBold);
            
            PostQuitMessage(0); return 0;
        }
    } catch(const std::exception& e){
        if(m==ENGINE_DISPATCH||m==WM_TIMER||m==WM_DISPLAYCHANGE||m==WM_DEVICECHANGE||m==WM_POWERBROADCAST||m==app.taskbar){
            runtime::log("background-handler-exception",m);try{app.engine.note(L"Background handler failed: "+wide(e.what()));}catch(...){}return 0;
        }
        if(m==WM_CREATE){runtime::log("main-window-create-exception");return -1;}
        app.error(e);return 0;
    } catch(...){runtime::log("unknown-window-handler-exception",m);if(m==WM_CREATE)return -1;return 0;}
    return DefWindowProcW(h,m,w,l);
}

} // namespace

int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,LPWSTR,int show){
    app.inst=inst;runtime::initPaths();
    // All persistent paths are absolute; never hold the portable folder as CWD.
    wchar_t systemDir[MAX_PATH]{};auto systemLen=GetSystemDirectoryW(systemDir,MAX_PATH);if(systemLen&&systemLen<MAX_PATH)SetCurrentDirectoryW(systemDir);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto co=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    struct ComCleanup {HRESULT result;~ComCleanup(){if(SUCCEEDED(result))CoUninitialize();}} cleanup{co};
    int count{};
    auto args=CommandLineToArgvW(GetCommandLineW(),&count);
    struct ArgsCleanup {LPWSTR* args;~ArgsCleanup(){if(args)LocalFree(args);}} arguments{args};
    if(count==5&&wcscmp(args[1],L"--recovery-watch")==0&&(wcscmp(args[4],L"0")==0||wcscmp(args[4],L"1")==0))return runtime::monitor(args[2],args[3],args[4][0]==L'1');
    if(count==5&&wcscmp(args[1],L"--set-startup-task")==0){
        if(FAILED(co))return static_cast<int>(co);
        const auto sid=currentUserSid();
        if(!elevated()||sid.empty()||sid!=args[4])return static_cast<int>(E_ACCESSDENIED);
        if((wcscmp(args[2],L"0")&&wcscmp(args[2],L"1"))||(wcscmp(args[3],L"0")&&wcscmp(args[3],L"1")))return static_cast<int>(E_INVALIDARG);
        return static_cast<int>(writeStartupTask(args[2][0]==L'1',args[3][0]==L'1'));
    }
    const bool logon=count==2&&wcscmp(args[1],L"--startup")==0;
    const bool recovering=count==2&&wcscmp(args[1],L"--recover")==0;
    const bool elevatedLaunch=count==3&&wcscmp(args[1],L"--run-elevated")==0;
    if(elevatedLaunch&&(!elevated()||currentUserSid()!=args[2]))return static_cast<int>(E_ACCESSDENIED);
    app.mutex=CreateMutexW(nullptr,FALSE,L"Local\\miniWindowManager.0.1");
    if(app.mutex&&GetLastError()==ERROR_ALREADY_EXISTS){if(!logon&&!recovering)if(auto h=FindWindowW(L"miniWindowManager.Main",nullptr))PostMessageW(h,INSTANCE,0,0);CloseHandle(app.mutex);return 0;}
    app.load();
    if(!logon&&!recovering&&!app.readOnly&&num(app.c.options,"runAsAdmin")&&!elevated()&&canElevate()){
        if(app.mutex)CloseHandle(app.mutex);
        const auto requested=std::wstring(L"--run-elevated ")+currentUserSid();
        if(launchElevated(nullptr,requested.c_str()))return 0;
        if(GetLastError()==ERROR_CANCELLED)return 0;
        return 1;
    }
    runtime::installDiagnostics();
    if(!app.readOnly)app.ruleIcons.migrateCustomIcons(app.c);
    configureRuleEditor(app.c.options,[]{if(!app.readOnly&&!app.quitting)app.save();});
    INITCOMMONCONTROLSEX cc{sizeof cc,ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES|ICC_STANDARD_CLASSES};if(!InitCommonControlsEx(&cc))return 1;
    WNDCLASSEXW profileDialog{sizeof profileDialog};
    profileDialog.lpfnWndProc=DefDlgProcW;profileDialog.cbWndExtra=DLGWINDOWEXTRA;profileDialog.hInstance=inst;
    profileDialog.hCursor=LoadCursorW(nullptr,IDC_ARROW);profileDialog.hbrBackground=themeBrush(COLOR_BTNFACE);
        profileDialog.lpszClassName=profileSettingsClass;
    if(!RegisterClassExW(&profileDialog))return 1;
    WNDCLASSEXW wc{}; wc.cbSize=sizeof wc; wc.hInstance=inst; wc.lpfnWndProc=proc; wc.style=0; wc.lpszClassName=L"miniWindowManager.Main"; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hbrBackground=themeBrush(COLOR_BTNFACE); wc.hIcon=LoadIconW(inst,MAKEINTRESOURCEW(101));
    if(!RegisterClassExW(&wc)) return 1;
    HWND h=CreateWindowExW(0,wc.lpszClassName,L"miniWindowManager",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,980,620,nullptr,nullptr,inst,nullptr);
    if(!h){runtime::log("main-window-create-failed",GetLastError());return 1;}
    runtime::startMonitor(recovering);
    if(elevated())ChangeWindowMessageFilterEx(h,INSTANCE,MSGFLT_ALLOW,nullptr);
    // A scheduled sign-in launch is also an application startup. Reapply at
    // most once, retaining the existing sign-in diagnostic when both are set.
    // Do not freeze a normal interactive launch in displayHold when monitors are already stable.
    if(logon&&app.reapplyOnDisplayChange()){app.beginDisplayWait(true,true);app.signalDisplayChange(currentDisplayLayout(true),GetTickCount64(),true);}
    const bool ranStartupTrigger=(logon&&num(app.profile().options,"trigger.logon"))||num(app.profile().options,"trigger.appStart");
    if(logon&&num(app.profile().options,"trigger.logon"))
        app.runProfileTrigger("trigger.logon",tr(L"sign-in"));
    else
        app.runProfileTrigger("trigger.appStart",tr(L"application startup"));
    if(!app.engine.displayHold&&(recovering||ranStartupTrigger||(!logon&&app.reapplyOnDisplayChange())))
        app.engine.beginDisplayRecovery(ranStartupTrigger);
    if(!logon&&!recovering){ShowWindow(h,appWindowShowMode(h,show));UpdateWindow(h);}
    MSG msg{}; int messageResult{}; while((messageResult=GetMessageW(&msg,nullptr,0,0))>0){ if(app.settings&&IsDialogMessageW(app.settings,&msg))continue; if(msg.message==WM_KEYDOWN&&GetAncestor(msg.hwnd,GA_ROOT)==h&&!ListView_GetEditControl(app.list)&&msg.hwnd!=app.profileEdit){if(msg.wParam==VK_TAB&&IsDialogMessageW(h,&msg))continue;if(msg.wParam==VK_ESCAPE||msg.wParam==VK_F5){SendMessageW(h,WM_KEYDOWN,msg.wParam,msg.lParam);continue;}} TranslateMessage(&msg); DispatchMessageW(&msg); }
    if(messageResult<0)runtime::log("message-loop-failed",GetLastError());
    else runtime::log("message-loop-ended",static_cast<DWORD>(msg.wParam));
    if(!app.ruleIcons.waitForIdle(500))TerminateProcess(GetCurrentProcess(),ERROR_TIMEOUT);
    if(app.mutex)CloseHandle(app.mutex);
    runtime::closeMonitor();
    return messageResult<0?1:static_cast<int>(msg.wParam);
}
