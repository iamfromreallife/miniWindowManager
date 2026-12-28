#include "../src/rule_priority.hpp"
#include <cassert>
#include <iostream>
using namespace mwm;
using namespace mwm::matching;
namespace {
Fields rule(int title,int cls,int exe){
    return {{"caption","Adicionar uma Pasta Partilhada"},{"wndclss","#32770"},{"program","browser.exe"},
            {"cmpcaption",std::to_string(title)},{"cmpwndclss",std::to_string(cls)},{"cmpprogram",std::to_string(exe)}};
}
bool compare(const Fields& f,const char* key,const char* mode,const char* neg,const std::wstring& value){
    auto s=get(f,key);
    return compareText(num(f,mode),num(f,neg)!=0,value,std::wstring(s.begin(),s.end()));
}
MatchResult test(const Fields& f,Role role,const std::wstring& title=L"Adicionar uma Pasta Partilhada"){
    return identify(f,role,title,L"#32770",L"browser.exe",compare);
}
}
int main(){
    using R=MatchResult;
    const auto specific=rule(1,1,0),general=rule(0,0,1);
    std::vector<Fields> rules={general,rule(0,1,0),rule(1,0,0),rule(0,1,1),
                               rule(1,0,1),specific,rule(1,1,1),rule(2,1,0),specific};
    auto order=priorityOrder(rules);
    const size_t expected[]={6,5,8,7,4,3,2,1,0};
    for(size_t i=0;i<order.size();++i)assert(order[i].index==expected[i]);
    assert(rules[0]==general&&rules[5]==specific);
    for(auto role:{Role::Dialog,Role::Secondary,Role::Picker,Role::SharedClass}){
        assert(test(general,role)==R::Secondary);
        assert(test(specific,role)==R::Yes);
        assert(test(specific,role,L"Confirmar")==R::Title);
        assert(test(specific,role,L"")==R::Title);
        auto negative=rule(2,0,1);negative["notcaption"]="1";
        assert(test(negative,role,L"Alert")==R::Secondary);
        assert(selectors(negative).rank()==selectors(general).rank());
        auto empty=rule(2,0,1);empty["caption"]="";
        assert(test(empty,role)==R::Secondary);
    }
    assert(test(general,Role::Main)==R::Yes);
    assert(test(rule(0,1,1),Role::SharedClass)==R::Secondary);
    assert(test(rule(0,1,0),Role::Dialog)==R::Yes);
    auto wrongProgram=rule(1,1,1);wrongProgram["program"]="other.exe";
    assert(test(wrongProgram,Role::Picker)==R::Program);
    auto wrongClass=specific;wrongClass["wndclss"]="OtherClass";
    assert(test(wrongClass,Role::Picker)==R::Class);
    auto mixed=rule(2,1,0);mixed["caption"]="Pasta|Partilhada,Guardar";
    assert(test(mixed,Role::Picker)==R::Yes);
    assert(test(mixed,Role::Picker,L"Guardar")==R::Yes);
    assert(test(mixed,Role::Picker,L"Partilhada")==R::Title);
    assert(test(rule(0,0,0),Role::Main)==R::NoSelector);
    assert(selectors(rule(1,0,0)).mayGainTitle(true));
    assert(!selectors(rule(1,0,0)).mayGainTitle(false));
    assert(pickerControls(true,true,false,false));
    assert(pickerControls(false,false,true,true));
    assert(!pickerControls(false,false,true,false));
    assert(pickerClass(L"FilePickerWindow")&&!pickerClass(L"#32770"));
    assert(waitForTitle(selectors(specific).rank(),selectors(general),0));
    assert(!waitForTitle(selectors(specific).rank(),selectors(general),titleGraceMs));
    assert(!waitForTitle(selectors(specific).rank(),selectors(specific),0));
    constexpr int exactRank=Selectors{1,1,1}.rank();
    static_assert(waitForTitle(exactRank,{2,1,0},0));
    static_assert(!waitForTitle(exactRank,{2,1,0},0,true));
    static_assert(!waitForTitle(exactRank,{2,1,1},0,true));
    static_assert(waitForTitle(exactRank,{0,1,1},0,true));
    static_assert(waitForTitle(exactRank,{2,0,0},0,true));
    // A selector with a title still being populated must outrank the general
    // rule when it becomes available, regardless of the storage order.
    for(int reverse=0;reverse<2;++reverse){
        std::vector<Fields> pair={general,specific};
        if(reverse)std::reverse(pair.begin(),pair.end());
        auto choose=[&](Role role,std::wstring title,unsigned age){
            int pending=0;
            for(auto row:priorityOrder(pair)){
                auto match=test(pair[row.index],role,title);
                if(match==R::Title&&row.fields.mayGainTitle())pending=row.fields.rank();
                if(match==R::Yes&&!waitForTitle(pending,row.fields,age))return static_cast<int>(row.index);
            }
            return -1;
        };
        assert(choose(Role::Main,L"Loading",10)==-1);
        assert(choose(Role::Main,L"Loading",300)==reverse);
        assert(choose(Role::Picker,L"Confirmar",300)==-1);
        assert(choose(Role::Picker,L"Adicionar uma Pasta Partilhada",80)==1-reverse);
    }
    Config c;c.profiles.resize(2);
    for(auto& profile:c.profiles){
        auto old=specific;old["ignnonmain"]="1";old["ignnonmainmode"]="0";
        old["ignifexnum"]="3";old["mwmCategory"]="8";old["w"]="670";
        profile.rules={old};profile.templates={old};
        profile.options={{"default.ignnonmain","1"},{"default.ignnonmainmode","0"},{"default.ignifexnum","3"}};
    }
    size_t paused=0;
    auto restored=decode(encode(c),&paused);
    assert(!paused&&encode(restored).find("ignnonmain")==std::string::npos);
    for(auto& profile:restored.profiles){
        assert(profile.rules==profile.templates&&profile.rules.size()==1);
        assert(num(profile.options,"default.ignifexnum")==3);
        auto& f=profile.rules.front();
        assert(num(f,"ignifexnum")==3&&num(f,"mwmCategory")==8&&num(f,"w")==670);
        assert(test(f,Role::Picker)==R::Yes);
    }
    auto& imported=c.profiles[0].rules[0];
    imported["mwmImported"]="1";imported["ignnonmainmode"]="2";
    restored=decode(encode(c),&paused);
    assert(paused==1&&num(restored.profiles[0].rules[0],"mwmSafetyBlocked"));
    std::cout<<"Rule priority, dialog selection, delayed captions and migration passed\n";
}
