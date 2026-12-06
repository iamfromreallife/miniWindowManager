#include "../src/win.hpp"
#include <cstdio>

namespace {
mwm::WindowInfo observed;
unsigned saves{};
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}

struct Fixture {
    HKEY key{};
    std::wstring name=L"MwmSavedPositionTest"+std::to_wstring(GetCurrentProcessId());
    std::wstring path=L"Software\\"+name;
    Fixture(){
        DWORD disposition{};
        auto result=RegCreateKeyExW(HKEY_CURRENT_USER,path.c_str(),0,nullptr,REG_OPTION_VOLATILE,KEY_READ|KEY_WRITE,nullptr,&key,&disposition);
        if(result!=ERROR_SUCCESS||disposition!=REG_CREATED_NEW_KEY){if(key)RegCloseKey(key);throw std::runtime_error("Temporary fixture key unavailable");}
    }
    ~Fixture(){mwm::stopSavedPositions();RegCloseKey(key);RegDeleteKeyW(HKEY_CURRENT_USER,path.c_str());}
    void set(const std::wstring& name_,LONG value){
        check(RegSetValueExW(key,name_.c_str(),0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof value)==ERROR_SUCCESS,"Registry write failed");
    }
    LONG get(const std::wstring& name_) const {
        LONG result{};DWORD size=sizeof result;
        check(RegGetValueW(key,nullptr,name_.c_str(),RRF_RT_REG_DWORD,nullptr,&result,&size)==ERROR_SUCCESS,"Registry read failed");
        return result;
    }
    void rect(const wchar_t* name_,const RECT& r){
        const std::wstring prefix=name_;
        set(prefix+L".left",r.left);set(prefix+L".top",r.top);set(prefix+L".right",r.right);set(prefix+L".bottom",r.bottom);
    }
    bool equals(const wchar_t* name_,const RECT& r) const {
        const std::wstring prefix=name_;
        return get(prefix+L".left")==r.left&&get(prefix+L".top")==r.top&&get(prefix+L".right")==r.right&&get(prefix+L".bottom")==r.bottom;
    }
};
}

// The fixtures supply window observations and capture persistence. The actual
// learner, registry queries, and asynchronous watcher run unchanged.
namespace mwm {
WindowInfo inspect(HWND){return observed;}
bool canRunRule(const Fields& f){return num(f,"mwmEnabled",1)!=0;}
Profile& Engine::profile(){return config->profiles.at(active);}
const Profile& Engine::profile() const{return config->profiles.at(active);}
void Engine::note(std::wstring text){log.push_back(std::move(text));}
bool Engine::persist(){++saves;publishSavedPositions(*this);return true;}
std::wstring wide(const std::string& s){return {s.begin(),s.end()};}
std::string narrow(const std::wstring& s){std::string out;for(wchar_t c:s){check(c>=0&&c<=127,"Fixture expected ASCII");out.push_back(static_cast<char>(c));}return out;}
}

int main(){
    try{
        using namespace mwm;
        Config defaultsConfig;defaultsConfig.profiles.resize(2);
        defaultsConfig.profiles[0].options={{"default.x","-80"},{"default.sizeto","0"},{"default.tretrytime","250"},
                                          {"default.desktopto","1"},{"default.desktop","01"},{"default.ignifexnum","2"},{"trigger.resume","1"}};
        defaultsConfig=decode(encode(defaultsConfig));
        const auto blank=newRuleFields(defaultsConfig.profiles[0].options);
        const auto otherProfile=newRuleFields(defaultsConfig.profiles[1].options);
        Fields captured{{"x","0"},{"sizeto","1"}};
        applyCapturedRuleDefaults(defaultsConfig.profiles[0],captured);
        check(get(blank,"x")=="-80"&&get(blank,"sizeto")=="0"&&get(blank,"tretrytime")=="250","Profile defaults did not round-trip");
        check(get(blank,"desktopto")=="1"&&get(blank,"desktop")=="01"&&get(blank,"ignifexnum")=="2"&&!blank.count("trigger.resume"),"New rules did not inherit rule editor values");
        check(get(captured,"x")=="0"&&get(captured,"sizeto")=="1"&&get(captured,"tretrytime")=="250"&&get(captured,"ignifexnum")=="2"&&!captured.count("desktopto"),"Defaults overwrote captured layout");
        check(get(otherProfile,"x")=="0"&&get(otherProfile,"tretrytime")=="100"&&!otherProfile.count("desktop"),"Defaults leaked to another profile");
        check(num(defaultsConfig.profiles[0].options,"trigger.resume")==1&&num(defaultsConfig.profiles[1].options,"trigger.resume")==0,"Profile trigger did not round-trip");
        Config legacy;legacy.profiles.resize(1);
        auto& legacyProfile=legacy.profiles.front();
        legacyProfile.options={{"default.x","120"},{"default.mwmEnabled","0"},{"default.remviewmode","1"},{"default.transto","1"}};
        legacyProfile.rules={
            {{"name","Kept"},{"cmpcaption","1"},{"caption","Plain title"},{"sepor","|"},{"remviewmode","1"},
             {"moveto","1"},{"x","120"},{"locksize","1"},{"stateto","1"},{"clickthrough","1"}},
            {{"name","Restricted"},{"cmpprogram","2"},{"program","app.exe"},{"checkfullpath","1"},{"fullpath","C:/Test"}},
            {{"name","Alternatives"},{"cmpcaption","2"},{"caption","one|two"},{"sepor","|"}},
        };
        const auto retiredActions={"mouserelative",
                                   "lockdesktop","transto","transval","mwmTransparencyPercent"};
        for(const auto* field:retiredActions)legacyProfile.rules[0][field]="1";
        legacyProfile.templates.push_back(legacyProfile.rules[0]);
        size_t paused=0;const auto migrated=decode(encode(legacy),&paused);
        const auto& kept=migrated.profiles.front();
        check(paused==2&&num(kept.rules[0],"mwmEnabled",1)&&!num(kept.rules[1],"mwmEnabled",1)&&!num(kept.rules[2],"mwmEnabled",1),
              "Removed matching constraints broadened a rule or disabled an unrelated rule");
        check(!kept.rules[0].count("remviewmode")&&!kept.rules[1].count("fullpath")&&!kept.rules[2].count("sepor")&&num(kept.rules[0],"locksize"),
              "Migration did not remove the retired fields while preserving retained options");
        for(const auto* field:retiredActions)
            check(!kept.rules[0].count(field)&&!kept.templates[0].count(field),"Retired action was preserved");
        check(num(kept.rules[0],"moveto")&&num(kept.rules[0],"x")==120&&num(kept.rules[0],"stateto")&&num(kept.rules[0],"clickthrough"),
              "Retained rule actions were changed");
        check(get(kept.options,"default.x")=="120"&&!kept.options.count("default.mwmEnabled")&&!kept.options.count("default.remviewmode")&&
              !kept.options.count("default.transto"),
              "Profile defaults changed outside the removed options");
        Fixture fixture;
        auto window=CreateWindowExW(0,L"STATIC",L"Saved position fixture",WS_OVERLAPPEDWINDOW,10,10,320,220,
                                    nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        check(window!=nullptr,"Could not create fixture window");
        struct CloseWindow {HWND window;~CloseWindow(){DestroyWindow(window);}} close{window};
        const RECT target{100,100,420,320},first{200,170,520,390},second{270,230,590,450},other{33,34,35,36};
        fixture.set(L"OtherPreference",42);fixture.rect(L"Bounds",target);fixture.rect(L"Noise",other);
        Config config;config.profiles.resize(1);
        Fields rule{{"name","Fixture"},{"program",narrow(L"C:\\Fixture\\"+fixture.name+L".exe")},{"cmpprogram","1"},
                    {"moveto","1"},{"sizeto","1"},{"x","100"},{"y","100"},{"w","320"},{"h","220"}};
        markRuleCreated(rule);config.profiles[0].rules.push_back(rule);
        Engine engine;engine.config=&config;engine.track[window]={GetCurrentProcessId(),1,0};
        observed.hwnd=window;observed.pid=GetCurrentProcessId();observed.born=1;observed.path=wide(get(rule,"program"));observed.rect=target;
        auto move=[&](const RECT& after,bool noise){
            observeSavedPositionMove(engine,window,true);observed.rect=after;
            fixture.rect(L"Bounds",after);if(noise)fixture.rect(L"Noise",after);
            observeSavedPositionMove(engine,window,false);pollSavedPositions(engine);
        };
        move(first,true);
        check(saves==0&&fixture.equals(L"Bounds",first),"A single observation triggered a write");
        move(second,false);
        check(saves==1&&fixture.equals(L"Bounds",target),"A unique verified match did not activate");
        check(fixture.equals(L"Noise",first)&&fixture.get(L"OtherPreference")==42,"Unrelated values were modified");
        stopSavedPositions();config=decode(encode(config));publishSavedPositions(engine);
        fixture.rect(L"Bounds",first);
        for(unsigned i=0;i<100&&!fixture.equals(L"Bounds",target);++i)Sleep(10);
        check(fixture.equals(L"Bounds",target),"Reloaded learner did not reconcile the saved values");
        engine.enabled=false;publishSavedPositions(engine);fixture.rect(L"Bounds",second);
        check(fixture.equals(L"Bounds",second),"Paused engine continued rewriting");
        std::puts("PASS: two distinct observations, ambiguous first sample, persistence, asynchronous reconciliation, pause");
    }catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
