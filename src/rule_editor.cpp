#include "win.hpp"
#include "display_targets.hpp"
#include "rule_categories.hpp"
#include "placement_shared.hpp"
#include "localization.hpp"
#include "ui_theme.hpp"
#include <windowsx.h>
#include <commctrl.h>
#include <functional>
#include <sstream>
#include <climits>
#include <cstdlib>
#include <utility>
#include <memory>
namespace mwm { namespace {
constexpr UINT PICKTIMER=41;
constexpr UINT_PTR targetDragId=1;

LRESULT CALLBACK highlightProc(HWND window,UINT message,WPARAM w,LPARAM l){
    if(message==WM_NCHITTEST)return HTTRANSPARENT;
    if(message==WM_ERASEBKGND){
        RECT area{};GetClientRect(window,&area);
        themeFill(reinterpret_cast<HDC>(w),area,RGB(142,25,40));
        return 1;
    }
    return DefWindowProcW(window,message,w,l);
}

struct TargetDrag {
    HWND button{},outline{},hover{};
    RECT hoverRect{};
    bool active=false, moved=false;
    POINT pressedAt{};
    std::function<void()> clicked;
    std::function<void(const WindowInfo&)> dropped;
    std::function<void(bool)> status;

    void update(){
        POINT cursor{};
        HWND target{};
        if(GetCursorPos(&cursor)){
            target=GetAncestor(WindowFromPoint(cursor),GA_ROOT);
            if(outline&&target==outline){
                ShowWindow(outline,SW_HIDE);
                target=GetAncestor(WindowFromPoint(cursor),GA_ROOT);
            }
        }
        RECT source{},frame{};
        GetWindowRect(button,&source);
        if(!isRuleTarget(target)||PtInRect(&source,cursor)||IsIconic(target)||
           (FAILED(DwmGetWindowAttribute(target,DWMWA_EXTENDED_FRAME_BOUNDS,&frame,sizeof frame))&&!GetWindowRect(target,&frame))||
           frame.right-frame.left<8||frame.bottom-frame.top<8){
            hover=nullptr;
            if(outline)ShowWindow(outline,SW_HIDE);
            return;
        }
        if(hover==target&&EqualRect(&frame,&hoverRect)&&IsWindowVisible(outline))return;
        hover=target;
        hoverRect=frame;

        if(!outline){
            const auto instance=GetModuleHandleW(nullptr);
            static const bool registered=[instance]{
                WNDCLASSW cls{};cls.lpfnWndProc=highlightProc;cls.hInstance=instance;
                cls.lpszClassName=L"mwm.DragHighlight";
                return RegisterClassW(&cls)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
            }();
            if(!registered)return;
            outline=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,
                                    L"mwm.DragHighlight",L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
            if(!outline)return;
            SetLayeredWindowAttributes(outline,0,255,LWA_ALPHA);
        }
        const int width=frame.right-frame.left,height=frame.bottom-frame.top;
        const int edge=std::min({width/2,height/2,std::max(3,MulDiv(3,GetDpiForWindow(target),96))});
        HRGN outer=CreateRectRgn(0,0,width,height),inner=CreateRectRgn(edge,edge,width-edge,height-edge);
        if(outer&&inner){
            CombineRgn(outer,outer,inner,RGN_DIFF);
            if(!SetWindowRgn(outline,outer,FALSE))DeleteObject(outer);
        }else if(outer)DeleteObject(outer);
        if(inner)DeleteObject(inner);
        SetWindowPos(outline,HWND_TOPMOST,frame.left,frame.top,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        InvalidateRect(outline,nullptr,TRUE);
    }

    void finish(bool accept,bool notify=true){
        if(!active)return;
        HWND target=std::exchange(hover,nullptr);
        active=false;
        if(outline)DestroyWindow(std::exchange(outline,nullptr));
        if(GetCapture()==button)ReleaseCapture();
        SetCursor(LoadCursorW(nullptr,IDC_ARROW));
        InvalidateRect(button,nullptr,TRUE);
        if(!notify)return;
        if(accept&&target){
            const auto window=inspect(target);
            if(window.born){
                auto callback=dropped;
                callback(window);
                return;
            }
        }
        auto callback=status;
        callback(false);
    }
};

LRESULT CALLBACK targetDragProc(HWND button,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data){
    auto* drag=reinterpret_cast<TargetDrag*>(data);
    switch(message){
        case WM_NCDESTROY:
            RemoveWindowSubclass(button,targetDragProc,id);
            drag->finish(false,false);
            delete drag;
            break;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN:
            SetFocus(button);
            SetCapture(button);
            if(GetCapture()==button){
                drag->active=true;
                drag->moved=false;
                GetCursorPos(&drag->pressedAt);
                SetCursor(LoadCursorW(nullptr,IDC_CROSS));
                InvalidateRect(button,nullptr,FALSE);
                drag->status(true);
            }
            return 0;
        case WM_MOUSEMOVE:
            if(drag->active){
                POINT pos{};GetCursorPos(&pos);
                drag->moved=drag->moved||std::abs(pos.x-drag->pressedAt.x)>=GetSystemMetrics(SM_CXDRAG)||std::abs(pos.y-drag->pressedAt.y)>=GetSystemMetrics(SM_CYDRAG);
                SetCursor(LoadCursorW(nullptr,IDC_CROSS));drag->update();return 0;
            }
            break;
        case WM_LBUTTONUP:
            if(drag->active){
                drag->update();
                POINT pos{};RECT bounds{};GetCursorPos(&pos);GetWindowRect(button,&bounds);
                if(drag->clicked&&!drag->moved&&PtInRect(&bounds,pos)&&
                   std::abs(pos.x-drag->pressedAt.x)<GetSystemMetrics(SM_CXDRAG)&&
                   std::abs(pos.y-drag->pressedAt.y)<GetSystemMetrics(SM_CYDRAG)){
                    auto callback=drag->clicked;
                    drag->finish(false,false);callback();
                }else drag->finish(true);
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            drag->finish(false);
            break;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr,IDC_CROSS));
            return TRUE;
        case WM_KEYDOWN:
            if(w==VK_ESCAPE&&drag->active){drag->finish(false);return 0;}
            break;
    }
    return DefSubclassProc(button,message,w,l);
}

constexpr DWORD editorStyle=WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN;
constexpr DWORD editorExStyle=WS_EX_DLGMODALFRAME|WS_EX_CONTROLPARENT|WS_EX_COMPOSITED;
Fields* editorSettings{};
std::function<void()> saveEditorSettings;

struct Control {
    HWND h{};
    int x{},y{},w{},height{};
    int kind{};
    std::string key;
    std::vector<std::string> values;
    int pairRole{};
};
struct Dialog {
 HWND h{},message{},dragButton{};
 Fields f;
 size_t editingIndex=SIZE_MAX;
 std::vector<categories::Category> categoryChoices;
 bool saved{},creating{},editingDefaults{},positioned{},layingOut{},rebuilding{},closing{};
 SIZE minimum{};
 int footerY{};
 int page{},dpi=96,contentDpi=0;
 HFONT font{},heading{},tabBold{};
 std::vector<Control> controls;
 std::map<int,std::function<void()>> actions;
 int next=100;
 int commandSelection[2]{};
 int matchModeWidth{},matchPickWidth{},categoryChoiceWidth{};
 std::function<void(WindowInfo)> picking;
 bool pickReady{},pickDown{};
 ULONGLONG pickUntil{};
 static constexpr int margin=12,rowHeight=26,editorRight=620;
 // Keep the shared Segoe UI font; compress layout spacing and control heights.
 static int compactY(int v){return MulDiv(v,91,100);}
 int py(int v) const {return px(compactY(v));}

 Dialog(const Fields& values,RuleEditorMode mode,const Profile& profile):f(values),categoryChoices(categories::read(profile)),creating(mode==RuleEditorMode::Create),
  editingDefaults(mode==RuleEditorMode::Defaults),page(0){
   if(!categories::find(categoryChoices,num(f,"mwmCategory")))f["mwmCategory"]="0";
  }
 ~Dialog(){if(font)DeleteObject(font);if(heading)DeleteObject(heading);if(tabBold)DeleteObject(tabBold);}
 int px(int v) const {return MulDiv(v,contentDpi,96);}
 HWND add(const wchar_t* cls,const std::wstring& text,int x,int y,int width,int height,DWORD style,
          int kind=0,std::string key={},std::vector<std::string> values={},int pairRole=0){
  const DWORD ex=kind==2?WS_EX_CLIENTEDGE:0;
  auto child=CreateWindowExW(ex,cls,text.c_str(),WS_CHILD|WS_VISIBLE|style,0,0,0,0,h,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(next++)),GetModuleHandleW(nullptr),nullptr);
  if(!child)return nullptr;
  themeControl(child);
  controls.push_back({child,x,y,width,height,kind,std::move(key),std::move(values),pairRole});
  return child;
 }
 void label(const std::wstring& t,int x,int y,int w,int pairRole=0){add(L"STATIC",t,x,y,w,rowHeight,SS_LEFT|SS_CENTERIMAGE,0,{},{},pairRole);}
 void section(const wchar_t* t,int y){add(L"STATIC",t,margin,y,268,22,SS_LEFT|SS_CENTERIMAGE,4);}
 void check(const char* k,const wchar_t* t,int x,int y,int w,int def=0,int pairRole=0){
  auto child=add(L"BUTTON",t,x,y,w,rowHeight,BS_AUTOCHECKBOX|WS_TABSTOP,1,k,{},pairRole);
  SendMessageW(child,BM_SETCHECK,num(f,k,def)?BST_CHECKED:BST_UNCHECKED,0);
 }
 void edit(const char* k,int x,int y,int w,const char* def="",int pairRole=0){
  auto child=add(L"EDIT",wide(get(f,k,def)),x,y,w,rowHeight,WS_TABSTOP|ES_AUTOHSCROLL,2,k,{},pairRole);
  SendMessageW(child,EM_SETLIMITTEXT,4096,0);
 }
 void combo(const char* k,int x,int y,int w,std::initializer_list<const wchar_t*> names){
  std::vector<std::string> values;
  int selected=-1;
  for(size_t n=0;n<names.size();++n)values.push_back(std::to_string(n));
  const auto current=get(f,k,"0");
  const int index=num(f,k,f.count(k)?-1:0);
  if(index>=0&&static_cast<size_t>(index)<names.size())selected=index;
  if(selected<0)values.push_back(current);
  auto child=add(L"COMBOBOX",L"",x,y,w,rowHeight,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,3,k,std::move(values));
  for(auto name:names)SendMessageW(child,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
  if(selected<0){
   SendMessageW(child,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(tr(L"Other (preserved)")));
   selected=static_cast<int>(names.size());
  }
  SendMessageW(child,CB_SETCURSEL,selected,0);
 }
 void categoryCombo(int x,int y,int width){
  std::vector<std::string> values{"0"};std::vector<std::wstring> names{tr(L"No category")};
  const int current=num(f,"mwmCategory");int selected=0;
  for(const auto& cat:categoryChoices){if(cat.id==current)selected=static_cast<int>(values.size());values.push_back(std::to_string(cat.id));names.push_back(wide(cat.name));}
  auto child=add(L"COMBOBOX",L"",x,y,width,rowHeight,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,3,"mwmCategory",std::move(values));
  if(child){for(const auto& name:names)SendMessageW(child,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));SendMessageW(child,CB_SETCURSEL,selected,0);}
 }
 void displayCombo(int x,int y,int width){
  std::vector<std::string> values{""};std::vector<std::wstring> names{tr(L"Automatic (global coordinates)")};
  const auto current=get(f,"mwmDisplay");int selected=current.empty()?0:-1;
  for(const auto& d:physicalDisplays()){
   if(d.geometry.id==current)selected=static_cast<int>(values.size());
   values.push_back(d.geometry.id);names.push_back(d.name+L" ("+std::to_wstring(d.geometry.right-d.geometry.x)+L" × "+std::to_wstring(d.geometry.bottom-d.geometry.y)+L")");
  }
  if(selected<0){selected=static_cast<int>(values.size());values.push_back(current);names.push_back(tr(L"Display unavailable"));}
  auto child=add(L"COMBOBOX",L"",x,y,width,rowHeight,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,3,"mwmDisplay",std::move(values));
  if(child){for(const auto& name:names)SendMessageW(child,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));SendMessageW(child,CB_SETCURSEL,selected,0);}
 }
 void changeDisplay(const std::string& previous){
  const auto current=get(f,"mwmDisplay");if(previous==current)return;
  const int mode=num(f,"movetomode");if(mode==2||mode==3)return; // center modes use offsets
  int x=num(f,"x"),y=num(f,"y");
  const auto all=physicalDisplays();
  if(previous.empty()&&!current.empty()){
   const POINT p{x,y};const auto from=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
   for(const auto& d:all)if(d.monitor==from){x-=d.geometry.x;y-=d.geometry.y;break;}
  }else if(!previous.empty()&&current.empty()){
   for(const auto& d:all)if(d.geometry.id==previous){x+=d.geometry.x;y+=d.geometry.y;break;}
  }
  f["x"]=std::to_string(x);f["y"]=std::to_string(y);
  if(auto c=control("x"))SetWindowTextW(c,std::to_wstring(x).c_str());
  if(auto c=control("y"))SetWindowTextW(c,std::to_wstring(y).c_str());
 }
 void desktopCombo(const char* key,int x,int y,int width,bool matching){
  std::vector<std::string> values;std::vector<std::wstring> names;
  if(matching){values.push_back("current");names.push_back(tr(L"Current"));}
  int count=std::clamp(virtualDesktopCount(),0,254);
  for(int i=0;i<count;++i){values.push_back(desktopCode(i));names.push_back(std::to_wstring(i+1));}
  auto value=get(f,key,matching?"current":"00");int selected=-1;
  for(size_t i=0;i<values.size();++i)if(value==values[i])selected=static_cast<int>(i);
  if(selected<0&&(matching||value!=desktopPinAll)){selected=static_cast<int>(values.size());values.push_back(value);int old=desktopIndex(value);names.push_back(old>=0?tr(L"Desktop ")+std::to_wstring(old+1)+(count?tr(L" (not available)"):tr(L" (count unavailable)")):tr(L"Other (preserved)"));}
  if(!matching){
   if(value==desktopPinAll)selected=static_cast<int>(values.size());
   values.push_back(desktopPinAll);names.push_back(tr(L"Pin to all"));
  }
  auto a=add(L"COMBOBOX",L"",x,y,width,rowHeight,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS,3,key,std::move(values));
  if(a){for(const auto& name:names)SendMessageW(a,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));SendMessageW(a,CB_SETCURSEL,selected,0);}
 }
 void button(const wchar_t* text,int x,int y,int width,std::function<void()> action){
  if(auto child=add(L"BUTTON",text,x,y,width,rowHeight,BS_PUSHBUTTON|WS_TABSTOP))actions[GetDlgCtrlID(child)]=std::move(action);
 }
 HWND control(const std::string& k){for(auto& c:controls)if(c.key==k)return c.h;return nullptr;}
 void sync(){for(auto& c:controls){if(c.kind==1)f[c.key]=SendMessageW(c.h,BM_GETCHECK,0,0)==BST_CHECKED?"1":"0";else if(c.kind==2){int n=GetWindowTextLengthW(c.h);std::wstring s(n+1,L'\0');GetWindowTextW(c.h,s.data(),n+1);s.resize(n);f[c.key]=narrow(s);}else if(c.kind==3){auto i=SendMessageW(c.h,CB_GETCURSEL,0,0);if(i>=0&&(size_t)i<c.values.size())f[c.key]=c.values[i];}}}
 void put(const std::string& k,const std::string& v){f[k]=v;if(auto a=control(k))SetWindowTextW(a,wide(v).c_str());}
 void status(const std::wstring& t){if(message)SetWindowTextW(message,t.c_str());}
 void clear(){
  message=nullptr;
  for(auto& child:controls)DestroyWindow(child.h);
  dragButton=nullptr;
  controls.clear();actions.clear();next=100;
 }
 void switchPage(int value){
  if(value==page||rebuilding)return;
  sync();page=value;build();
  SetFocus(GetDlgItem(h,100+page));
 }
 void enableDependent(){
  auto enable=[&](const char* parent,std::initializer_list<const char*> keys){
   const bool on=num(f,parent)!=0;
   for(auto key:keys)if(auto child=control(key))EnableWindow(child,on);
  };
  enable("titlex",{"titlextime"});enable("ignifex",{"ignifexnum"});
  enable("matchstate",{"matchstatemode"});enable("imatchvdesk",{"imatchvdeskidx"});
  enable("moveto",{"movetomode","x","y","lockpos","keeponscreen","offmode","mwmDisplay"});
  const bool offset=num(f,"moveto")&&num(f,"offmode")==1;
  for(auto key:{"offx","offy"})if(auto child=control(key))EnableWindow(child,offset);
  enable("sizeto",{"sizetomode","w","h","locksize"});
  enable("stateto",{"statetomode","state","lockstate"});enable("desktopto",{"desktoptomode","desktop"});
  if(get(f,"desktop")==desktopPinAll)if(auto mode=control("desktoptomode"))EnableWindow(mode,FALSE);
  enable("orderto",{"order"});enable("tdelay",{"tdelaytime"});enable("tretry",{"tretrytime"});
  for(int event=0;event<2;++event){
   const auto prefix=std::string(event?"onclose":"onopen")+"."+std::to_string(commandSelection[event])+".";
   if(auto child=control(prefix+"desktop"))EnableWindow(child,num(f,prefix+"command")==1);
  }
  for(const auto* key:{"caption","wndclss","program"}){
   auto mode=control(std::string("cmp")+key);
   if(!mode)continue;
   const bool on=SendMessageW(mode,CB_GETCURSEL,0,0)!=0;
   EnableWindow(control(key),on);
   EnableWindow(control(std::string("not")+key),on);
  }
  // Conditions may start with implicit defaults before there is an edit to sync.
  if(!f.count("titlex"))EnableWindow(control("titlextime"),TRUE);
 }
 void rememberPlacement(){
  if(!editorSettings||!positioned||layingOut||IsIconic(h))return;
  bool changed=rememberDialogPlacement(h,*editorSettings,"editor");
  if(!num(*editorSettings,"editor.compactLayout")){(*editorSettings)["editor.compactLayout"]="1";changed=true;}
  if(!num(*editorSettings,"editor.noTestRowLayout")){(*editorSettings)["editor.noTestRowLayout"]="1";changed=true;}
  if(changed&&saveEditorSettings)saveEditorSettings();
 }
 void layout(const RECT* suggested=nullptr,bool resize=true){
  if(controls.empty()||layingOut)return;
  layingOut=true;
  struct Done {bool& value;~Done(){value=false;}} done{layingOut};
  RECT anchor{};
  if(suggested)anchor=*suggested;else GetWindowRect(h,&anchor);
  if(!positioned&&editorSettings&&editorSettings->contains("editor.x")&&editorSettings->contains("editor.y")){
   anchor.left=num(*editorSettings,"editor.x");anchor.top=num(*editorSettings,"editor.y");
   anchor.right=anchor.left+1;anchor.bottom=anchor.top+1;
  }
  MONITORINFO monitor{sizeof monitor};
  if(!GetMonitorInfoW(MonitorFromRect(&anchor,MONITOR_DEFAULTTONEAREST),&monitor)&&
     !SystemParametersInfoW(SPI_GETWORKAREA,0,&monitor.rcWork,0))return;
  const auto& work=monitor.rcWork;
  const int workWidth=work.right-work.left,workHeight=work.bottom-work.top;

  int clientWidth=editorRight+margin,clientHeight=0;
  for(const auto& child:controls){
   clientWidth=std::max(clientWidth,child.x+child.w+margin);
   clientHeight=std::max(clientHeight,compactY(child.y+child.height)+margin);
  }
  RECT frame{};
  AdjustWindowRectExForDpi(&frame,editorStyle,FALSE,editorExStyle,dpi);
  const int frameWidth=frame.right-frame.left,frameHeight=frame.bottom-frame.top;
  // Fit the whole page within the monitor's work area at high display scaling.
  const int fitDpi=std::max(1,std::min({dpi,(workWidth-frameWidth)*96/clientWidth,(workHeight-frameHeight)*96/clientHeight}));
  minimum={MulDiv(clientWidth,fitDpi,96)+frameWidth,MulDiv(clientHeight,fitDpi,96)+frameHeight};
  int width=minimum.cx,height=minimum.cy;
  if(!positioned&&editorSettings){
   const bool legacy=!num(*editorSettings,"editor.compactLayout");
   const int savedWidth=std::clamp(num(*editorSettings,"editor.width"),0,12000);
   const int savedHeight=std::clamp(num(*editorSettings,"editor.height"),0,12000);
   width=std::max(width,MulDiv(std::max(0,savedWidth-(legacy?70:0)),dpi,96)+frameWidth);
   const int compactHeight=legacy?compactY(savedHeight):savedHeight;
   const int removedRow=page==0&&!num(*editorSettings,"editor.noTestRowLayout")?compactY(32):0;
   height=std::max(height,MulDiv(std::max(0,compactHeight-removedRow),dpi,96)+frameHeight);
  }
  if(positioned){
   width=std::max(width,int(anchor.right-anchor.left));
   height=std::max(height,int(anchor.bottom-anchor.top));
  }
  if(!resize){width=anchor.right-anchor.left;height=anchor.bottom-anchor.top;}
  width=std::min(width,workWidth);height=std::min(height,workHeight);
  const int extraWidth=std::max(0,width-static_cast<int>(minimum.cx)),extraHeight=std::max(0,height-static_cast<int>(minimum.cy));
  HFONT oldFont{},oldHeading{},oldTabBold{};
  if(!font||fitDpi!=contentDpi){
   oldFont=font;oldHeading=heading;oldTabBold=tabBold;
   auto face=systemLogFont(dpi);
   face.lfHeight=MulDiv(face.lfHeight,fitDpi,dpi);
   face.lfWidth=MulDiv(face.lfWidth,fitDpi,dpi);
   font=CreateFontIndirectW(&face);
   face.lfWeight=FW_SEMIBOLD;
   heading=CreateFontIndirectW(&face);
   face.lfWeight=FW_BOLD;
   tabBold=CreateFontIndirectW(&face);
   contentDpi=fitDpi;
  }
  // Measure the bold face as well, so switching tabs never changes their width.
  ChildLayout batch;
  int tabLeft=px(margin);
  const auto measure=GetDC(h);
  if(measure){
   auto previous=SelectObject(measure,tabBold);
   for(int tab=0;tab<3;++tab){
    SIZE text{};const auto title=tr(tab==0?L"Match":tab==1?L"Actions":L"Advanced");
    GetTextExtentPoint32W(measure,title,static_cast<int>(wcslen(title)),&text);
    batch.add(GetDlgItem(h,100+tab),tabLeft,py(11),text.cx+px(16),py(28));
    tabLeft+=text.cx+px(16);
   }
   SelectObject(measure,previous);ReleaseDC(h,measure);
  }
  // Measure every actual match-mode choice (including a preserved legacy
  // value) in the shared control font. Reserve exactly the padding/arrow
  // space used by paintCombo and the crosshair button painter.
  const int matchLeft=px(122),matchRight=px(editorRight)+extraWidth;
  if(page==0&&(rebuilding||oldFont||!matchModeWidth||!matchPickWidth)){
   matchModeWidth=px(124);matchPickWidth=px(88);
   if(HDC dc=GetDC(h)){
    const auto old=SelectObject(dc,font);
    if(old&&old!=HGDI_ERROR){
     int maxChoice=0;
     for(const char* key:{"cmpcaption","cmpwndclss","cmpprogram"})if(auto combo=control(key)){
      const auto count=SendMessageW(combo,CB_GETCOUNT,0,0);
      for(LRESULT i=0;i<count;++i){
       const auto n=SendMessageW(combo,CB_GETLBTEXTLEN,i,0);if(n<0)continue;
       std::wstring text(static_cast<size_t>(n)+1,L'\0');
       SendMessageW(combo,CB_GETLBTEXT,i,reinterpret_cast<LPARAM>(text.data()));
       SIZE size{};if(GetTextExtentPoint32W(dc,text.c_str(),static_cast<int>(n),&size))maxChoice=std::max(maxChoice,static_cast<int>(size.cx));
      }
     }
     const auto padding=[&](int dip){return MulDiv(dip,dpi,96);};
     if(maxChoice)matchModeWidth=maxChoice+padding(8)+padding(28)+padding(2);
     SIZE pick{};const auto text=tr(L"Pick");
     if(GetTextExtentPoint32W(dc,text,static_cast<int>(wcslen(text)),&pick))
      matchPickWidth=static_cast<int>(pick.cx)+padding(18)+padding(3)+2*padding(6);
     SelectObject(dc,old);
    }
    ReleaseDC(h,dc);
   }
  }
  const int matchGap=px(6),notWidth=px(60),pickGap=px(7);
  const int modeWidth=std::max(1,std::min(matchModeWidth,matchRight-matchLeft-matchPickWidth-notWidth-2*matchGap-pickGap-px(70)));
  const int matchNotLeft=matchLeft+modeWidth+matchGap;
  const int matchValueLeft=matchNotLeft+notWidth+matchGap;
  const int matchPickLeft=matchRight-matchPickWidth;
  // Size the first row from the actual localized labels, not the wider
  // identification grid. Use the same gap on both label/field pairs.
  const int identityGap=std::max(1,px(8)), identityLeft=px(margin);
  int nameLabelWidth=px(40),categoryLabelWidth=px(72);
  if(page==0){
   if(HDC dc=GetDC(h)){
    const auto old=SelectObject(dc,font);
    if(old&&old!=HGDI_ERROR){
     const auto measureLabel=[&](const wchar_t* text,int fallback){
      SIZE size{};
      return GetTextExtentPoint32W(dc,text,static_cast<int>(wcslen(text)),&size)?
       std::max(1,static_cast<int>(size.cx)+px(1)):fallback;
     };
     nameLabelWidth=measureLabel(tr(L"Name"),nameLabelWidth);
     categoryLabelWidth=measureLabel(tr(L"Category"),categoryLabelWidth);
     if(rebuilding||oldFont||!categoryChoiceWidth){
      // The collapsed combo uses the window DPI for its text and arrow
      // insets, even if the editor font is reduced to fit the monitor.
      int widest=0;
      const auto measureChoice=[&](const std::wstring& text){
       SIZE size{};
       if(GetTextExtentPoint32W(dc,text.c_str(),static_cast<int>(text.size()),&size))
        widest=std::max(widest,static_cast<int>(size.cx));
      };
      measureChoice(tr(L"No category"));
      for(const auto& cat:categoryChoices)measureChoice(wide(cat.name));
      categoryChoiceWidth=widest?widest+MulDiv(8,dpi,96)+MulDiv(28,dpi,96)+std::max(1,MulDiv(2,dpi,96)):px(136);
     }
     SelectObject(dc,old);
    }
    ReleaseDC(h,dc);
   }
  }
  const int nameLeft=identityLeft+nameLabelWidth+identityGap;
  const int identityAvailable=std::max(2,matchRight-nameLeft-categoryLabelWidth-2*identityGap);
  // Give every spare pixel to the name. For exceptionally long categories,
  // keep a usable name field and let the popup show the full choice.
  const int minNameWidth=std::min(std::max(1,px(120)),identityAvailable-1);
  const int categoryWidth=std::clamp(categoryChoiceWidth?categoryChoiceWidth:px(136),1,identityAvailable-minNameWidth);
  const int nameWidth=identityAvailable-categoryWidth;
  const int categoryLabelLeft=nameLeft+nameWidth+identityGap;
  const int categoryLeft=categoryLabelLeft+categoryLabelWidth+identityGap;
  for(const auto& child:controls){
   const auto face=GetDlgCtrlID(child.h)==100+page?tabBold:child.kind==4?heading:font;
   if(SendMessageW(child.h,WM_GETFONT,0,0)!=reinterpret_cast<LRESULT>(face))
    SendMessageW(child.h,WM_SETFONT,reinterpret_cast<WPARAM>(face),FALSE);
   if(child.kind==3){
    const int fieldHeight=std::max(1,px(17)),itemHeight=std::max(1,px(22));
    if(SendMessageW(child.h,CB_GETITEMHEIGHT,static_cast<WPARAM>(-1),0)!=fieldHeight)
     SendMessageW(child.h,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),fieldHeight);
    if(SendMessageW(child.h,CB_GETITEMHEIGHT,0,0)!=itemHeight)
     SendMessageW(child.h,CB_SETITEMHEIGHT,0,itemHeight);
    if(rebuilding||oldFont){
     const bool matchMode=page==0&&(child.key=="cmpcaption"||child.key=="cmpwndclss"||child.key=="cmpprogram");
     const bool category=page==0&&child.key=="mwmCategory";
     int dropWidth=category?std::max(categoryWidth,categoryChoiceWidth):matchMode?modeWidth:px(child.w);
     if(category)dropWidth+=MulDiv(18,dpi,96); // room for the native list scrollbar
     if(HDC dc=GetDC(child.h)){
      auto old=SelectObject(dc,font);
      const auto count=SendMessageW(child.h,CB_GETCOUNT,0,0);
      for(LRESULT i=0;i<count;++i){
       const auto length=SendMessageW(child.h,CB_GETLBTEXTLEN,i,0);
       if(length<=0)continue;
       std::wstring text(static_cast<size_t>(length)+1,L'\0');
       SendMessageW(child.h,CB_GETLBTEXT,i,reinterpret_cast<LPARAM>(text.data()));
       SIZE size{};if(GetTextExtentPoint32W(dc,text.c_str(),static_cast<int>(length),&size))
        dropWidth=std::max(dropWidth,static_cast<int>(size.cx)+px(28));
      }
      if(old)SelectObject(dc,old);ReleaseDC(child.h,dc);
     }
     SendMessageW(child.h,CB_SETDROPPEDWIDTH,std::min(dropWidth,workWidth),0);
    }
   }
   if(child.kind==5){const int itemHeight=std::max(1,px(22));if(SendMessageW(child.h,LB_GETITEMHEIGHT,0,0)!=itemHeight)SendMessageW(child.h,LB_SETITEMHEIGHT,0,itemHeight);}
   const int controlHeight=child.kind==3?child.height+152:child.height;
   int left=px(child.x),top=py(child.y),childWidth=px(child.x+child.w)-left;
   if(child.y==footerY){
    // Center the action buttons and status text in the bottom band. The
    // band starts after the last page control and moves as a unit on resize.
    const int footerTop=py(footerY-12)+extraHeight;
    const int footerBottom=px(clientHeight)+extraHeight;
    const int footerControlHeight=py(child.y+controlHeight)-py(child.y);
    top=footerTop+std::max(0,(footerBottom-footerTop-footerControlHeight)/2);
    if(child.h==message)childWidth+=extraWidth;else left+=extraWidth;
   }else if(child.h==dragButton)left+=extraWidth;
   else if(child.kind==2||child.kind==3){
    if(child.x+child.w>=clientWidth-margin)childWidth+=extraWidth;
   }
   if(page==0){
    const auto& key=child.key;
    if(key=="operatorHelp"){
     childWidth+=extraWidth;
    }else if(key=="nameLabel"){
     left=identityLeft;childWidth=nameLabelWidth;
    }else if(key=="name"){
     left=nameLeft;childWidth=nameWidth;
    }else if(key=="categoryLabel"){
     left=categoryLabelLeft;childWidth=categoryLabelWidth;
    }else if(key=="mwmCategory"){
     left=categoryLeft;childWidth=categoryWidth;
    }else if(key=="cmpcaption"||key=="cmpwndclss"||key=="cmpprogram"){
     left=matchLeft;childWidth=modeWidth;
    }else if(key=="notcaption"||key=="notwndclss"||key=="notprogram"){
     left=matchNotLeft;childWidth=notWidth;
    }else if(key=="caption"||key=="wndclss"||key=="program"){
     left=matchValueLeft;childWidth=std::max(1,matchPickLeft-pickGap-left);
    }else if(key=="pickcaption"||key=="pickwndclss"||key=="pickprogram"){
     left=matchPickLeft;childWidth=matchPickWidth;
    }
   }
   if(child.pairRole){
    const bool delay=child.pairRole>=5;
    const int first=px(delay?193:334),gap=px(delay?14:12),labelWidth=px(delay?180:19),afterLabel=delay?px(8):0;
    const int available=std::max(2,px(editorRight)+extraWidth-first-gap-labelWidth-afterLabel);
    const int fieldWidth=available/2;
    const int secondLabel=first+fieldWidth+gap;
    const int role=delay?child.pairRole-4:child.pairRole;
    if(role==1){left=first;childWidth=fieldWidth;}
    else if(role==2){left=secondLabel;childWidth=labelWidth;}
    else if(role==3){left=secondLabel+labelWidth+afterLabel;childWidth=fieldWidth;}
   }
   const auto id=GetDlgCtrlID(child.h);
   if(id<100||id>102)batch.add(child.h,left,top,childWidth,py(child.y+controlHeight)-py(child.y),child.kind==3,child.kind==3&&(rebuilding||oldFont));
  }
  batch.apply();
  if(oldFont)DeleteObject(oldFont);
  if(oldHeading)DeleteObject(oldHeading);
  if(oldTabBold)DeleteObject(oldTabBold);

  const bool remembered=editorSettings&&editorSettings->contains("editor.x");
  const int left=positioned||remembered?std::clamp(int(anchor.left),int(work.left),std::max(int(work.left),int(work.right)-width))
                           :work.left+(workWidth-width)/2;
  const int top=positioned||remembered?std::clamp(int(anchor.top),int(work.top),std::max(int(work.top),int(work.bottom)-height))
                          :work.top+(workHeight-height)/2;
  positioned=true;
  if(resize)SetWindowPos(h,nullptr,left,top,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
  if(!rebuilding&&oldFont)RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
 }

 void captureTarget(const WindowInfo& window){
  if(!window.born||(window.cls.empty()&&window.path.empty())){
   status(tr(L"No accessible target window."));return;
  }
  sync();
  const bool actionsOnly=page!=0;
  if(!actionsOnly){
   f["caption"]=escapeMatchLiteral(narrow(window.title));f["wndclss"]=escapeMatchLiteral(narrow(window.cls));f["program"]=escapeMatchLiteral(narrow(window.path));
   f["cmpwndclss"]=window.cls.empty()?"0":"1";f["cmpprogram"]=window.path.empty()?"0":"1";
   f["notwndclss"]="0";f["notprogram"]="0";
   if(creating||window.role!=matching::Role::Main){
    f["cmpcaption"]=window.title.empty()?"0":"1";f["notcaption"]="0";
   }
   if(creating&&get(f,"name")==narrow(tr(L"New rule"))){
    f["name"]=narrow(window.title.empty()?window.cls:window.title);
   }
  }
  const auto geometry=capture(window);
  for(auto key:{"x","y","w","h","state"})f[key]=get(geometry,key);
  captureDisplayPosition(f,geometry);
  if(actionsOnly||creating){
   const int desktop=windowDesktopIndex(window.hwnd);
   if(desktop>=0)f["desktop"]=desktopCode(desktop);
  }
  if(creating){
   f["desktoptomode"]="0";f["moveto"]="1";f["movetomode"]="0";
   f["sizeto"]="1";f["sizetomode"]="0";f["stateto"]="1";f["statetomode"]="0";
  }
  build();
  status(tr(L"Selected: ")+window.title+tr(actionsOnly?L" — layout captured.":L" — matching and layout captured."));
 }
 void pick(std::function<void(WindowInfo)> fn){sync();picking=std::move(fn);pickReady=false;pickDown=false;pickUntil=GetTickCount64()+20000;status(tr(L"Click the target window (Esc cancels). The click is not intercepted."));SetTimer(h,PICKTIMER,30,nullptr);}
 void stopPick(){KillTimer(h,PICKTIMER);picking={};status(tr(L"Window selection cancelled."));}
 // The three field pickers and the full capture button share TargetDrag.
 // Only the active one owns mouse capture, but check all controls so Escape
 // also cancels a drag if capture has just changed.
 bool cancelTargetDrag(){
  for(const auto& child:controls)if(cancelWindowTargetDrag(child.h))return true;
  return false;
 }
 void captureField(const std::string& key,const WindowInfo& window){
  put(key,escapeMatchLiteral(narrow(key=="caption"?window.title:key=="wndclss"?window.cls:window.path)));
  status(tr(L"Selected: ")+window.title);
 }
 void fieldPicker(const std::string& key,int x,int y,int width){
  auto child=add(L"BUTTON",tr(L"Pick"),x,y,width,rowHeight,BS_PUSHBUTTON|WS_TABSTOP,0,"pick"+key);
  if(!child)return;
  themeTargetLabel(child);
  attachWindowTargetDrag(child,[this,key](const WindowInfo& window){captureField(key,window);},[this](bool active){
   if(active&&picking)stopPick();
   status(tr(active?L"Drag onto a window and release. Esc cancels.":L"Window selection cancelled."));
  });
  // Retain the same keyboard activation fallback as the upper crosshair.
  actions[GetDlgCtrlID(child)]=[this,key]{pick([this,key](WindowInfo window){captureField(key,window);});};
 }
 void testRule(const WindowInfo& window){
  sync();
  const auto explanation=explainMatch(f,window,editingIndex);
  status(tr(L"Ready"));
  themedMessage(h,explanation.c_str(),tr(L"Test rule"),MB_ICONINFORMATION);
 }
 void matchFields(){
  constexpr int mode=122,notColumn=252,value=316,pickColumn=532;
  section(tr(L"Rule"),52);
  add(L"STATIC",tr(L"Name"),margin,75,40,rowHeight,SS_LEFT|SS_CENTERIMAGE,0,"nameLabel");
  edit("name",mode,75,234,"New rule");
  add(L"STATIC",tr(L"Category"),364,75,72,rowHeight,SS_LEFT|SS_CENTERIMAGE,0,"categoryLabel");
  categoryCombo(444,75,editorRight-444);
  section(tr(L"Match window"),112);
  const char* keys[]={"caption","wndclss","program"};
  const char* modes[]={"cmpcaption","cmpwndclss","cmpprogram"};
  const wchar_t* names[]={tr(L"Window title"),tr(L"Window class"),tr(L"Program")};
  for(int i=0;i<3;i++){
   const int y=135+i*32;
   label(names[i],margin,y,104);
   combo(modes[i],mode,y,124,{tr(L"Ignore"),tr(L"Is"),tr(L"Contains"),tr(L"Begins with"),tr(L"Ends with"),L"RegEx"});
   auto key=std::string(keys[i]);
   check(("not"+key).c_str(),tr(L"Not"),notColumn,y,60);
   edit(keys[i],value,y,pickColumn-value-7);
   fieldPicker(key,pickColumn,y,editorRight-pickColumn);
  }

  // A compact, left-aligned guide applies to all three matching fields.
  add(L"STATIC",tr(L"Operators: | = AND; , = OR. Use || or ,, for literal characters."),margin,135+3*32,editorRight-margin,rowHeight,SS_LEFT|SS_CENTERIMAGE,0,"operatorHelp");
  constexpr int criteria=value, criteriaWidth=552-value-7;
  int y=135+3*32+5+rowHeight;
  section(tr(L"Advanced matching"),y);y+=23;
  if(!editingDefaults){
   auto test=add(L"BUTTON",tr(L"Test rule"),margin,y,132,rowHeight,BS_PUSHBUTTON|WS_TABSTOP);
   if(test){
    themeTargetLabel(test);
    auto startTest=[this]{pick([this](WindowInfo window){testRule(window);});};
    attachWindowTargetDrag(test,[this](const WindowInfo& window){testRule(window);},[this](bool active){
     if(active&&picking)stopPick();
     status(tr(active?L"Drag onto a window and release. Esc cancels.":L"Window selection cancelled."));
    },startTest);
    actions[GetDlgCtrlID(test)]=startTest;
   }
   label(tr(L"Drag onto a window to check the match without applying actions."),154,y,editorRight-154);
   y+=32;
  }
  check("titlex",tr(L"Handle if title changed within (ms)"),margin,y,criteria-margin-7,1);
  edit("titlextime",criteria,y,80,"2000");
  y+=32;
  check("ignifex",tr(L"Handle first matching window(s) only"),margin,y,criteria-margin-7);
  edit("ignifexnum",criteria,y,80,"1");
  y+=32;
  check("matchstate",tr(L"Handle only if state is"),margin,y,criteria-margin-7);
  combo("matchstatemode",criteria,y,criteriaWidth,{tr(L"Restored"),tr(L"Minimized"),tr(L"Maximized")});
  y+=32;
  check("imatchvdesk",tr(L"Match window on this virtual desktop only"),margin,y,criteria-margin-7);
  desktopCombo("imatchvdeskidx",criteria,y,criteriaWidth,true);
  y+=32;
  check("mwmDeferStartupSize",tr(L"Resize/maximize only after window is visible"),margin,y,editorRight-margin);
 }
 void actionFields(){
  constexpr int mode=132,modeWidth=174,value=316,right=editorRight;
  int y=52;
  auto group=[&](const wchar_t* title){section(title,y);y+=23;};
  auto row=[&]{y+=32;};
  auto groupGap=[&]{y+=5;};

  auto pair=[&](const wchar_t* a,const char* keyA,const char* defA,const wchar_t* b,const char* keyB,const char* defB){
   label(a,value,y,18);
   edit(keyA,value+18,y,127,defA,1);
   label(b,value+157,y,19,2);
   edit(keyB,value+176,y,127,defB,3);
  };
  group(tr(L"Position"));
  check("moveto",tr(L"Move to"),margin,y,114);
  combo("movetomode",mode,y,modeWidth,{tr(L"This position"),tr(L"Last position"),tr(L"Center screen"),tr(L"Center owner"),tr(L"Center position")});
  pair(L"X","x","0",L"Y","y","0");
  row();
  label(tr(L"Display"),margin,y,114);
  displayCombo(mode,y,right-mode);
  row();
  label(tr(L"X/Y relative to selected display"),mode,y,right-mode);
  row();
  check("lockpos",tr(L"Lock position"),mode,y,modeWidth);
  check("keeponscreen",tr(L"Keep on screen"),value,y,right-value);
  row();
  label(tr(L"Offset windows"),margin,y,114);
  combo("offmode",mode,y,modeWidth,{tr(L"No"),tr(L"Offset"),tr(L"Tile right then down"),tr(L"Tile down then right"),
                                  tr(L"Tile left then down"),tr(L"Tile down then left")});
  pair(L"X","offx","25",L"Y","offy","25");
  row();groupGap();

  group(tr(L"Size"));
  check("sizeto",tr(L"Resize to"),margin,y,114);
  combo("sizetomode",mode,y,modeWidth,{tr(L"This size"),tr(L"Last size")});
  pair(tr(L"W"),"w","1000",tr(L"H"),"h","700");
  row();
  check("locksize",tr(L"Lock size"),mode,y,modeWidth);
  row();groupGap();

  group(tr(L"State"));
  check("stateto",tr(L"Change to"),margin,y,114);
  combo("statetomode",mode,y,modeWidth,{tr(L"This state"),tr(L"Last state")});
  combo("state",value,y,right-value,{tr(L"Restored"),tr(L"Minimized"),tr(L"Maximized")});
  row();
  check("lockstate",tr(L"Lock state"),mode,y,modeWidth);
  row();groupGap();

  group(tr(L"Virtual desktop"));
  check("desktopto",tr(L"Move to"),margin,y,114);
  combo("desktoptomode",mode,y,modeWidth,{tr(L"This desktop"),tr(L"Last desktop")});
  desktopCombo("desktop",value,y,right-value,false);
  row();groupGap();

  group(tr(L"Various"));
  check("close",tr(L"Close"),margin,y,114);
  check("activate",tr(L"Activate"),mode,y,94);
  check("orderto",tr(L"Z order"),230,y,82);
  combo("order",value,y,right-value,{tr(L"On top"),tr(L"At bottom"),tr(L"Always on top"),tr(L"Not always on top")});
  row();
  check("clickthrough",tr(L"Click-through"),margin,y,200);
  row();
  check("tdelay",tr(L"Delay actions (ms)"),margin,y,174);
  edit("tdelaytime",193,y,112,"500",5);
  check("tretry",tr(L"Retry actions (ms)"),319,y,180,0,6);
  edit("tretrytime",507,y,112,"100",7);
 }
 std::wstring commandName(const DesktopCommand& command){
  if(command.kind==0)return tr(L"Switch to its virtual desktop");
  if(command.kind==1)return std::wstring(tr(L"Switch to virtual desktop #"))+std::to_wstring(command.desktop);
  return tr(L"Switch to first desktop");
 }
 void refreshCommandLists(){
  for(const auto* event:{"onopen","onclose"})if(auto list=control(event)){
   SendMessageW(list,LB_RESETCONTENT,0,0);
   for(const auto& command:windowCommands(f,event)){
    const auto text=commandName(command);SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(text.c_str()));
   }
   SendMessageW(list,LB_SETCURSEL,commandSelection[std::string(event)=="onclose"],0);
  }
 }
 void advancedFields(){
  constexpr int right=editorRight;
  for(int event=0;event<2;++event){
   const std::string key=event?"onclose":"onopen";
   const int y=58+event*208;
   section(tr(event?L"On close":L"On open"),y);
   const auto commands=windowCommands(f,key);
   commandSelection[event]=commands.empty()?0:std::clamp(commandSelection[event],0,static_cast<int>(commands.size())-1);
   add(L"LISTBOX",L"",margin,y+28,right-margin,84,LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|WS_BORDER|WS_VSCROLL|WS_TABSTOP,5,key);
   const auto prefix=key+"."+std::to_string(commandSelection[event])+".";
   if(!commands.empty()){
    combo((prefix+"command").c_str(),margin,y+120,490,{tr(L"Switch to its virtual desktop"),tr(L"Switch to virtual desktop #"),tr(L"Switch to first desktop")});
    label(L"#",510,y+120,20);edit((prefix+"desktop").c_str(),534,y+120,right-534,"1");
   }else label(tr(L"No commands"),margin,y+120,500);
   button(tr(L"Add command"),margin,y+156,145,[this,event,key]{
    sync();auto values=windowCommands(f,key);if(values.size()>=128)return;
    values.push_back({});commandSelection[event]=static_cast<int>(values.size())-1;setWindowCommands(f,key,values);build();
   });
   if(!commands.empty()){
    button(tr(L"Remove"),165,y+156,135,[this,event,key]{
     sync();auto values=windowCommands(f,key);values.erase(values.begin()+commandSelection[event]);setWindowCommands(f,key,values);build();
    });
    for(int direction:{-1,1})button(tr(direction<0?L"Move up":L"Move down"),direction<0?308:451,y+156,135,[this,event,key,direction]{
     sync();auto values=windowCommands(f,key);const int from=commandSelection[event],to=from+direction;
     if(to<0||to>=static_cast<int>(values.size()))return;
     std::swap(values[from],values[to]);commandSelection[event]=to;setWindowCommands(f,key,values);build();
    });
   }
  }
  refreshCommandLists();
 }
 bool validate(){
  sync();
  for(const auto* event:{"onopen","onclose"}){
   const auto commands=windowCommands(f,event);
   for(size_t i=0;i<commands.size();++i){
   const auto& command=commands[i];
   const int number=num(f,std::string(event)+"."+std::to_string(i)+".desktop",INT_MIN);
   if(command.kind<0||command.kind>2||(command.kind==1&&(number<1||number>254))){
    themedMessage(h,tr(L"Choose a desktop number between 1 and 254."),tr(L"Rule"),MB_ICONWARNING);switchPage(2);return false;
   }
   }
  }
  if(get(f,"name").find_first_not_of(" \t\r\n")==std::string::npos){
   themedMessage(h,tr(L"Enter a rule name."),tr(L"Rule"),MB_ICONWARNING);switchPage(0);return false;
  }
  for(auto key:{"x","y","w","h","titlextime","ignifexnum","tdelaytime","tretrytime","offx","offy"}){
   if(!get(f,key).empty()&&num(f,key,INT_MIN)==INT_MIN){
    themedMessage(h,(tr(L"Invalid numeric value: ")+wide(key)).c_str(),tr(L"Rule"),MB_ICONWARNING);return false;
   }
  }
  if(editingDefaults)return true;
  if(!num(f,"cmpcaption")&&!num(f,"cmpwndclss")&&!num(f,"cmpprogram")){
   themedMessage(h,tr(L"Choose at least one match condition before enabling the rule."),tr(L"Rule"),MB_ICONWARNING);
   switchPage(0);return false;
  }
  // Editing is explicit review; valid rules are always enabled. Keep the
  // existing compatibility checks for unsupported rules.
  f["mwmEnabled"]="1";
  if(!canRunRule(f))f["mwmEnabled"]="0";
  else f.erase("mwmSafetyBlocked");
  if(!categories::find(categoryChoices,num(f,"mwmCategory")))categories::setMembership(f,0);
  f.erase("mwmAllowPartial");return true;
 }
 void build(){
  const bool visible=IsWindowVisible(h)!=FALSE;
  rebuilding=true;
  if(visible)SendMessageW(h,WM_SETREDRAW,FALSE,0);
  clear();
  add(L"BUTTON",tr(L"Match"),margin,11,101,28,BS_OWNERDRAW|WS_TABSTOP);
  add(L"BUTTON",tr(L"Actions"),margin+101,11,101,28,BS_OWNERDRAW|WS_TABSTOP);
  add(L"BUTTON",tr(L"Advanced"),margin+202,11,101,28,BS_OWNERDRAW|WS_TABSTOP);
  actions[100]=[this]{switchPage(0);};
  actions[101]=[this]{switchPage(1);};
  actions[102]=[this]{switchPage(2);};
  if(page==0)matchFields();else if(page==1)actionFields();else advancedFields();
  int right=editorRight,bottom=0;
  for(const auto& child:controls){
   right=std::max(right,child.x+child.w);
   bottom=std::max(bottom,child.y+child.height);
  }
  if(!editingDefaults){
   dragButton=add(L"BUTTON",tr(L"Drag to select window"),right-30,8,30,32,BS_ICON|WS_TABSTOP);
   if(dragButton){
    attachWindowTargetDrag(dragButton,[this](const WindowInfo& window){captureTarget(window);},[this](bool active){
     if(active&&picking)stopPick();
     status(tr(active?L"Drag onto a window and release. Esc cancels.":L"Window selection cancelled."));
    });
    actions[GetDlgCtrlID(dragButton)]=[this]{pick([this](WindowInfo target){captureTarget(target);});};
   }
  }
  const int y=bottom+12;
  footerY=y;
  message=add(L"STATIC",tr(L"Ready"),margin,y,right-margin-158,rowHeight,SS_LEFT|SS_CENTERIMAGE|SS_ENDELLIPSIS);
  button(editingDefaults?tr(L"Save"):L"OK",right-152,y,72,[this]{
   if(validate()){saved=true;PostMessageW(h,WM_CLOSE,0,0);}
  });
  button(tr(L"Cancel"),right-72,y,72,[this]{PostMessageW(h,WM_CLOSE,0,0);});
  enableDependent();
  layout();
  rebuilding=false;
  if(visible)SendMessageW(h,WM_SETREDRAW,TRUE,0);
  RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_ALLCHILDREN);
 }
 bool drawItem(const DRAWITEMSTRUCT& item){
  if(item.CtlType!=ODT_BUTTON||item.CtlID<100||item.CtlID>102)return themeCombo(item);
  const bool active=item.CtlID==static_cast<UINT>(100+page);
  themeTab(item.hDC,item.rcItem,contentDpi,tr(item.CtlID==100?L"Match":item.CtlID==101?L"Actions":L"Advanced"),active?tabBold:font,active,
           (item.itemState&(ODS_HOTLIGHT|ODS_SELECTED))!=0);
  return true;
 }
};

LRESULT CALLBACK ruleProc(HWND h,UINT message,WPARAM w,LPARAM l){
 auto* dialog=reinterpret_cast<Dialog*>(GetWindowLongPtrW(h,GWLP_USERDATA));
 if(message==WM_NCCREATE){
  dialog=static_cast<Dialog*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
  dialog->h=h;
  SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(dialog));
 }
 if(!dialog)return DefWindowProcW(h,message,w,l);
 switch(message){
  case WM_CREATE:
   dialog->dpi=GetDpiForWindow(h);
   themeFrame(h);
   dialog->build();
   return 0;
  case WM_DPICHANGED:
   dialog->cancelTargetDrag();
   dialog->dpi=HIWORD(w);
   dialog->layout(reinterpret_cast<const RECT*>(l));
   return 0;
  case WM_SIZE:
   if(w!=SIZE_MINIMIZED)dialog->layout(nullptr,false);
   return 0;
  case WM_GETMINMAXINFO:{
   auto info=reinterpret_cast<MINMAXINFO*>(l);
   if(dialog->minimum.cx>0)info->ptMinTrackSize={dialog->minimum.cx,dialog->minimum.cy};
   return 0;
  }
  case WM_EXITSIZEMOVE:
   dialog->layout(nullptr,false);dialog->rememberPlacement();return 0;
  case WM_DISPLAYCHANGE:
   invalidateDisplayCache();
   dialog->layout();
   return 0;
  case WM_SETTINGCHANGE:
  case WM_SYSCOLORCHANGE:
   themeFrame(h);themeChildren(h);dialog->layout();
   return 0;
  case WM_ERASEBKGND:return themeBackground(h,w);
  case WM_CTLCOLORSTATIC:case WM_CTLCOLORBTN:case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:
   return themeControlColor(message,w,l);
  case WM_DRAWITEM:
   if(dialog->drawItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(l)))return TRUE;
   break;
  case WM_COMMAND:{
   if(HIWORD(w)==LBN_SELCHANGE&&dialog->page==2){
    for(int event=0;event<2;++event)if(reinterpret_cast<HWND>(l)==dialog->control(event?"onclose":"onopen")){
     const auto selected=SendMessageW(reinterpret_cast<HWND>(l),LB_GETCURSEL,0,0);
     if(selected>=0){dialog->sync();dialog->commandSelection[event]=static_cast<int>(selected);dialog->build();}return 0;
    }
   }
   auto action=dialog->actions.find(LOWORD(w));
   if(action!=dialog->actions.end()&&HIWORD(w)==BN_CLICKED){
    auto run=action->second;
    run();return 0;
   }
   if(HIWORD(w)==BN_CLICKED||HIWORD(w)==CBN_SELCHANGE){
    const auto previousDisplay=get(dialog->f,"mwmDisplay");
    dialog->sync();if(reinterpret_cast<HWND>(l)==dialog->control("mwmDisplay"))dialog->changeDisplay(previousDisplay);
    dialog->enableDependent();if(dialog->page==2)dialog->refreshCommandLists();
    auto missing=unsupported(dialog->f);
    dialog->status(missing.empty()?tr(L"Ready"):tr(L"Compatibility: ")+wide(missing));
   }
   return 0;
  }
  case WM_TIMER:
   if(w==PICKTIMER&&dialog->picking){
    if(GetTickCount64()>dialog->pickUntil||(GetAsyncKeyState(VK_ESCAPE)&0x8000)){
     dialog->stopPick();return 0;
    }
    const bool down=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    if(!dialog->pickReady){
     if(!down)dialog->pickReady=true;
     return 0;
    }
    if(down&&!dialog->pickDown){
     POINT point{};GetCursorPos(&point);
     auto target=inspect(GetAncestor(WindowFromPoint(point),GA_ROOT));
     if(target.born&&target.hwnd!=h){
      auto picked=std::exchange(dialog->picking,{});
      KillTimer(h,PICKTIMER);dialog->pickDown=false;
      SetForegroundWindow(h);picked(std::move(target));
      return 0;
     }
    }
    dialog->pickDown=down;
   }
   return 0;
  // This is a manually modal top-level window, not a DialogBox. Let
  // the modal loop re-enable the owner before USER32 destroys this window.
  case WM_CLOSE:dialog->closing=true;return 0;
  case WM_DESTROY:dialog->rememberPlacement();return 0;
  case WM_NCDESTROY:dialog->h=nullptr;break;
 }
 return DefWindowProcW(h,message,w,l);
}
} // namespace
void configureRuleEditor(Fields& settings,std::function<void()> save){
 editorSettings=&settings;
 saveEditorSettings=std::move(save);
}

bool attachWindowTargetDrag(HWND button,std::function<void(const WindowInfo&)> dropped,std::function<void(bool)> status,std::function<void()> clicked){
    auto drag=std::make_unique<TargetDrag>();
    drag->clicked=std::move(clicked);
    drag->button=button;
    drag->dropped=std::move(dropped);
    drag->status=std::move(status);
    if(!SetWindowSubclass(button,targetDragProc,targetDragId,reinterpret_cast<DWORD_PTR>(drag.get())))return false;
    drag.release();
    return true;
}

bool cancelWindowTargetDrag(HWND button){
    DWORD_PTR data{};
    if(!button||!GetWindowSubclass(button,targetDragProc,targetDragId,&data))return false;
    auto* drag=reinterpret_cast<TargetDrag*>(data);
    if(!drag->active)return false;
    drag->finish(false);
    return true;
}

bool editRuleDialog(HWND owner,Fields& fields,RuleEditorMode mode,const Profile& profile,size_t editingIndex){
 static const bool registered=[]{
  WNDCLASSW cls{};
  cls.lpfnWndProc=ruleProc;cls.hInstance=GetModuleHandleW(nullptr);
  cls.lpszClassName=L"mwm.RuleEditor";cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
  return RegisterClassW(&cls)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
 }();
 if(!registered)return false;
 Dialog dialog(fields,mode,profile);dialog.editingIndex=editingIndex;
 const bool ownerWasEnabled=IsWindowEnabled(owner)!=FALSE;
 const HWND ownerFocus=GetFocus();
 const wchar_t* title=dialog.editingDefaults?tr(L"Defaults for new rules"):dialog.creating?tr(L"New rule"):tr(L"Edit rule");
 MONITORINFO monitor{sizeof monitor};
 const bool remembered=editorSettings&&editorSettings->contains("editor.x")&&editorSettings->contains("editor.y");
 POINT anchor{};
 if(remembered)anchor={num(*editorSettings,"editor.x"),num(*editorSettings,"editor.y")};
 GetMonitorInfoW(remembered?MonitorFromPoint(anchor,MONITOR_DEFAULTTONEAREST):MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor);
 const auto& work=monitor.rcWork;
 const HWND h=CreateWindowExW(editorExStyle,L"mwm.RuleEditor",title,editorStyle,
                              work.left+(work.right-work.left)/2,work.top+(work.bottom-work.top)/2,
                              0,0,owner,nullptr,GetModuleHandleW(nullptr),&dialog);
 if(!h)return false;
 if(ownerWasEnabled)EnableWindow(owner,FALSE);
 ShowWindow(h,appWindowShowMode(h,SW_SHOW));
 if(!pre::backgroundDesktopMovePending(h)){
  SetForegroundWindow(h);
  SetFocus(GetDlgItem(h,100+dialog.page));
 }
 MSG msg{};
 bool quitting=false,loopFailed=false;
 int quitCode=0;
 while(dialog.h&&!dialog.closing){
  const int rc=GetMessageW(&msg,nullptr,0,0);
  if(rc<=0){
   quitting=rc==0;loopFailed=rc<0;
   if(quitting)quitCode=static_cast<int>(msg.wParam);
   break;
  }
  if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE&&GetAncestor(msg.hwnd,GA_ROOT)==h){
   if(dialog.cancelTargetDrag())continue;
   if(dialog.picking)dialog.stopPick();else dialog.closing=true;
   continue;
  }
  if(!IsDialogMessageW(h,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
 }
 // An active window destroyed while its owner is disabled can activate an
 // unrelated window (e.g. Explorer) during the native DWM close transition.
 // Persist placement first, with the editor still intact, then make the
 // owner eligible for activation before destroying the editor. Do not
 // toggle composition styles or force a full repaint during the transition.
 if(dialog.h)dialog.rememberPlacement();
 const HWND foreground=GetForegroundWindow();
 const bool restoreFocus=!quitting&&!loopFailed&&dialog.h&&foreground==dialog.h&&
                         ownerWasEnabled&&IsWindow(owner)&&IsWindowVisible(owner)&&!IsIconic(owner);
 if(ownerWasEnabled&&IsWindow(owner))EnableWindow(owner,TRUE);
 if(restoreFocus)SetActiveWindow(owner);
 if(dialog.h)DestroyWindow(dialog.h);
 if(restoreFocus&&IsWindow(owner)&&GetForegroundWindow()==owner&&ownerFocus&&
    IsWindow(ownerFocus)&&(ownerFocus==owner||IsChild(owner,ownerFocus))&&
    IsWindowVisible(ownerFocus)&&IsWindowEnabled(ownerFocus))SetFocus(ownerFocus);
 if(quitting)PostQuitMessage(quitCode);
 if(dialog.saved)fields=std::move(dialog.f);
 return dialog.saved;
}
} // namespace mwm
