#pragma once
#include <windows.h>
#include <string_view>
#include <vector>
#include <algorithm>
namespace mwm {
// Render opaque custom surfaces off-screen, then present in one GDI copy.
// A memory DC is intentionally local to the paint; no retained DCs that
// would delay WS_EX_COMPOSITED presentation or survive a DPI change.
template<class Draw> void bufferedDraw(HDC target,RECT area,Draw&& draw){
    if(!target||area.right<=area.left||area.bottom<=area.top)return;
    RECT clip{};
    const int region=GetClipBox(target,&clip);
    if(region==NULLREGION)return;
    // Keep absolute drawing coordinates; only allocate/present the portion
    // covered by the target's dirty region. Complex clip holes are still
    // honored by the destination DC during BitBlt.
    RECT dirty=area;
    if(region!=ERROR&&!IntersectRect(&dirty,&area,&clip))return;
    struct Buffer {
        HDC dc{};HBITMAP bitmap{};HGDIOBJ old{};
        ~Buffer(){
            if(old&&old!=HGDI_ERROR)SelectObject(dc,old);
            if(bitmap)DeleteObject(bitmap);
            if(dc)DeleteDC(dc);
        }
    } buffer;
    buffer.dc=CreateCompatibleDC(target);
    buffer.bitmap=buffer.dc?CreateCompatibleBitmap(target,dirty.right-dirty.left,dirty.bottom-dirty.top):nullptr;
    buffer.old=buffer.bitmap?SelectObject(buffer.dc,buffer.bitmap):nullptr;
    const auto memory=buffer.dc;
    const auto old=buffer.old;
    if(old&&old!=HGDI_ERROR){
        SetWindowOrgEx(memory,dirty.left,dirty.top,nullptr);
        draw(memory);
        BitBlt(target,dirty.left,dirty.top,dirty.right-dirty.left,dirty.bottom-dirty.top,memory,dirty.left,dirty.top,SRCCOPY);
    }else{
        const int saved=SaveDC(target);
        draw(target);
        if(saved)RestoreDC(target,saved);
    }
}
// All positions are in parent client coordinates. Native controls keep their
// own paint procedures, while the composited parent presents the whole batch.
class ChildLayout {
    struct Item{HWND window;int x,y,w,h;};
    std::vector<Item> items;
public:
    void add(HWND window,int x,int y,int w,int h,bool combo=false,bool force=false){
        if(!window)return;
        w=std::max(1,w);h=std::max(1,h);
        RECT old{};GetWindowRect(window,&old);
        MapWindowPoints(nullptr,GetParent(window),reinterpret_cast<POINT*>(&old),2);
        if(!force&&old.left==x&&old.top==y&&old.right-old.left==w&&(combo||old.bottom-old.top==h))return;
        items.push_back({window,x,y,w,h});
    }
    void apply(){
        if(items.empty())return;
        constexpr UINT flags=SWP_NOZORDER|SWP_NOACTIVATE;
        HDWP batch=BeginDeferWindowPos(static_cast<int>(items.size()));
        for(const auto& item:items){if(!batch)break;batch=DeferWindowPos(batch,item.window,nullptr,item.x,item.y,item.w,item.h,flags);}
        if(!batch||!EndDeferWindowPos(batch))for(const auto& item:items)
            SetWindowPos(item.window,nullptr,item.x,item.y,item.w,item.h,flags);
        items.clear();
    }
};
struct ThemePalette {
    COLORREF caption,frame,background,field,alternateRow,button,border,text,disabledText;
    COLORREF selection,selectedText,accent,activeTab,hover;
};
const ThemePalette& themePalette();
bool darkTheme();
void setDarkTheme(bool dark);
COLORREF themeColor(int systemColor);
HBRUSH themeBrush(int systemColor);
void themeFill(HDC dc,const RECT& rect,COLORREF color);
void themeFieldFrame(HDC dc,RECT rect,UINT dpi);
void themeTab(HDC dc,RECT rect,UINT dpi,std::wstring_view label,HFONT font,bool active,bool hot,int verticalInset=2);
void themeFrame(HWND window);
void themeControl(HWND control);
void themeTargetLabel(HWND control,bool large=false);
int themeTargetLabelWidth(HWND control);
void themeChildren(HWND parent);
LRESULT themeBackground(HWND window,WPARAM dc);
LRESULT themeControlColor(UINT message,WPARAM dc,LPARAM control);
bool themeCombo(const DRAWITEMSTRUCT& item);
UINT themeMenu(HMENU menu,UINT flags,int x,int y,HWND owner);
int themedMessage(HWND owner,const wchar_t* text,const wchar_t* title,UINT flags);
}
