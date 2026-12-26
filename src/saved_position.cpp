#include "saved_position_watch.hpp"
#include "display_targets.hpp"
#include <climits>
#include <algorithm>
#include <memory>
#include <tuple>

namespace mwm { namespace {
struct Location {
    std::wstring key,prefix;
    bool operator<(const Location& b) const {return std::tie(key,prefix)<std::tie(b.key,b.prefix);}
};
using Values=std::map<Location,RECT>;
struct Sample {
    HWND window{};
    DWORD pid{};
    uint64_t born{};
    Values before;
    RECT start{},end{};
    ULONGLONG next{},until{};
    bool finished=false;
};
struct Learning {
    size_t index{};
    uint64_t created{};
    std::wstring program,layout;
    Sample sample;
    std::set<Location> candidates;
    RECT previous{};
};
std::map<size_t,Learning> learning;
std::map<Location,std::unique_ptr<SavedPositionWatch>> watches;

bool eq(const std::wstring& a,const std::wstring& b){return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;}
std::wstring executableName(const std::wstring& program){return std::filesystem::path(program).stem().wstring();}

std::wstring displayLayout(){
    std::wstring result=std::to_wstring(GetDpiForSystem());
    // Prefer physical CCD monitor identities over volatile \\.\DISPLAYn names
    // so learned registry positions remain valid after monitor renumbering.
    const auto physical=currentDisplayLayout();
    if(!physical.empty()){
        for(const auto& s:physical){
            result+=L"|"+wide(s.id);
            for(auto n:{s.x,s.y,s.right,s.bottom,s.workX,s.workY,s.workRight,s.workBottom})
                result+=L","+std::to_wstring(n);
        }
        return result;
    }
    struct Context {std::wstring* result;bool ok=true;} context{&result};
    const auto visit=[](HMONITOR monitor,HDC,LPRECT,LPARAM data)->BOOL{
        auto& ctx=*reinterpret_cast<Context*>(data);
        MONITORINFOEXW info{};info.cbSize=sizeof info;
        if(!GetMonitorInfoW(monitor,&info)){ctx.ok=false;return FALSE;}
        try{
            *ctx.result+=L"|"+std::wstring(info.szDevice);
            for(const auto& rect:{info.rcMonitor,info.rcWork})
                for(auto n:{rect.left,rect.top,rect.right,rect.bottom})*ctx.result+=L","+std::to_wstring(n);
        }catch(const std::exception&){ctx.ok=false;return FALSE;}
        return TRUE;
    };
    return EnumDisplayMonitors(nullptr,nullptr,visit,reinterpret_cast<LPARAM>(&context))&&context.ok?result:L"";
}

bool appKey(const std::wstring& key,const std::wstring& program){
    // Only HKCU\Software\App or HKCU\Software\Vendor\App and descendants.
    // A component named after the executable is necessary to associate a key.
    if(key.rfind(L"Software\\",0)!=0||key.size()>512||key.find(L'\0')!=std::wstring::npos)return false;
    const auto app=executableName(program);
    if(app.empty()||eq(app,L"explorer"))return false;
    auto first=key.find(L'\\',9);
    const auto vendor=key.substr(9,first==std::wstring::npos?first:first-9);
    if(eq(vendor,L"Classes")||eq(vendor,L"Policies")||eq(vendor,L"Microsoft"))return false;
    if(eq(vendor,app))return true;
    if(first==std::wstring::npos)return false;
    return eq(key.substr(first+1,key.find(L'\\',first+1)-first-1),app);
}

bool qualifies(const Engine& engine,size_t index,std::wstring& program,RECT& target){
    const auto& rules=engine.profile().rules;
    if(index>=rules.size())return false;
    const auto& r=rules[index];
    if(!get(r,"mwmDisplay").empty()||!canRunRule(r)||get(r,"item","00")!="00"||!ruleCreatedAt(r)||num(r,"cmpprogram")!=1||num(r,"notprogram")||
       num(r,"cmpcaption")||num(r,"cmpwndclss")||
       !num(r,"moveto")||!num(r,"sizeto")||num(r,"movetomode")||num(r,"sizetomode")||(num(r,"stateto")&&num(r,"state")))return false;
    for(auto key:{"ignifex","matchstate","imatchvdesk","tdelay","offmode","keeponscreen","mwmDeferStartupSize"})
        if(num(r,key))return false;
    const auto literalProgram=singleMatchLiteral(wide(get(r,"program")));
    if(!literalProgram)return false;
    program=*literalProgram;
    if(unmanagedExecutable(program))return false;
    if(program.find(L'|')!=std::wstring::npos||program.find(L'\0')!=std::wstring::npos||!std::filesystem::path(program).is_absolute()||eq(executableName(program),L"explorer"))return false;
    for(size_t i=0;i<rules.size();++i){
        const auto& other=rules[i];
        if(i!=index&&canRunRule(other)&&(num(other,"moveto")||num(other,"sizeto"))&&
           (compareText(num(other,"cmpprogram"),num(other,"notprogram")!=0,program,wide(get(other,"program")))||
            eq(executableName(singleMatchLiteral(wide(get(other,"program"))).value_or(L"")),executableName(program))))return false;
    }
    const int x=num(r,"x",INT_MAX),y=num(r,"y",INT_MAX),w=num(r,"w",0),h=num(r,"h",0);
    if(x < -100000||x>100000||y < -100000||y>100000||w<64||w>32768||h<40||h>32768)return false;
    target={x,y,x+w,y+h};
    MONITORINFO screen{sizeof screen};
    if(!GetMonitorInfoW(MonitorFromRect(&target,MONITOR_DEFAULTTONEAREST),&screen))return false;
    return target.left>=screen.rcWork.left&&target.top>=screen.rcWork.top&&target.right<=screen.rcWork.right&&target.bottom<=screen.rcWork.bottom;
}

void readKey(const std::wstring& key,Values& found,unsigned depth,unsigned& budget){
    if(!budget)return;
    --budget;
    HKEY handle{};
    if(RegOpenKeyExW(HKEY_CURRENT_USER,key.c_str(),0,KEY_READ,&handle)!=ERROR_SUCCESS)return;
    struct Close {HKEY h;~Close(){RegCloseKey(h);}} close{handle};
    for(DWORD i=0;i<256;++i){
        wchar_t name[256]{};DWORD length=static_cast<DWORD>(std::size(name)),type=0;
        auto rc=RegEnumValueW(handle,i,name,&length,nullptr,&type,nullptr,nullptr);
        if(rc==ERROR_NO_MORE_ITEMS)break;
        if(rc!=ERROR_SUCCESS||type!=REG_DWORD)continue;
        std::wstring value(name,length),prefix;
        auto dot=value.rfind(L'.');
        if(dot!=std::wstring::npos){prefix=value.substr(0,dot);if(prefix.empty())continue;}
        if(!eq(dot==std::wstring::npos?value:value.substr(dot+1),L"left"))continue;
        constexpr const wchar_t* fields[]={L"left",L"top",L"right",L"bottom"};
        LONG result[4]{};bool complete=true;
        for(size_t j=0;j<std::size(fields);++j){
            auto field=prefix.empty()?std::wstring(fields[j]):prefix+L"."+fields[j];
            DWORD size=sizeof(DWORD);
            if(RegGetValueW(handle,nullptr,field.c_str(),RRF_RT_REG_DWORD,nullptr,&result[j],&size)!=ERROR_SUCCESS){complete=false;break;}
        }
        if(complete)found.emplace(Location{key,prefix},RECT{result[0],result[1],result[2],result[3]});
    }
    if(!depth)return;
    for(DWORD i=0;budget&&i<128;++i){
        wchar_t child[128]{};DWORD length=static_cast<DWORD>(std::size(child));
        auto rc=RegEnumKeyExW(handle,i,child,&length,nullptr,nullptr,nullptr,nullptr);
        if(rc==ERROR_NO_MORE_ITEMS)break;
        if(rc==ERROR_SUCCESS)readKey(key+L"\\"+child,found,depth-1,budget);
    }
}

Values readPositions(const std::wstring& program){
    Values result;
    unsigned budget=128;
    auto app=executableName(program);
    auto direct=L"Software\\"+app;
    if(appKey(direct,program))readKey(direct,result,4,budget);
    HKEY software{};
    if(RegOpenKeyExW(HKEY_CURRENT_USER,L"Software",0,KEY_ENUMERATE_SUB_KEYS,&software)!=ERROR_SUCCESS)return result;
    struct Close {HKEY h;~Close(){RegCloseKey(h);}} close{software};
    for(DWORD i=0;budget&&i<384;++i){
        wchar_t vendor[128]{};DWORD length=static_cast<DWORD>(std::size(vendor));
        auto rc=RegEnumKeyExW(software,i,vendor,&length,nullptr,nullptr,nullptr,nullptr);
        if(rc==ERROR_NO_MORE_ITEMS)break;
        if(rc!=ERROR_SUCCESS||eq(vendor,app))continue;
        auto path=L"Software\\"+std::wstring(vendor)+L"\\"+app;
        if(appKey(path,program)){
            HKEY installed{};
            if(RegOpenKeyExW(HKEY_CURRENT_USER,path.c_str(),0,KEY_READ,&installed)==ERROR_SUCCESS){
                RegCloseKey(installed);readKey(path,result,4,budget);
            }
        }
    }
    return result;
}

bool enabled(const Engine& e){return e.config&&e.enabled&&!e.readOnly&&!e.displayHold&&num(e.config->options,"prePlacement",1)&&num(e.profile().options,"bGenEnabled",1);}

bool takeSample(Engine& engine,Learning& state){
    auto& sample=state.sample;
    std::set<Location> matches;
    for(const auto& [location,rect]:readPositions(state.program)){
        auto old=sample.before.find(location);
        if(EqualRect(&rect,&sample.end)&&(old==sample.before.end()||!EqualRect(&rect,&old->second)))matches.insert(location);
    }
    if(matches.empty()||EqualRect(&sample.end,&state.previous))return false;
    if(!state.candidates.empty()){
        std::set<Location> shared;
        std::set_intersection(matches.begin(),matches.end(),state.candidates.begin(),state.candidates.end(),std::inserter(shared,shared.end()));
        if(shared.size()==1){
            const auto& location=*shared.begin();
            auto& rule=engine.profile().rules[state.index];
            rule["mwmSavedPositionKey"]=narrow(location.key);
            rule["mwmSavedPositionPrefix"]=narrow(location.prefix);
            rule["mwmSavedPositionProgram"]=narrow(state.program);
            rule["mwmSavedPositionLayout"]=narrow(state.layout);
            engine.note(L"Learned saved registry position for "+wide(get(rule,"name")));
            return true;
        }
        if(!shared.empty())matches=std::move(shared);
    }
    state.candidates=std::move(matches);
    state.previous=sample.end;
    sample={};
    return false;
}
}}

namespace mwm {
void stopSavedPositions(){learning.clear();watches.clear();}

void publishSavedPositions(const Engine& engine){
    if(!enabled(engine)){stopSavedPositions();return;}
    const auto layout=displayLayout();
    std::map<Location,RECT> desired;
    std::set<Location> conflicts;
    for(size_t i=0;i<engine.profile().rules.size();++i){
        const auto& rule=engine.profile().rules[i];
        if(layout.empty()||get(rule,"mwmSavedPositionKey").empty()||wide(get(rule,"mwmSavedPositionLayout"))!=layout)continue;
        std::wstring program;RECT target{};
        if(!qualifies(engine,i,program,target)||!eq(program,wide(get(rule,"mwmSavedPositionProgram"))))continue;
        Location location{wide(get(rule,"mwmSavedPositionKey")),wide(get(rule,"mwmSavedPositionPrefix"))};
        if(!appKey(location.key,program)||location.prefix.size()>247||location.prefix.find(L'\0')!=std::wstring::npos)continue;
        if(!desired.emplace(location,target).second)conflicts.insert(location);
    }
    for(const auto& location:conflicts)desired.erase(location);
    for(auto it=watches.begin();it!=watches.end();){if(!desired.contains(it->first))it=watches.erase(it);else ++it;}
    for(const auto& [location,target]:desired){
        auto& watch=watches[location];if(!watch)watch=std::make_unique<SavedPositionWatch>();
        watch->enforce(location.key,location.prefix,target);
    }
}

void observeSavedPositionMove(Engine& engine,HWND window,bool start){
    if(!enabled(engine))return;
    auto tracked=engine.track.find(window);
    if(tracked==engine.track.end()||tracked->second.rule>=engine.profile().rules.size())return;
    const auto index=tracked->second.rule;
    const auto& rule=engine.profile().rules[index];
    auto info=inspect(window);
    if(info.pid!=tracked->second.pid||!info.born||info.born!=tracked->second.born||info.state!=0)return;
    if(start){
        std::wstring program;RECT target{};
        if(!get(rule,"mwmSavedPositionKey").empty()||!qualifies(engine,index,program,target)||!eq(program,info.path))return;
        const auto layout=displayLayout();if(layout.empty())return;
        auto& state=learning[index];
        if(state.created!=ruleCreatedAt(rule)||!eq(state.program,program)||state.layout!=layout){
            state={};state.index=index;state.created=ruleCreatedAt(rule);state.program=program;state.layout=layout;
        }
        if(state.sample.finished&&takeSample(engine,state)){learning.erase(index);engine.persist();return;}
        state.sample={};state.sample.window=window;state.sample.pid=info.pid;state.sample.born=info.born;
        state.sample.start=info.rect;state.sample.before=readPositions(program);
    }else if(auto it=learning.find(index);it!=learning.end()){
        auto& sample=it->second.sample;
        if(sample.window!=window||sample.pid!=info.pid||sample.born!=info.born||EqualRect(&sample.start,&info.rect))return;
        sample.end=info.rect;sample.finished=true;sample.next=0;sample.until=GetTickCount64()+2000;
    }
}

void pollSavedPositions(Engine& engine){
    if(learning.empty()||!enabled(engine))return;
    const auto now=GetTickCount64();
    for(auto it=learning.begin();it!=learning.end();){
        auto& state=it->second;auto& sample=state.sample;
        if(state.index>=engine.profile().rules.size()||state.created!=ruleCreatedAt(engine.profile().rules[state.index])||num(engine.profile().rules[state.index],"mwmDeferStartupSize")){it=learning.erase(it);continue;}
        ++it;
        if(!sample.finished||now<sample.next)continue;
        // Check the final write at destruction as well as writes during drag/restore.
        const bool closed=engine.destroyed.contains(sample.window)||!IsWindow(sample.window);
        if(now>sample.until&&!closed&&!engine.minimizing.contains(sample.window))continue;
        sample.next=now+350;
        if(state.layout!=displayLayout()){learning.erase(state.index);return;}
        if(takeSample(engine,state)){learning.erase(state.index);engine.persist();return;}
        if(closed)sample={};
        return;
    }
}

void refreshSavedPositionSample(HWND window){
    for(auto& [index,state]:learning){
        auto& sample=state.sample;
        if(sample.window==window&&sample.finished){sample.next=0;sample.until=GetTickCount64()+2000;}
    }
}

std::wstring savedPositionDiagnostics(){
    size_t active=0;for(auto& [key,watch]:watches)if(watch->active())++active;
    return L"Learned registry positions: "+std::to_wstring(active)+L" active, "+std::to_wstring(learning.size())+L" observing\r\n";
}
}
