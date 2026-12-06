#include "win.hpp"
#include "ui_theme.hpp"
#include "localization.hpp"
#include <commctrl.h>
#include <gdiplus.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <oleacc.h>
#include <list>
#include <utility>
#include <array>
#include <cmath>
#include <vector>
#include "rounded_aa.hpp"
#include "check_aa.hpp"

#pragma comment(lib,"gdiplus.lib")

namespace mwm {
namespace {
bool requestedDark{};
ThemePalette light{
    RGB(240,240,240),RGB(183,183,183),RGB(240,240,240),RGB(255,255,255),RGB(248,248,248),
    RGB(255,255,255),RGB(181,181,181),RGB(24,24,24),RGB(112,112,112),
    RGB(173,210,232),RGB(24,24,24),RGB(0,120,212),RGB(255,255,255),RGB(244,244,244)
};
ThemePalette dark{
    RGB(26,34,37),RGB(32,32,32),RGB(32,32,32),RGB(42,42,42),RGB(46,46,46),
    RGB(37,37,37),RGB(83,83,83),RGB(245,245,245),RGB(176,176,176),
    RGB(77,113,140),RGB(255,255,255),RGB(0,120,212),RGB(37,37,37),RGB(35,35,35)
};
constexpr UINT_PTR paintId=405;
constexpr UINT_PTR focusCueId=407;
// Suppress the native dotted focus cue without changing the focused HWND,
// tab order, selection, keyboard accelerators, or default-button behaviour.
// USER32 can request UIS_CLEAR again on keyboard input; keep only the focus
// flag hidden and let all other UI-state flags retain their native semantics.
LRESULT CALLBACK hideFocusCueProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(m==WM_NCDESTROY){RemoveWindowSubclass(h,hideFocusCueProc,id);return DefSubclassProc(h,m,w,l);}
    if(m==WM_CHANGEUISTATE||m==WM_UPDATEUISTATE){
        const UINT action=LOWORD(w), flags=HIWORD(w);
        if(action==UIS_CLEAR&&(flags&UISF_HIDEFOCUS)){
            const UINT remaining=flags&~static_cast<UINT>(UISF_HIDEFOCUS);
            if(!remaining)return 0;
            w=MAKEWPARAM(action,remaining);
        }
        if(action==UIS_INITIALIZE){
            const auto result=DefSubclassProc(h,m,w,l);
            if(!(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS))
                SendMessageW(h,WM_UPDATEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS),0);
            return result;
        }
    }
    return DefSubclassProc(h,m,w,l);
}
void hideFocusCue(HWND h){
    if(!h)return;
    if(SetWindowSubclass(h,hideFocusCueProc,focusCueId,0)&&
       !(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS))
        SendMessageW(h,WM_UPDATEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS),0);
}
constexpr wchar_t themeApplied[]=L"mwm.dark.control";
constexpr wchar_t hoverProperty[]=L"mwm.control.hover";
constexpr wchar_t targetLabelProperty[]=L"mwm.control.targetLabel";
bool highContrast(){
    HIGHCONTRASTW hc{sizeof hc};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON);
}
bool systemContrast=highContrast();
std::wstring caption(HWND h){
    std::wstring result(GetWindowTextLengthW(h)+1,L'\0');
    result.resize(GetWindowTextW(h,result.data(),static_cast<int>(result.size())));
    return result;
}
int scale(HWND h,int value){return MulDiv(value,GetDpiForWindow(h),96);}
void useFont(HWND h,HDC dc){
    auto font=SendMessageW(h,WM_GETFONT,0,0);
    SelectObject(dc,font?reinterpret_cast<HFONT>(font):GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc,TRANSPARENT);
}
void outline(HDC dc,const RECT& rect,COLORREF color){
    SetDCBrushColor(dc,color);
    FrameRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
struct GdiPlusRuntime {
    ULONG_PTR token{};
    GdiPlusRuntime(){Gdiplus::GdiplusStartupInput input;Gdiplus::GdiplusStartup(&token,&input,nullptr);}
    ~GdiPlusRuntime(){if(token)Gdiplus::GdiplusShutdown(token);}
};
bool gdiplusReady(){static const GdiPlusRuntime runtime;return runtime.token!=0;}
Gdiplus::Color gpColor(COLORREF c){return Gdiplus::Color(255,GetRValue(c),GetGValue(c),GetBValue(c));}
// All control surfaces use the same thin, antialiased rounded outline.
// Fill the corners with the parent surface, never use a window region or a
// layered child window: both can interfere with native input and composition.
// Same corner coverage and one-device-pixel outline as miniGestures. The
// straight spans are integer GDI fills; only four tiny corner DIBs are blended.
struct CornerEntry { int radius{},stroke{}; rounded_aa::Mask mask{}; };
const rounded_aa::Mask& cornerMask(int radius,int stroke){
    static std::array<CornerEntry,8> cache{};static size_t next{};
    for(auto& e:cache)if(e.radius==radius&&e.stroke==stroke)return e.mask;
    auto& e=cache[next++%cache.size()];e.radius=radius;e.stroke=stroke;
    rounded_aa::make_mask(e.mask,radius,stroke);return e.mask;
}
void roundedSurface(HDC dc,RECT r,UINT dpi,COLORREF fill,COLORREF border,COLORREF background,int radius=4,bool edged=true){
    const int w=r.right-r.left,h=r.bottom-r.top;
    if(w<=0||h<=0)return;
    const int rad=systemContrast?0:std::min({rounded_aa::max_radius,std::max(0,MulDiv(radius,dpi,96)),std::min(w,h)/2});
    if(!edged)border=fill;
    if(!rad){themeFill(dc,r,fill);if(edged)outline(dc,r,border);return;}
    themeFill(dc,{r.left+rad,r.top,r.right-rad,r.bottom},border);
    themeFill(dc,{r.left,r.top+rad,r.right,r.bottom-rad},border);
    if(edged){
        themeFill(dc,{r.left+rad,r.top+1,r.right-rad,r.bottom-1},fill);
        themeFill(dc,{r.left+1,r.top+rad,r.right-1,r.bottom-rad},fill);
    }
    const auto& mask=cornerMask(rad,edged?1:0);
    // Cache resolved corner pixels as well, keyed by colors and radius.
    struct Pixels {int rad{},corner{},stroke{};COLORREF bg{},border{},fill{};std::array<unsigned,rounded_aa::max_radius*rounded_aa::max_radius> data{};};
    static std::array<Pixels,32> pixels{};static size_t victim{};
    BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=rad;
    bi.bmiHeader.biHeight=-rad;bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;
    for(int corner=0;corner<4;++corner){
        Pixels* entry=nullptr;
        for(auto& e:pixels)if(e.rad==rad&&e.corner==corner&&e.stroke==int(edged)&&e.bg==background&&e.border==border&&e.fill==fill){entry=&e;break;}
        if(!entry){entry=&pixels[victim++%pixels.size()];entry->rad=rad;entry->corner=corner;entry->stroke=edged;entry->bg=background;entry->border=border;entry->fill=fill;
            for(int y=0;y<rad;++y)for(int x=0;x<rad;++x){
                const int sy=(corner&2)?rad-1-y:y,sx=(corner&1)?rad-1-x:x,k=sy*rad+sx;
                entry->data[y*rad+x]=rounded_aa::pixel(background,border,fill,mask.outer[k],mask.inner[k]);
            }
        }
        StretchDIBits(dc,(corner&1)?r.right-rad:r.left,(corner&2)?r.bottom-rad:r.top,rad,rad,0,0,rad,rad,entry->data.data(),&bi,DIB_RGB_COLORS,SRCCOPY);
    }
}
COLORREF mixColor(COLORREF a,COLORREF b,unsigned percent){
    auto mix=[&](unsigned x,unsigned y){return (x*(100-percent)+y*percent+50)/100;};
    return RGB(mix(GetRValue(a),GetRValue(b)),mix(GetGValue(a),GetGValue(b)),mix(GetBValue(a),GetBValue(b)));
}
// Raise each sRGB channel by 15%, saturating at white.
COLORREF buttonFace(COLORREF background){
    const auto lighter=[](unsigned channel){return std::min(255u,(channel*115u+50u)/100u);};
    return RGB(lighter(GetRValue(background)),lighter(GetGValue(background)),lighter(GetBValue(background)));
}
int brightness(COLORREF c){return (299*GetRValue(c)+587*GetGValue(c)+114*GetBValue(c))/1000;}
double luminance(COLORREF c){static const auto table=[](){std::array<double,256> a{};for(unsigned n=0;n<a.size();++n){const double v=n/255.0;a[n]=v<=0.04045?v/12.92:std::pow((v+0.055)/1.055,2.4);}return a;}();return 0.2126*table[GetRValue(c)]+0.7152*table[GetGValue(c)]+0.0722*table[GetBValue(c)];}
COLORREF contrastInk(COLORREF c){const double l=luminance(c)+0.05;return l*l>=0.05*1.05?RGB(0,0,0):RGB(255,255,255);}
COLORREF controlInk(COLORREF bg,COLORREF preferred){const double a=luminance(bg)+0.05,b=luminance(preferred)+0.05;return std::max(a,b)/std::min(a,b)>=4.5?preferred:contrastInk(bg);}
// Keep the checked glyph white, including on pale system accent colors.
// Darken only the checkbox fill when needed for 3:1 non-text contrast.
COLORREF checkedFill(COLORREF color){
    while((1.05/(luminance(color)+0.05))<3.0)color=mixColor(color,RGB(0,0,0),10);
    return color;
}
void paintCheckMark(HDC dc,const RECT& box,COLORREF fill){
    const int size=box.right-box.left;
    if(size<3)return;
    // The inset stays inside the solid portion of the rounded square.
    const int pad=std::max(1,size/8),side=size-2*pad;
    if(side<=0)return;
    struct Glyph {int size{};COLORREF fill{};std::vector<unsigned> pixels;};
    static std::array<Glyph,8> cache{};static size_t next{};
    Glyph* glyph=nullptr;
    for(auto& item:cache)if(item.size==size&&item.fill==fill){glyph=&item;break;}
    if(!glyph){
        glyph=&cache[next++%cache.size()];glyph->size=0;glyph->pixels.resize(static_cast<size_t>(side)*side);
        for(int y=0;y<side;++y)for(int x=0;x<side;++x){
            const int c=check_aa::coverage(x+pad,y+pad,size);
            glyph->pixels[static_cast<size_t>(y)*side+x]=rounded_aa::pixel(fill,RGB(255,255,255),RGB(255,255,255),c,c);
        }
        glyph->fill=fill;glyph->size=size;
    }
    BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=side;
    bi.bmiHeader.biHeight=-side;bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;
    StretchDIBits(dc,box.left+pad,box.top+pad,side,side,0,0,side,side,glyph->pixels.data(),&bi,DIB_RGB_COLORS,SRCCOPY);
}
// Exact light-mode shades; preserve their channel ratios relative to the
// normal face in dark mode. Integer rounding retains the selected light shades.
constexpr unsigned hoverShade=0xF4, pressedShade=0xE4;
COLORREF buttonStateColor(COLORREF normal,unsigned shade){
    const auto channel=[shade](unsigned value){return (value*shade+127u)/255u;};
    return RGB(channel(GetRValue(normal)),channel(GetGValue(normal)),channel(GetBValue(normal)));
}
COLORREF pressedColor(){return buttonStateColor(themePalette().button,pressedShade);}
COLORREF systemAccent(){
    DWORD value{},size=sizeof(value);
    if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\DWM",L"AccentColor",RRF_RT_REG_DWORD,nullptr,&value,&size)==ERROR_SUCCESS)return value&0xffffff;
    return GetSysColor(COLOR_HIGHLIGHT);
}
void updatePalette(){
    const auto accent=systemAccent();
    const auto selection=[&](COLORREF field,bool isDark){
        auto shade=mixColor(mixColor(accent,RGB(255,255,255),50),isDark?RGB(0,0,0):RGB(255,255,255),isDark?40:20);
        const double a=luminance(shade)+0.05,b=luminance(field)+0.05;
        if(std::max(a,b)/std::min(a,b)<1.3)shade=mixColor(shade,contrastInk(field),20);
        return isDark?shade:mixColor(shade,RGB(255,255,255),20);
    };
    auto face=GetSysColor(COLOR_BTNFACE),field=GetSysColor(COLOR_WINDOW),ink=GetSysColor(COLOR_WINDOWTEXT),muted=GetSysColor(COLOR_GRAYTEXT),border=GetSysColor(COLOR_3DSHADOW);
    if(brightness(field)<128){face^=0xffffff;field^=0xffffff;ink^=0xffffff;muted^=0xffffff;border^=0xffffff;}
    if(std::abs(brightness(face)-brightness(muted))<65)muted=mixColor(face,ink,65);
    if(std::abs(brightness(field)-brightness(border))<35)border=mixColor(field,ink,35);
    if(auto theme=OpenThemeData(nullptr,L"Edit")){COLORREF v{};if(SUCCEEDED(GetThemeColor(theme,1,1,3801,&v))&&std::abs(brightness(v)-brightness(field))>=25)border=v;CloseThemeData(theme);}
    light.background=RGB(243,243,243);light.caption=light.background;light.field=field;light.button=RGB(255,255,255);light.hover=buttonStateColor(light.button,hoverShade);light.border=border;light.text=ink;light.disabledText=muted;light.accent=accent;light.selection=selection(field,false);light.selectedText=contrastInk(light.selection);light.activeTab=light.button;
    dark.background=RGB(32,32,32);dark.button=buttonFace(dark.background);dark.hover=buttonStateColor(dark.button,hoverShade);dark.caption=dark.background;dark.accent=accent;dark.selection=selection(dark.field,true);dark.selectedText=contrastInk(dark.selection);dark.activeTab=dark.button;
}
void paintTargetGlyph(HWND h,HDC dc,const RECT& rect,COLORREF ink){
    if(!gdiplusReady()){
        useFont(h,dc);SetTextColor(dc,ink);
        RECT area=rect;
        DrawTextW(dc,L"⊕",-1,&area,DT_SINGLELINE|DT_CENTER|DT_VCENTER);
        return;
    }

    auto color=[](COLORREF value){return Gdiplus::Color(255,GetRValue(value),GetGValue(value),GetBValue(value));};
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float width=static_cast<float>(rect.right-rect.left),height=static_cast<float>(rect.bottom-rect.top);
    const float unit=std::min({static_cast<float>(GetDpiForWindow(h))/96.0f,width/27.0f,height/27.0f});
    if(unit<=0)return;
    const float x=static_cast<float>(rect.left)+(width-1)/2,y=static_cast<float>(rect.top)+(height-1)/2;
    const float ring=6.2f*unit,dot=1.65f*unit,inside=7.6f*unit,outside=10.4f*unit;
    Gdiplus::Pen stroke(color(ink),1.6f*unit);
    stroke.SetStartCap(Gdiplus::LineCapRound);
    stroke.SetEndCap(Gdiplus::LineCapRound);
    Gdiplus::SolidBrush center(color(ink));
    graphics.DrawEllipse(&stroke,x-ring,y-ring,2*ring,2*ring);
    graphics.FillEllipse(&center,x-dot,y-dot,2*dot,2*dot);
    graphics.DrawLine(&stroke,x-outside,y,x-inside,y);
    graphics.DrawLine(&stroke,x+inside,y,x+outside,y);
    graphics.DrawLine(&stroke,x,y-outside,x,y-inside);
    graphics.DrawLine(&stroke,x,y+inside,x,y+outside);
}
void paintTarget(HWND h,HDC dc,const RECT& rect){
    const auto& colors=themePalette();
    const bool hot=GetPropW(h,hoverProperty)!=nullptr;
    const bool focused=GetFocus()==h,pressed=GetCapture()==h;
    const auto surface=themeColor(COLOR_BTNFACE);
    const auto fill=systemContrast?surface:pressed?pressedColor():hot?colors.hover:colors.button;
    const auto border=systemContrast?themeColor(COLOR_BTNTEXT):focused||pressed?colors.accent:colors.border;
    const auto ink=systemContrast?border:darkTheme()?RGB(117,192,249):RGB(0,104,181);
    roundedSurface(dc,rect,GetDpiForWindow(h),fill,border,surface);
    paintTargetGlyph(h,dc,rect,ink);
}
void paintButton(HWND h,HDC dc,RECT rect){
    const auto& colors=themePalette();
    useFont(h,dc);
    const auto style=GetWindowLongPtrW(h,GWL_STYLE);
    const auto type=style&BS_TYPEMASK;
    const auto state=SendMessageW(h,BM_GETSTATE,0,0);
    const bool enabled=IsWindowEnabled(h);
    const auto label=caption(h);
    SetTextColor(dc,enabled?colors.text:colors.disabledText);
    if(type==BS_GROUPBOX){
        themeFill(dc,rect,colors.background);
        SIZE text{};GetTextExtentPoint32W(dc,label.c_str(),static_cast<int>(label.size()),&text);
        RECT frame=rect;frame.top+=text.cy/2;roundedSurface(dc,frame,GetDpiForWindow(h),colors.background,colors.border,colors.background);
        RECT title{rect.left+scale(h,8),rect.top,rect.left+scale(h,16)+text.cx,rect.top+text.cy};
        themeFill(dc,title,colors.background);
        title.left+=scale(h,4);
        DrawTextW(dc,label.c_str(),-1,&title,DT_SINGLELINE|DT_NOPREFIX);
        return;
    }
    const bool checkbox=type==BS_AUTOCHECKBOX||type==BS_CHECKBOX;
    const bool targetLabel=GetPropW(h,targetLabelProperty)!=nullptr;
    const bool pressed=(state&BST_PUSHED)||(targetLabel&&GetCapture()==h);
    const auto fill=checkbox?colors.background:!enabled?colors.button:pressed?pressedColor():GetPropW(h,hoverProperty)?colors.hover:colors.button;
    if(!checkbox)SetTextColor(dc,controlInk(fill,enabled?colors.text:colors.disabledText));
    if(checkbox)themeFill(dc,rect,colors.background);
    else roundedSurface(dc,rect,GetDpiForWindow(h),fill,colors.border,colors.background);
    RECT labelRect=rect;
    if(checkbox){
        const int size=std::min(scale(h,15),std::max(1,int(rect.bottom-rect.top)-2)), margin=scale(h,1),top=rect.top+(rect.bottom-rect.top-size)/2;
        RECT box{margin,top,margin+size,top+size};
        const auto mark=checkedFill(enabled?colors.accent:colors.border);
        roundedSurface(dc,box,GetDpiForWindow(h),state&BST_CHECKED?mark:GetPropW(h,hoverProperty)?colors.hover:colors.field,
                       state&BST_CHECKED?mark:colors.border,colors.background,3);
        if(state&BST_CHECKED)paintCheckMark(dc,box,mark);
        labelRect.left+=size+margin+scale(h,7);
    }else{
        InflateRect(&labelRect,-scale(h,5),0);
    }
    if(targetLabel){
        // Center the icon and the localized caption as one unit. Draw the
        // same antialiased crosshair as the upper capture button, scaled down.
        const int size=std::min(scale(h,GetPropW(h,targetLabelProperty)==reinterpret_cast<HANDLE>(2)?22:18),std::max(1,int(rect.bottom-rect.top)-scale(h,4)));
        const int gap=scale(h,3);
        SIZE text{};GetTextExtentPoint32W(dc,label.c_str(),static_cast<int>(label.size()),&text);
        const int available=std::max(0,int(labelRect.right-labelRect.left));
        const int group=std::min(available,size+gap+static_cast<int>(text.cx));
        const int x=labelRect.left+(available-group)/2,y=rect.top+(rect.bottom-rect.top-size)/2;
        RECT icon{x,y,x+size,y+size};
        const auto ink=!enabled?colors.disabledText:systemContrast?colors.text:darkTheme()?RGB(117,192,249):RGB(0,104,181);
        paintTargetGlyph(h,dc,icon,ink);
        labelRect.left=x+size+gap;
        // The fallback glyph can select a font; restore the text color.
        useFont(h,dc);SetTextColor(dc,controlInk(fill,enabled?colors.text:colors.disabledText));
    }
    DrawTextW(dc,label.c_str(),-1,&labelRect,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|((checkbox||targetLabel)?DT_LEFT:DT_CENTER));
}
void paintCombo(HWND h,HDC dc,RECT rect){
    const auto& colors=themePalette();
    useFont(h,dc);
    const bool enabled=IsWindowEnabled(h);
    const bool dropped=SendMessageW(h,CB_GETDROPPEDSTATE,0,0)!=0;
    const auto fill=!enabled?colors.button:dropped?pressedColor():GetPropW(h,hoverProperty)?colors.hover:colors.button;
    roundedSurface(dc,rect,GetDpiForWindow(h),fill,colors.border,colors.background);
    const auto ink=controlInk(fill,enabled?colors.text:colors.disabledText);
    SetTextColor(dc,ink);
    const int x=rect.right-scale(h,14),y=(rect.top+rect.bottom)/2;
    POINT arrow[]={{x-scale(h,4),y-scale(h,2)},{x,y+scale(h,2)},{x+scale(h,4),y-scale(h,2)}};
    HPEN pen=CreatePen(PS_SOLID,std::max(1,scale(h,1)),ink);
    if(pen){auto old=SelectObject(dc,pen);Polyline(dc,arrow,3);SelectObject(dc,old);DeleteObject(pen);}
    RECT label=rect;label.left+=scale(h,8);label.right-=scale(h,28);
    const auto selected=SendMessageW(h,CB_GETCURSEL,0,0);
    const auto size=selected==CB_ERR?CB_ERR:SendMessageW(h,CB_GETLBTEXTLEN,selected,0);
    if(size>=0){
        std::wstring value(static_cast<size_t>(size)+1,L'\0');
        SendMessageW(h,CB_GETLBTEXT,selected,reinterpret_cast<LPARAM>(value.data()));
        DrawTextW(dc,value.c_str(),-1,&label,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
}
void paintStatus(HWND h,HDC dc,RECT rect){
    themeFill(dc,rect,themeColor(COLOR_BTNFACE));
    RECT line{rect.left,rect.top,rect.right,rect.top+1};
    themeFill(dc,line,themePalette().border);
    useFont(h,dc);SetTextColor(dc,themeColor(COLOR_BTNTEXT));
    for(int i=0;i<SendMessageW(h,SB_GETPARTS,0,0);++i){
        RECT part{};
        if(!SendMessageW(h,SB_GETRECT,i,reinterpret_cast<LPARAM>(&part)))continue;
        std::wstring value(LOWORD(SendMessageW(h,SB_GETTEXTLENGTHW,i,0))+1,L'\0');
        SendMessageW(h,SB_GETTEXTW,i,reinterpret_cast<LPARAM>(value.data()));
        const bool right=value.starts_with(L"\t\t");
        DrawTextW(dc,value.c_str()+(right?2:0),-1,&part,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS|(right?DT_RIGHT:DT_LEFT));
    }
    if(!IsZoomed(GetParent(h))){
        const int padding=scale(h,3);
        HPEN pen=CreatePen(PS_SOLID,1,themeColor(COLOR_GRAYTEXT));auto old=SelectObject(dc,pen);
        for(int i=scale(h,4);i<=scale(h,12);i+=std::max(1,scale(h,4))){
            MoveToEx(dc,rect.right-padding-i,rect.bottom-padding,nullptr);LineTo(dc,rect.right-padding,rect.bottom-padding-i);
        }
        SelectObject(dc,old);DeleteObject(pen);
    }
}
void centerEditClient(HWND h,RECT& client){
    HDC dc=GetDC(h);
    if(!dc)return;
    const auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(h,WM_GETFONT,0,0)));
    TEXTMETRICW metrics{};
    const bool measured=GetTextMetricsW(dc,&metrics)!=FALSE;
    if(old)SelectObject(dc,old);
    ReleaseDC(h,dc);
    const LONG height=client.bottom-client.top;
    if(measured&&height>metrics.tmHeight){
        client.top+=(height-metrics.tmHeight)/2;
        client.bottom=client.top+metrics.tmHeight;
    }
}
void paintRoundedFieldFrame(HWND h,HDC dc,bool preserveScrollbars){
    if(!dc)return;
    RECT outer{},client{};GetWindowRect(h,&outer);GetClientRect(h,&client);
    MapWindowPoints(h,nullptr,reinterpret_cast<POINT*>(&client),2);
    OffsetRect(&client,-outer.left,-outer.top);OffsetRect(&outer,-outer.left,-outer.top);
    const auto& colors=themePalette();
    const int saved=SaveDC(dc);if(!saved)return;
    ExcludeClipRect(dc,client.left,client.top,client.right,client.bottom);
    if(preserveScrollbars){
        const auto style=GetWindowLongPtrW(h,GWL_STYLE);
        RECT location{};GetWindowRect(h,&location);
        for(const auto item:{std::pair{WS_VSCROLL,OBJID_VSCROLL},std::pair{WS_HSCROLL,OBJID_HSCROLL}}){
            if(!(style&item.first))continue;
            SCROLLBARINFO info{sizeof info};
            if(GetScrollBarInfo(h,item.second,&info)&&
               !(info.rgstate[0]&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_OFFSCREEN))){
                auto r=info.rcScrollBar;OffsetRect(&r,-location.left,-location.top);
                ExcludeClipRect(dc,r.left,r.top,r.right,r.bottom);
            }
        }
    }
    wchar_t parentClass[32]{};GetClassNameW(GetParent(h),parentClass,32);
    const auto background=!wcscmp(parentClass,WC_LISTVIEWW)?colors.field:colors.background;
    bufferedDraw(dc,outer,[&](HDC paint){
        roundedSurface(paint,outer,GetDpiForWindow(h),colors.field,
                       colors.border,background,5);
    });
    RestoreDC(dc,saved);
}
void paintEditPadding(HWND h,HDC dc,const RECT& outer){
    RECT client{};GetClientRect(h,&client);
    MapWindowPoints(h,nullptr,reinterpret_cast<POINT*>(&client),2);
    RECT location{};GetWindowRect(h,&location);
    OffsetRect(&client,-location.left,-location.top);
    const auto color=themeColor(COLOR_WINDOW);
    themeFill(dc,{client.left,outer.top,client.right,client.top},color);
    themeFill(dc,{client.left,client.bottom,client.right,outer.bottom},color);
}
constexpr UINT_PTR comboPopupId=406;
constexpr wchar_t comboPopupStyle[]=L"mwm.combo.original.style";
constexpr wchar_t comboPopupEdges[]=L"mwm.combo.original.edges";
constexpr wchar_t comboPopupMode[]=L"mwm.combo.theme";
void recolorComboBorder(HWND h,HDC dc){
    if(!dc||systemContrast||!(GetWindowLongPtrW(h,GWL_STYLE)&WS_BORDER))return;
    RECT r{};if(!GetWindowRect(h,&r))return;OffsetRect(&r,-r.left,-r.top);
    if(r.right>=2&&r.bottom>=2)outline(dc,r,RGB(0xAB,0xAD,0xB3));
}
LRESULT CALLBACK comboPopupProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(m==WM_NCDESTROY){RemovePropW(h,comboPopupStyle);RemovePropW(h,comboPopupEdges);RemovePropW(h,comboPopupMode);RemoveWindowSubclass(h,comboPopupProc,id);return DefSubclassProc(h,m,w,l);}
    if(!systemContrast&&w&&m==WM_ERASEBKGND){RECT r{};GetClientRect(h,&r);themeFill(reinterpret_cast<HDC>(w),r,themeColor(COLOR_WINDOW));return 1;}
    if(!systemContrast&&w&&m==WM_CTLCOLORLISTBOX){SetTextColor(reinterpret_cast<HDC>(w),themeColor(COLOR_WINDOWTEXT));SetBkColor(reinterpret_cast<HDC>(w),themeColor(COLOR_WINDOW));return reinterpret_cast<LRESULT>(themeBrush(COLOR_WINDOW));}
    auto result=DefSubclassProc(h,m,w,l);
    if(!systemContrast&&IsWindow(h)){
        if(m==WM_NCPAINT||(m==WM_NCACTIVATE&&l!=-1)){if(auto dc=GetWindowDC(h)){recolorComboBorder(h,dc);ReleaseDC(h,dc);}}
        else if(m==WM_PRINT&&w&&(l&PRF_NONCLIENT))recolorComboBorder(h,reinterpret_cast<HDC>(w));
    }
    return result;
}
void installComboPopup(HWND combo){
    COMBOBOXINFO info{sizeof info};if(!GetComboBoxInfo(combo,&info)||!info.hwndList)return;
    auto h=info.hwndList;if(IsWindowVisible(h))return;
    hideFocusCue(h);
    SetWindowSubclass(h,comboPopupProc,comboPopupId,0);
    const auto style=GetWindowLongPtrW(h,GWL_STYLE),ex=GetWindowLongPtrW(h,GWL_EXSTYLE);
    constexpr LONG_PTR edges=WS_EX_CLIENTEDGE|WS_EX_STATICEDGE;
    if(!GetPropW(h,comboPopupStyle))SetPropW(h,comboPopupStyle,reinterpret_cast<HANDLE>((style&WS_BORDER)+1));
    if(!GetPropW(h,comboPopupEdges))SetPropW(h,comboPopupEdges,reinterpret_cast<HANDLE>((ex&edges)+1));
    const LONG_PTR originalStyle=reinterpret_cast<LONG_PTR>(GetPropW(h,comboPopupStyle))-1;
    const LONG_PTR originalEdges=reinterpret_cast<LONG_PTR>(GetPropW(h,comboPopupEdges))-1;
    const auto mode=reinterpret_cast<HANDLE>(static_cast<INT_PTR>(systemContrast?3:darkTheme()?2:1));
    if(GetPropW(h,comboPopupMode)!=mode){SetWindowTheme(h,systemContrast?nullptr:darkTheme()?L"DarkMode_Explorer":L"Explorer",nullptr);SetPropW(h,comboPopupMode,mode);}
    const auto next=(style&~static_cast<LONG_PTR>(WS_BORDER))|(systemContrast?(originalStyle&WS_BORDER):WS_BORDER);
    const auto nextEx=(ex&~edges)|(systemContrast?(originalEdges&edges):0);
    if(next!=style||nextEx!=ex){SetWindowLongPtrW(h,GWL_STYLE,next);SetWindowLongPtrW(h,GWL_EXSTYLE,nextEx);SetWindowPos(h,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);}
    const COLORREF color=systemContrast?DWMWA_COLOR_DEFAULT:RGB(0xAB,0xAD,0xB3);DwmSetWindowAttribute(h,DWMWA_BORDER_COLOR,&color,sizeof color);
}
LRESULT CALLBACK paintControl(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR kind){
    if(message==WM_NCDESTROY){
        RemovePropW(h,hoverProperty);
        RemovePropW(h,targetLabelProperty);
        RemoveWindowSubclass(h,paintControl,id);
    }
    if(kind==4||kind==5||kind==6){
        const auto style=GetWindowLongPtrW(h,GWL_STYLE);
        const bool singleLine=kind==4&&!(style&ES_MULTILINE);
        const auto previousFont=singleLine&&message==WM_SETFONT?SendMessageW(h,WM_GETFONT,0,0):0;
        if(kind==4&&darkTheme()&&singleLine&&(message==WM_PAINT||message==WM_PRINTCLIENT)){
            std::wstring text;
            if(!IsWindowEnabled(h))text=caption(h);
            else if(GetWindowTextLengthW(h)==0){
                wchar_t cue[160]{};
                if(SendMessageW(h,EM_GETCUEBANNER,reinterpret_cast<WPARAM>(cue),160))text=cue;
            }
            if(!text.empty()){
                PAINTSTRUCT ps{};
                const bool normalPaint=message==WM_PAINT&&!w;
                HDC dc=normalPaint?BeginPaint(h,&ps):reinterpret_cast<HDC>(w);
                RECT area{};GetClientRect(h,&area);
                bufferedDraw(dc,area,[&](HDC paint){
                    const auto& colors=themePalette();
                    themeFill(paint,area,colors.field);
                    useFont(h,paint);SetTextColor(paint,colors.disabledText);
                    RECT label=area;label.left+=scale(h,3);
                    DrawTextW(paint,text.c_str(),-1,&label,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
                });
                if(normalPaint)EndPaint(h,&ps);
                return 0;
            }
        }
        const bool roundedEdit=singleLine&&!systemContrast&&!(style&(WS_HSCROLL|WS_VSCROLL));
        // The report list's rounded frame lives on its parent. Leave the
        // native list's nonclient geometry intact for its scroll calculations.
        const bool roundedScrollable=!systemContrast&&(kind==6||(kind==4&&!singleLine));
        if(roundedScrollable&&message==WM_NCCALCSIZE&&l){
            // A one-pixel WS_BORDER lets the rectangular native client cover
            // our five-DIP corner pixels. Reserve the entire rounded band
            // before native nonclient calculation, including for scrollbars.
            auto& area=w?reinterpret_cast<NCCALCSIZE_PARAMS*>(l)->rgrc[0]:*reinterpret_cast<RECT*>(l);
            const LONG pad=std::min<LONG>(std::max(1,scale(h,5)),
                std::max<LONG>(0,(std::min(area.right-area.left,area.bottom-area.top)-1)/2));
            InflateRect(&area,-pad,-pad);
            DefSubclassProc(h,message,w,l);
            return w?WVR_REDRAW:0;
        }
        if(roundedEdit&&message==WM_NCPAINT){
            if(HDC dc=GetWindowDC(h)){paintRoundedFieldFrame(h,dc,false);ReleaseDC(h,dc);return 0;}
        }
        const auto result=DefSubclassProc(h,message,w,l);
        if(singleLine&&message==WM_NCCALCSIZE){
            auto& client=w?reinterpret_cast<NCCALCSIZE_PARAMS*>(l)->rgrc[0]:*reinterpret_cast<RECT*>(l);
            if(roundedEdit){
                const LONG inset=std::min<LONG>(scale(h,2),std::max<LONG>(0,(client.right-client.left-1)/2));
                client.left+=inset;client.right-=inset;
            }
            if(singleLine)centerEditClient(h,client);
            return 0;
        }
        if((roundedEdit||roundedScrollable)&&message==WM_PRINT&&(l&PRF_NONCLIENT))
            paintRoundedFieldFrame(h,reinterpret_cast<HDC>(w),roundedScrollable);
        if(roundedScrollable&&message==WM_NCPAINT){
            if(HDC dc=GetWindowDC(h)){paintRoundedFieldFrame(h,dc,true);ReleaseDC(h,dc);return result;}
        }
        if(roundedScrollable&&message==WM_DPICHANGED_AFTERPARENT){
            SetWindowPos(h,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
        if(singleLine&&message==WM_SETFONT&&static_cast<WPARAM>(previousFont)!=w){
            SetWindowPos(h,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
        const auto& colors=themePalette();
        const bool edge=(GetWindowLongPtrW(h,GWL_EXSTYLE)&WS_EX_CLIENTEDGE)!=0;
        const bool listBorder=kind==5&&(style&WS_BORDER)!=0;
        if(message==WM_NCPAINT&&(singleLine||(!systemContrast&&(edge||listBorder)))){
            RECT rect{};GetWindowRect(h,&rect);OffsetRect(&rect,-rect.left,-rect.top);
            if(HDC dc=GetWindowDC(h)){
                RECT padding=rect;
                if(edge)InflateRect(&padding,-GetSystemMetricsForDpi(SM_CXEDGE,GetDpiForWindow(h)),
                                            -GetSystemMetricsForDpi(SM_CYEDGE,GetDpiForWindow(h)));
                if(singleLine)paintEditPadding(h,dc,padding);
                if(!systemContrast&&edge){
                    outline(dc,rect,colors.background);InflateRect(&rect,-1,-1);
                    outline(dc,rect,GetFocus()==h?colors.accent:colors.border);
                }
                if(!systemContrast&&listBorder)outline(dc,rect,GetFocus()==h?colors.accent:colors.border);
                ReleaseDC(h,dc);
            }
        }
        if(kind!=5&&(message==WM_SETFOCUS||message==WM_KILLFOCUS||(singleLine&&message==WM_ENABLE)))
            RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME);
        return result;
    }
    const bool target=kind==1&&(GetWindowLongPtrW(h,GWL_STYLE)&BS_ICON)!=0;
    const bool customPaint=!systemContrast||target||(kind==1&&GetPropW(h,targetLabelProperty)!=nullptr);
    if(customPaint&&message==WM_ERASEBKGND)return 1;
    if(customPaint&&message==WM_MOUSEMOVE){
        if(!GetPropW(h,hoverProperty)){
            SetPropW(h,hoverProperty,reinterpret_cast<HANDLE>(1));
            TRACKMOUSEEVENT tracking{sizeof tracking,TME_LEAVE,h,0};
            TrackMouseEvent(&tracking);
            InvalidateRect(h,nullptr,FALSE);
        }
        // Native buttons can start their own themed paint during mouse movement.
        // The custom hover state needs one repaint on entry and one on exit.
        if(kind==1&&GetCapture()!=h)return 0;
    }
    if(customPaint&&message==WM_MOUSELEAVE){
        RemovePropW(h,hoverProperty);
        InvalidateRect(h,nullptr,FALSE);
        if(kind==1&&GetCapture()!=h)return 0;
    }
    if(customPaint&&(message==WM_PAINT||message==WM_PRINTCLIENT)){
        PAINTSTRUCT ps{};const bool normalPaint=message==WM_PAINT&&!w;
        HDC dc=normalPaint?BeginPaint(h,&ps):reinterpret_cast<HDC>(w);
        RECT rect{};GetClientRect(h,&rect);
        bufferedDraw(dc,rect,[&](HDC paint){
            if(target)paintTarget(h,paint,rect);
            else if(kind==1)paintButton(h,paint,rect);
            else if(kind==2)paintCombo(h,paint,rect);
            else paintStatus(h,paint,rect);
        });
        if(normalPaint)EndPaint(h,&ps);
        return 0;
    }
    if(kind==2&&(message==WM_LBUTTONDOWN||message==WM_KEYDOWN||message==WM_SYSKEYDOWN||(message==CB_SHOWDROPDOWN&&w)))installComboPopup(h);
    auto result=DefSubclassProc(h,message,w,l);
    if(customPaint&&message==WM_SHOWWINDOW&&!w)RemovePropW(h,hoverProperty);
    if(customPaint&&(message==WM_ENABLE||message==WM_SETFOCUS||message==WM_KILLFOCUS||
       message==WM_LBUTTONUP||message==WM_LBUTTONDOWN||message==WM_KEYDOWN||message==WM_KEYUP||
       message==BM_SETCHECK||message==BM_SETSTATE||message==CB_SETCURSEL||
       message==CB_SHOWDROPDOWN||message==SB_SETTEXTW||message==WM_SETTEXT||message==WM_SIZE||message==WM_SETFONT||message==WM_SYSKEYDOWN||message==WM_SYSKEYUP||message==WM_MOUSEWHEEL||message==WM_CAPTURECHANGED))InvalidateRect(h,nullptr,FALSE);
    if(customPaint&&kind==2&&(message==WM_SETFOCUS||message==WM_KILLFOCUS))UpdateWindow(h);
    return result;
}

struct MenuItem {std::wstring text; bool separator{};};
using MenuItems=std::list<MenuItem>;
void prepareMenu(HMENU menu,MenuItems& items){
    MENUINFO menuInfo{sizeof menuInfo};menuInfo.fMask=MIM_BACKGROUND;menuInfo.hbrBack=themeBrush(COLOR_BTNFACE);
    SetMenuInfo(menu,&menuInfo);
    for(int i=0;i<GetMenuItemCount(menu);++i){
        MENUITEMINFOW info{sizeof info};info.fMask=MIIM_FTYPE|MIIM_SUBMENU|MIIM_STRING;
        if(!GetMenuItemInfoW(menu,i,TRUE,&info))continue;
        std::wstring text(info.cch+1,L'\0');info.dwTypeData=text.data();info.cch=static_cast<UINT>(text.size());
        GetMenuItemInfoW(menu,i,TRUE,&info);text.resize(info.cch);
        items.push_back({std::move(text),(info.fType&MFT_SEPARATOR)!=0});
        info.fMask=MIIM_FTYPE|MIIM_DATA;info.fType|=MFT_OWNERDRAW;info.dwItemData=reinterpret_cast<ULONG_PTR>(&items.back());
        SetMenuItemInfoW(menu,i,TRUE,&info);
        if(info.hSubMenu)prepareMenu(info.hSubMenu,items);
    }
}
LRESULT CALLBACK menuOwner(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
    if(message==WM_MEASUREITEM){
        auto& m=*reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if(m.CtlType==ODT_MENU&&m.itemData){
            const auto& item=*reinterpret_cast<const MenuItem*>(m.itemData);
            HDC dc=GetDC(h);auto font=uiFont(GetDpiForWindow(h));auto old=SelectObject(dc,font);
            SIZE size{};GetTextExtentPoint32W(dc,item.text.c_str(),static_cast<int>(item.text.size()),&size);
            SelectObject(dc,old);DeleteObject(font);ReleaseDC(h,dc);
            m.itemWidth=size.cx+scale(h,38);m.itemHeight=scale(h,item.separator?8:25);return TRUE;
        }
    }
    if(message==WM_DRAWITEM){
        const auto& d=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if(d.CtlType==ODT_MENU&&d.itemData){
            const auto& item=*reinterpret_cast<const MenuItem*>(d.itemData);
            const auto& colors=themePalette();
            const bool selected=(d.itemState&ODS_SELECTED)!=0;
            bufferedDraw(d.hDC,d.rcItem,[&](HDC paint){
                RECT rect=d.rcItem;themeFill(paint,rect,selected?colors.selection:colors.background);
                if(item.separator){rect.top=(rect.top+rect.bottom)/2;rect.bottom=rect.top+1;themeFill(paint,rect,colors.border);return;}
                auto font=uiFont(GetDpiForWindow(h));auto old=SelectObject(paint,font);
                SetBkMode(paint,TRANSPARENT);
                SetTextColor(paint,(d.itemState&(ODS_DISABLED|ODS_GRAYED))?colors.disabledText:selected?colors.selectedText:colors.text);
                rect.left+=scale(h,15);rect.right-=scale(h,16);
                auto tab=item.text.find(L'\t');
                DrawTextW(paint,item.text.c_str(),static_cast<int>(tab==std::wstring::npos?item.text.size():tab),&rect,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
                if(tab!=std::wstring::npos)DrawTextW(paint,item.text.c_str()+tab+1,-1,&rect,DT_SINGLELINE|DT_VCENTER|DT_RIGHT);
                if(d.itemState&ODS_CHECKED){rect.left=d.rcItem.left+scale(h,2);DrawTextW(paint,L"✓",-1,&rect,DT_SINGLELINE|DT_VCENTER);}
                SelectObject(paint,old);DeleteObject(font);return;
            });
            return TRUE;
        }
    }
    return DefSubclassProc(h,message,w,l);
}
LRESULT CALLBACK messageTheme(HWND h,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR){
    if(message==WM_NCDESTROY)RemoveWindowSubclass(h,messageTheme,id);
    if(message==WM_ERASEBKGND)return themeBackground(h,w);
    if(message==WM_CTLCOLORSTATIC||message==WM_CTLCOLORBTN||message==WM_CTLCOLORDLG)return themeControlColor(message,w,l);
    return DefSubclassProc(h,message,w,l);
}

thread_local HHOOK messageHook{};
LRESULT CALLBACK messageActivate(int code,WPARAM w,LPARAM l){
    if(code==HCBT_ACTIVATE){
        HWND h=reinterpret_cast<HWND>(w);
        wchar_t cls[20]{};GetClassNameW(h,cls,20);
        if(wcscmp(cls,L"#32770")==0){
            if(portuguese())for(const auto& item:{std::pair{IDOK,L"OK"},std::pair{IDCANCEL,L"Cancel"},std::pair{IDYES,L"Yes"},std::pair{IDNO,L"No"}}){
                if(auto control=GetDlgItem(h,item.first))SetWindowTextW(control,tr(item.second));
            }
            SetWindowLongPtrW(h,GWL_EXSTYLE,GetWindowLongPtrW(h,GWL_EXSTYLE)|WS_EX_COMPOSITED);
            themeFrame(h);themeChildren(h);SetWindowSubclass(h,messageTheme,paintId,0);
        }
    }
    return CallNextHookEx(messageHook,code,w,l);
}
}

bool darkTheme(){return requestedDark;}
const ThemePalette& themePalette(){return darkTheme()?dark:light;}
void setDarkTheme(bool enable){
    systemContrast=highContrast();
    requestedDark=enable&&!systemContrast;
    updatePalette();
}
COLORREF themeColor(int color){
    if(systemContrast)return GetSysColor(color);
    const auto& colors=themePalette();
    switch(color){
        case COLOR_WINDOW:return colors.field;
        case COLOR_WINDOWTEXT:case COLOR_BTNTEXT:return colors.text;
        case COLOR_HIGHLIGHTTEXT:return colors.selectedText;
        case COLOR_GRAYTEXT:return colors.disabledText;
        case COLOR_HIGHLIGHT:return colors.selection;
        case COLOR_3DSHADOW:return colors.border;
        case COLOR_3DLIGHT:return colors.hover;
        default:return colors.background;
    }
}
HBRUSH themeBrush(int color){
    if(systemContrast)return GetSysColorBrush(color);
    struct BrushCache { COLORREF color=CLR_INVALID; HBRUSH brush{}; ~BrushCache(){if(brush)DeleteObject(brush);} };
    static BrushCache pane,field;
    auto& cache=color==COLOR_WINDOW?field:pane;
    const auto value=themeColor(color==COLOR_WINDOW?COLOR_WINDOW:COLOR_BTNFACE);
    if(!cache.brush||cache.color!=value){if(auto brush=CreateSolidBrush(value)){if(cache.brush)DeleteObject(cache.brush);cache.brush=brush;cache.color=value;}}
    return cache.brush?cache.brush:GetSysColorBrush(color);

}
void themeFill(HDC dc,const RECT& rect,COLORREF color){
    SetDCBrushColor(dc,color);FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void themeFieldFrame(HDC dc,RECT rect,UINT dpi){
    const auto& colors=themePalette();
    roundedSurface(dc,rect,dpi,colors.field,colors.border,colors.background,5);
}
void themeTab(HDC dc,RECT rect,UINT dpi,std::wstring_view label,HFONT font,bool active,bool hot,int verticalInset){
    bufferedDraw(dc,rect,[&](HDC paint){
    const auto px=[dpi](int value){return MulDiv(value,dpi,96);};
    const auto& colors=themePalette();
    const int saved=SaveDC(paint);
    themeFill(paint,rect,themeColor(COLOR_BTNFACE));
    rect.top+=px(verticalInset);rect.bottom-=px(verticalInset);rect.right-=px(2);
    if(active||hot){const auto fill=systemContrast?themeColor(COLOR_HIGHLIGHT):(active?colors.activeTab:colors.hover);roundedSurface(paint,rect,dpi,fill,fill,themeColor(COLOR_BTNFACE),4,false);}
    if(font)SelectObject(paint,font);
    SetBkMode(paint,TRANSPARENT);
    SetTextColor(paint,themeColor(systemContrast&&(active||hot)?COLOR_HIGHLIGHTTEXT:COLOR_BTNTEXT));
    RECT text=rect;text.left+=px(8);text.right-=px(6);text.bottom-=px(2);
    DrawTextW(paint,label.data(),static_cast<int>(label.size()),&text,DT_SINGLELINE|DT_VCENTER|DT_LEFT|DT_NOPREFIX|DT_END_ELLIPSIS);
    if(active)themeFill(paint,{rect.left,rect.bottom-px(2),rect.right,rect.bottom},
                       systemContrast?themeColor(COLOR_HIGHLIGHTTEXT):colors.accent);
    if(saved)RestoreDC(paint,saved);
    });
}
void themeFrame(HWND window){
    if(!window)return;
    hideFocusCue(window);
    const BOOL immersiveDark=darkTheme();
    if(FAILED(DwmSetWindowAttribute(window,20,&immersiveDark,sizeof immersiveDark)))
        DwmSetWindowAttribute(window,19,&immersiveDark,sizeof immersiveDark);
    const auto& colors=themePalette();
    const COLORREF caption=systemContrast?DWMWA_COLOR_DEFAULT:colors.caption;
    const COLORREF frame=systemContrast?DWMWA_COLOR_DEFAULT:colors.frame;
    const COLORREF text=immersiveDark?colors.text:DWMWA_COLOR_DEFAULT;
    DwmSetWindowAttribute(window,DWMWA_CAPTION_COLOR,&caption,sizeof caption);
    DwmSetWindowAttribute(window,DWMWA_BORDER_COLOR,&frame,sizeof frame);
    DwmSetWindowAttribute(window,DWMWA_TEXT_COLOR,&text,sizeof text);
}
void themeControl(HWND control){
    if(!control)return;
    hideFocusCue(control);
    const auto mode=reinterpret_cast<HANDLE>(static_cast<INT_PTR>(systemContrast?3:darkTheme()?2:1));
    if(GetPropW(control,themeApplied)==mode)return;
    SetPropW(control,themeApplied,mode);
    wchar_t kind[64]{};GetClassNameW(control,kind,64);
    if(!wcscmp(kind,L"Button")&&(GetWindowLongPtrW(control,GWL_STYLE)&BS_TYPEMASK)!=BS_OWNERDRAW)
        SetWindowSubclass(control,paintControl,paintId,1);
    else if(!wcscmp(kind,L"ComboBox")&&(GetWindowLongPtrW(control,GWL_STYLE)&CBS_DROPDOWNLIST)==CBS_DROPDOWNLIST)
        SetWindowSubclass(control,paintControl,paintId,2);
    else if(!wcscmp(kind,STATUSCLASSNAMEW))SetWindowSubclass(control,paintControl,paintId,3);
    else if(!wcscmp(kind,L"Edit")){
        SetWindowSubclass(control,paintControl,paintId,4);
        SetWindowPos(control,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    else if(!wcscmp(kind,WC_LISTVIEWW)){
        SetWindowSubclass(control,paintControl,paintId,5);
        // The parent paints the rounded frame outside the native list HWND.
        // Keep a native square border only for high-contrast mode.
        const auto old=GetWindowLongPtrW(control,GWL_STYLE);
        const auto next=systemContrast?(old|WS_BORDER):(old&~static_cast<LONG_PTR>(WS_BORDER));
        if(next!=old)SetWindowLongPtrW(control,GWL_STYLE,next);
        SetWindowPos(control,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    else if(!wcscmp(kind,L"ListBox")){
        SetWindowSubclass(control,paintControl,paintId,6);
        SetWindowPos(control,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    const auto style=GetWindowLongPtrW(control,GWL_STYLE);
    if(!wcscmp(kind,L"Button")||!wcscmp(kind,STATUSCLASSNAMEW)||
       (!wcscmp(kind,L"ComboBox")&&(style&CBS_DROPDOWNLIST)==CBS_DROPDOWNLIST)){
        SetWindowTheme(control,systemContrast?nullptr:L"",systemContrast?nullptr:L"");
    }
    if(!wcscmp(kind,L"ComboBox"))installComboPopup(control);
    else if(!wcscmp(kind,L"Edit")||!wcscmp(kind,WC_LISTVIEWW))SetWindowTheme(control,darkTheme()?L"DarkMode_Explorer":nullptr,nullptr);
    InvalidateRect(control,nullptr,TRUE);
}
void themeTargetLabel(HWND control,bool large){
    if(!control)return;
    SetPropW(control,targetLabelProperty,reinterpret_cast<HANDLE>(static_cast<INT_PTR>(large?2:1)));
    InvalidateRect(control,nullptr,FALSE);
}
int themeTargetLabelWidth(HWND control){
    if(!control)return 0;
    std::wstring label(GetWindowTextLengthW(control)+1,L'\0');
    label.resize(GetWindowTextW(control,label.data(),static_cast<int>(label.size())));
    HDC dc=GetDC(control);if(!dc)return scale(control,140);
    const int saved=SaveDC(dc);useFont(control,dc);SIZE extent{};
    GetTextExtentPoint32W(dc,label.c_str(),static_cast<int>(label.size()),&extent);
    if(saved)RestoreDC(dc,saved);ReleaseDC(control,dc);
    const int icon=GetPropW(control,targetLabelProperty)==reinterpret_cast<HANDLE>(2)?22:18;
    return static_cast<int>(extent.cx)+scale(control,icon)+scale(control,3)+2*scale(control,6);
}
void themeChildren(HWND parent){
    EnumChildWindows(parent,[](HWND child,LPARAM)->BOOL{themeControl(child);return TRUE;},0);
    RedrawWindow(parent,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
}
LRESULT themeBackground(HWND window,WPARAM dc){
    RECT area{};GetClientRect(window,&area);FillRect(reinterpret_cast<HDC>(dc),&area,themeBrush(COLOR_BTNFACE));return 1;
}
LRESULT themeControlColor(UINT message,WPARAM handle,LPARAM window){
    const auto dc=reinterpret_cast<HDC>(handle);
    const auto child=reinterpret_cast<HWND>(window);
    wchar_t cls[20]{};if(child)GetClassNameW(child,cls,20);
    const bool enabled=!child||IsWindowEnabled(child);
    const int bg=(message==WM_CTLCOLOREDIT||message==WM_CTLCOLORLISTBOX||!wcscmp(cls,L"Edit"))?COLOR_WINDOW:COLOR_BTNFACE;
    SetTextColor(dc,themeColor(enabled?COLOR_WINDOWTEXT:COLOR_GRAYTEXT));
    SetBkColor(dc,themeColor(bg));
    if(bg==COLOR_BTNFACE)SetBkMode(dc,TRANSPARENT);
    return reinterpret_cast<LRESULT>(themeBrush(bg));
}
bool themeCombo(const DRAWITEMSTRUCT& d){
    if(d.CtlType!=ODT_COMBOBOX&&d.CtlType!=ODT_LISTBOX)return false;
    const bool list=d.CtlType==ODT_LISTBOX;
    if(!list&&!systemContrast&&(d.itemState&ODS_COMBOBOXEDIT)){RECT r{};GetClientRect(d.hwndItem,&r);bufferedDraw(d.hDC,r,[&](HDC paint){paintCombo(d.hwndItem,paint,r);});return true;}
    if(!list&&!systemContrast&&d.itemAction==ODA_FOCUS)return true;
    bufferedDraw(d.hDC,d.rcItem,[&](HDC paint){
        const bool selected=(d.itemState&ODS_SELECTED)!=0,disabled=(d.itemState&ODS_DISABLED)!=0;
        themeFill(paint,d.rcItem,themeColor(COLOR_WINDOW));
        if(selected){RECT q=d.rcItem;InflateRect(&q,-scale(d.hwndItem,1),-scale(d.hwndItem,1));const auto c=themeColor(COLOR_HIGHLIGHT);roundedSurface(paint,q,GetDpiForWindow(d.hwndItem),c,c,themeColor(COLOR_WINDOW),4,false);}
        if(d.itemID==UINT(-1))return;
        const auto n=SendMessageW(d.hwndItem,list?LB_GETTEXTLEN:CB_GETLBTEXTLEN,d.itemID,0);if(n==CB_ERR)return;
        std::wstring value(static_cast<size_t>(n)+1,L'\0');
        SendMessageW(d.hwndItem,list?LB_GETTEXT:CB_GETLBTEXT,d.itemID,reinterpret_cast<LPARAM>(value.data()));
        useFont(d.hwndItem,paint);SetTextColor(paint,themeColor(selected?COLOR_HIGHLIGHTTEXT:disabled?COLOR_GRAYTEXT:COLOR_WINDOWTEXT));
        RECT row=d.rcItem;row.left+=scale(d.hwndItem,7);row.right-=scale(d.hwndItem,6);
        DrawTextW(paint,value.c_str(),-1,&row,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        return;
    });
    return true;
}
UINT themeMenu(HMENU menu,UINT flags,int x,int y,HWND owner){
    MenuItems items;
    if(!systemContrast){
        prepareMenu(menu,items);
        SetWindowSubclass(owner,menuOwner,paintId,0);
    }
    const auto result=TrackPopupMenu(menu,flags&~TPM_NONOTIFY,x,y,0,owner,nullptr);
    if(!items.empty())RemoveWindowSubclass(owner,menuOwner,paintId);
    return result;
}
int themedMessage(HWND owner,const wchar_t* text,const wchar_t* title,UINT flags){
    const bool hooked=!messageHook;
    if(hooked)messageHook=SetWindowsHookExW(WH_CBT,messageActivate,nullptr,GetCurrentThreadId());
    const int result=MessageBoxW(owner,text,title,flags);
    if(hooked&&messageHook){UnhookWindowsHookEx(messageHook);messageHook=nullptr;}
    return result;
}

}
