#include "../src/rule_categories.hpp"
#include <cassert>
#include <iostream>
#include <random>
using namespace mwm;
namespace cat=mwm::categories;
static void verify(const Profile& p,const std::vector<size_t>& order,const std::vector<cat::Node>& expected){
    auto cats=cat::read(p);assert(cat::roots(p,cats,order)==expected);
}
static void testProfileCopy(){
    Profile source,dest;
    source.options={{"szGenName","Source"}};dest.options={{"szGenName","Destination"},{"default.mwmCategory","1"}};
    int a=cat::add(source,"Browser"),b=cat::add(source,"Media"),empty=cat::add(source,"Empty");
    int unrelated=cat::add(dest,"Other"),existing=cat::add(dest,"BROWSER");
    assert(a==unrelated&&a!=existing); // Local IDs cannot be copied verbatim.
    source.extra[cat::key(a,"collapsed")]="1";
    source.rules={{{"name","One"},{"mwmIconId","old1"},{"mwmCustomIcon","custom.ico"},{"x","99"}},
                  {{"name","Two"},{"mwmIconId","old2"}},{{"name","Three"},{"mwmIconId","old3"}},
                  {{"name","Four"},{"mwmIconId","old4"}},{{"name","Five"},{"mwmIconId","old5"}}};
    cat::setMembership(source.rules[0],a);cat::setMembership(source.rules[2],a);cat::setMembership(source.rules[3],b);
    cat::setMembership(source.rules[4],999); // Invalid membership becomes root.
    dest.rules={{{"name","Existing"},{"mwmIconId","dest1"}}};cat::setMembership(dest.rules[0],unrelated);
    const auto sourceBefore=source,destBefore=dest;
    int serial=0;
    auto identity=[&]{return "new"+std::to_string(++serial);};
    auto sameName=[](std::string x,std::string y){for(auto& ch:x)if(ch>='A'&&ch<='Z')ch=static_cast<char>(ch-'A'+'a');for(auto& ch:y)if(ch>='A'&&ch<='Z')ch=static_cast<char>(ch-'A'+'a');return x==y;};
    std::vector<cat::Node> selected{{SIZE_MAX,a},{0,a},{0,a},{3,b},{SIZE_MAX,empty},{4,0},{1,0}};
    assert(cat::copySelection(source,dest,selected,sameName,identity));
    assert(source.rules==sourceBefore.rules&&source.extra==sourceBefore.extra&&source.options==sourceBefore.options);
    assert(dest.rules.size()==6&&dest.rules[0]==destBefore.rules[0]&&dest.options==destBefore.options);
    auto cats=cat::read(dest);assert(cats.size()==4);assert(!cat::find(cats,existing)->collapsed);
    for(size_t i=0;i<source.rules.size();++i){assert(get(dest.rules[i+1],"name")==get(source.rules[i],"name"));assert(get(dest.rules[i+1],"mwmIconId")=="new"+std::to_string(i+1));assert(ruleCreatedAt(dest.rules[i+1])>0);}
    assert(cat::membership(dest,cats,1)==existing&&cat::membership(dest,cats,3)==existing);
    assert(cat::membership(dest,cats,2)==0&&cat::membership(dest,cats,5)==0);
    auto media=cat::find(cats,cat::membership(dest,cats,4));assert(media&&media->name=="Media");
    assert(get(dest.rules[1],"mwmCustomIcon")=="custom.ico"&&get(dest.rules[1],"x")=="99");
    Config config;config.profiles={source,dest};auto round=decode(encode(config));assert(round.profiles[1].rules.size()==dest.rules.size());assert(cat::read(round.profiles[1]).size()==cats.size());
    Profile blank;assert(cat::copySelection(source,blank,{{SIZE_MAX,a}},sameName,identity));assert(blank.rules.size()==2&&cat::read(blank).front().collapsed);
    Profile emptyOnly;assert(cat::copySelection(source,emptyOnly,{{SIZE_MAX,empty}},sameName,identity));assert(emptyOnly.rules.empty()&&cat::read(emptyOnly).size()==1);
    Profile failed=destBefore;int calls=0;assert(!cat::copySelection(source,failed,selected,sameName,[&]()->std::string{return ++calls==1?"temporary":"";}));
    assert(failed.extra==destBefore.extra&&failed.rules==destBefore.rules&&failed.options==destBefore.options);
    assert(!cat::copySelection(source,failed,{{SIZE_MAX,9999},{9999,0}},sameName,identity));
    std::cout<<"Profile copy selection tests passed\n";
}
// Exercise the same transaction used by the context menu, not just the
// inner category mapper. Saving and reopening must preserve BOTH profiles.
static void testProfileCopyTransaction(){
    Config live;live.options={{"active","0"},{"enabled","1"}};live.profiles.resize(3);
    auto& source=live.profiles[0];auto& dest=live.profiles[1];
    source.options={{"szGenName","Source"}};dest.options={{"szGenName","Destination"}};
    const int browser=cat::add(source,"Browser"),media=cat::add(source,"Média"),empty=cat::add(source,"Empty");
    const int unrelated=cat::add(dest,"Other"),existing=cat::add(dest,"Browser");
    assert(browser==unrelated&&browser!=existing);
    source.rules={{{"name","Browser 1"},{"mwmIconId","s1"}},{{"name","Browser 2"},{"mwmIconId","s2"}},
                  {{"name","Player"},{"mwmIconId","s3"}},{{"name","Root"},{"mwmIconId","s4"}}};
    cat::setMembership(source.rules[0],browser);cat::setMembership(source.rules[1],browser);cat::setMembership(source.rules[2],media);
    source.extra[cat::key(media,"collapsed")]="1";
    dest.rules={{{"name","Existing"},{"mwmIconId","d1"}}};cat::setMembership(dest.rules[0],unrelated);
    live.profiles[2].options["szGenName"]="Unrelated profile";
    const auto original=live;const auto originalJSON=encode(live);
    auto sameName=[](const std::string& a,const std::string& b){return a==b;};
    int serial=0;auto identity=[&]{return "copy-"+std::to_string(++serial);};
    std::string saved;int writes=0;
    auto writer=[&](const Config& draft){++writes;assert(encode(live)==originalJSON);saved=encode(draft);return true;};
    assert(cat::copyProfileSelection(live,0,1,{{0,browser},{2,media},{3,0},{SIZE_MAX,empty}},sameName,identity,writer));
    assert(writes==1&&encode(live)==saved);
    auto reloaded=decode(saved);
    auto equalProfile=[](const Profile& a,const Profile& b){return a.options==b.options&&a.extra==b.extra&&a.rules==b.rules&&a.templates==b.templates;};
    assert(equalProfile(live.profiles[0],original.profiles[0]));
    assert(equalProfile(reloaded.profiles[0],original.profiles[0]));
    assert(equalProfile(reloaded.profiles[2],original.profiles[2]));
    auto cats=cat::read(reloaded.profiles[1]);
    assert(cats.size()==4&&reloaded.profiles[1].rules.size()==4);
    assert(cat::membership(reloaded.profiles[1],cats,0)==unrelated);
    assert(cat::membership(reloaded.profiles[1],cats,1)==existing);
    auto playerCategory=cat::find(cats,cat::membership(reloaded.profiles[1],cats,2));
    assert(playerCategory&&playerCategory->name=="Média"&&playerCategory->collapsed);
    assert(cat::membership(reloaded.profiles[1],cats,3)==0);
    // Repeat with a full folder and an explicitly selected child. No double
    // copy of that child, no additional folder, no source modification.
    auto writer2=[&](const Config& draft){saved=encode(draft);return true;};
    assert(cat::copyProfileSelection(live,0,1,{{SIZE_MAX,browser},{0,browser}},sameName,identity,writer2));
    reloaded=decode(saved);cats=cat::read(reloaded.profiles[1]);
    assert(cats.size()==4&&reloaded.profiles[1].rules.size()==6);
    assert(cat::membership(reloaded.profiles[1],cats,4)==existing&&cat::membership(reloaded.profiles[1],cats,5)==existing);
    assert(equalProfile(reloaded.profiles[0],original.profiles[0]));
    assert(equalProfile(live.profiles[0],original.profiles[0]));
    const auto before=encode(live);
    assert(!cat::copyProfileSelection(live,0,1,{{0,browser}},sameName,identity,[](const Config&){return false;}));
    assert(encode(live)==before);
    // An inconsistent captured category cannot flatten the selected rule.
    assert(!cat::copyProfileSelection(live,0,1,{{0,media}},sameName,identity,writer2));
    assert(!cat::copyProfileSelection(live,0,0,{{0,browser}},sameName,identity,writer2));
    assert(encode(live)==before);
    std::cout<<"Profile copy transaction and both-profile reload tests passed\n";
}
static void testRemoveMembers(){
    Profile p;for(int i=0;i<8;++i)p.rules.push_back({{"name",std::to_string(i)},{"mwmIconId",std::to_string(i)},{"mwmEnabled",i%2?"1":"0"},{"x","123"}});
    const int a=cat::add(p,"A"),b=cat::add(p,"B");
    cat::setMembership(p.rules[1],a);cat::setMembership(p.rules[3],a);cat::setMembership(p.rules[4],b);cat::setMembership(p.rules[6],b);
    p.rules[5]["mwmCategory"]="999";
    p.extra[cat::key(b,"collapsed")]="1";p.options["default.mwmCategory"]=std::to_string(a);
    const std::vector<size_t> order{7,6,5,4,3,2,1,0};
    auto oldRoots=cat::roots(p,cat::read(p),order);
    assert(cat::moveRoot(oldRoots,{SIZE_MAX,a},{2,0},false));cat::saveSlots(p,oldRoots);
    const auto before=p;
    assert(!cat::removeMembers(p,order,{0,7,SIZE_MAX}));assert(p.rules==before.rules&&p.extra==before.extra);
    assert(cat::removeMembers(p,order,{1}));auto expected=before.rules;expected[1].erase("mwmCategory");assert(p.rules==expected);
    assert(cat::removeMembers(p,order,{0,3,4,5,4,SIZE_MAX}));for(auto i:{3,4,5})expected[i].erase("mwmCategory");assert(p.rules==expected);
    assert(p.options==before.options);assert(cat::read(p).size()==2);assert(cat::find(cat::read(p),b)->collapsed);
    auto roots=cat::roots(p,cat::read(p),order);std::vector<size_t> rootOrder;for(auto n:roots)if(!n.folder())rootOrder.push_back(n.rule);
    assert((rootOrder==std::vector<size_t>{7,5,4,3,2,1,0}));
    std::erase_if(roots,[](auto n){return !n.folder()&&(n.rule==1||n.rule==3||n.rule==4);});assert(roots==oldRoots);
    Config c;c.profiles={p};const auto decoded=decode(encode(c));assert(decoded.profiles[0].rules==p.rules&&decoded.profiles[0].extra==p.extra);
    assert(!cat::removeMembers(p,order,{1,3,4,5}));
    assert(cat::removeMembers(p,order,{6}));assert(cat::read(p).size()==2);for(auto& r:p.rules)assert(!r.contains("mwmCategory"));
    std::mt19937 rng(108);
    for(int trial=0;trial<1000;++trial){
        Profile f;const int n=2+rng()%30;for(int i=0;i<n;++i)f.rules.push_back({{"name",std::to_string(i)}});
        cat::add(f,"A");cat::add(f,"B");std::vector<size_t> sorted(n);std::iota(sorted.begin(),sorted.end(),0);std::shuffle(sorted.begin(),sorted.end(),rng);
        std::vector<size_t> selected;for(int i=0;i<n;++i){cat::setMembership(f.rules[i],rng()%3);if(rng()%2)selected.push_back(i);}
        auto cats=cat::read(f);auto old=cat::roots(f,cats,sorted);auto expected=f.rules;bool changed=false;
        std::vector<size_t> detached;for(auto i:selected){if(cat::membership(f,cats,i))detached.push_back(i);changed|=expected[i].erase("mwmCategory")!=0;}
        assert(cat::removeMembers(f,sorted,selected)==changed);assert(f.rules==expected);
        auto actual=cat::roots(f,cat::read(f),sorted);std::vector<size_t> rootOrder;for(auto node:actual)if(!node.folder())rootOrder.push_back(node.rule);
        auto rootExpected=sorted;std::erase_if(rootExpected,[&](size_t i){return cat::membership(f,cats,i)!=0;});assert(rootOrder==rootExpected);
        std::erase_if(actual,[&](auto node){return !node.folder()&&std::find(detached.begin(),detached.end(),node.rule)!=detached.end();});assert(actual==old);
    }
    std::cout<<"Remove from all categories passed: single, multiple, mixed, and 1000 randomized cases\n";
}
int main(){
    testRemoveMembers();
    testProfileCopy();
    testProfileCopyTransaction();
    Profile p;for(int i=0;i<6;++i)p.rules.push_back({{"name",std::to_string(i)},{"mwmEnabled","1"}});
    std::vector<size_t> order{0,1,2,3,4,5};
    auto original=p.rules;
    int a=cat::add(p,"Run"),b=cat::add(p,"Windows");assert(a!=b&&a>0&&b>0);
    auto A=cat::Node{SIZE_MAX,a},B=cat::Node{SIZE_MAX,b};
    auto R=[](size_t i){return cat::Node{i,0};};
    auto roots=cat::roots(p,cat::read(p),order);
    assert(cat::moveRoot(roots,A,R(1),false));cat::saveSlots(p,roots);
    verify(p,order,{R(0),A,R(1),R(2),R(3),R(4),R(5),B});
    assert(p.rules==original); // folder movement never affects matching priority
    auto plan=cat::planRuleDrop(p,cat::read(p),order,4,A,a,true);
    cat::setMembership(p.rules[4],a);cat::saveSlots(p,plan.roots);order=plan.order;
    assert((order==std::vector<size_t>{0,4,1,2,3,5}));
    verify(p,order,{R(0),A,R(1),R(2),R(3),R(5),B});
    plan=cat::planRuleDrop(p,cat::read(p),order,2,cat::Node{4,a},a,false);
    cat::setMembership(p.rules[2],a);cat::saveSlots(p,plan.roots);order=plan.order;
    assert((order==std::vector<size_t>{0,2,4,1,3,5}));
    plan=cat::planRuleDrop(p,cat::read(p),order,2,B,b,true);
    cat::setMembership(p.rules[2],b);cat::saveSlots(p,plan.roots);order=plan.order;
    assert(order.back()==2);
    verify(p,order,{R(0),A,R(1),R(3),R(5),B});
    plan=cat::planRuleDrop(p,cat::read(p),order,4,B,0,true);
    cat::setMembership(p.rules[4],0);cat::saveSlots(p,plan.roots);order=plan.order;
    verify(p,order,{R(0),A,R(1),R(3),R(5),B,R(4)});
    auto before=order;roots=cat::roots(p,cat::read(p),order);assert(cat::moveRoot(roots,B,A,false));cat::saveSlots(p,roots);
    verify(p,order,{R(0),B,A,R(1),R(3),R(5),R(4)});assert(order==before);
    p.extra[cat::key(b,"collapsed")]="1";p.extra[cat::key(b,"name")]="Aplicações";
    Config config;config.profiles.push_back(p);auto decoded=decode(encode(config));assert(decoded.profiles[0].extra==p.extra);assert(decoded.profiles[0].rules==p.rules);
    auto cs=cat::read(decoded.profiles[0]);assert(cat::find(cs,b)->collapsed&&cat::find(cs,b)->name=="Aplicações");
    // Defaults belong to the owning profile and are cleared on folder removal.
    p.options["default.mwmCategory"]=std::to_string(b);
    assert(num(newRuleFields(p.options),"mwmCategory")==b);
    Config withDefaults;withDefaults.profiles={p,Profile{}};
    auto restoredDefaults=decode(encode(withDefaults));
    assert(num(newRuleFields(restoredDefaults.profiles[0].options),"mwmCategory")==b);
    assert(num(newRuleFields(restoredDefaults.profiles[1].options),"mwmCategory")==0);
    cat::remove(p,b);assert(!p.options.count("default.mwmCategory"));assert(num(newRuleFields(p.options),"mwmCategory")==0);assert(p.rules.size()==6);assert(cat::membership(p,cat::read(p),2)==0);assert(order==before);
    for(auto& rule:p.rules)assert(num(rule,"mwmEnabled")==1);
    // Orphan membership must appear at the root and must never disable a rule.
    p.rules[5]["mwmCategory"]="999999";assert(cat::membership(p,cat::read(p),5)==0);
    // Random rule moves between folders and root, with an arbitrary sorted view.
    std::mt19937 rng(12345);int trials=0;
    for(int t=0;t<20000;++t){
        Profile f;int n=2+rng()%30;for(int i=0;i<n;++i)f.rules.push_back({{"name",std::to_string(i)}});
        auto c1=cat::add(f,"A"),c2=cat::add(f,"B");
        std::vector<size_t> ordered(n);std::iota(ordered.begin(),ordered.end(),0);std::shuffle(ordered.begin(),ordered.end(),rng);
        for(int i=0;i<n;++i)cat::setMembership(f.rules[i],static_cast<int>(rng()%3));
        auto cats=cat::read(f);size_t source=rng()%n,target=rng()%n;if(source==target)continue;
        int member=cat::membership(f,cats,target);int destination=member;
        cat::Node node{target,member};if(rng()%3==0){destination=(rng()%2)?c1:c2;node={SIZE_MAX,destination};}else if(member&&rng()%2){destination=0;node={SIZE_MAX,member};}
        auto out=cat::planRuleDrop(f,cats,ordered,source,node,destination,rng()%2!=0);
        auto perm=out.order;std::sort(perm.begin(),perm.end());for(int i=0;i<n;++i)assert(perm[i]==static_cast<size_t>(i));
        auto filtered=ordered,filteredNew=out.order;std::erase(filtered,source);std::erase(filteredNew,source);assert(filtered==filteredNew);
        cat::setMembership(f.rules[source],destination);cat::saveSlots(f,out.roots);
        assert(cat::roots(f,cat::read(f),out.order)==out.roots);
        ++trials;
    }
    // Bulk menu moves preserve global ordering, fields and folder positions.
    Profile bulk;for(int i=0;i<8;++i)bulk.rules.push_back({{"name",std::to_string(i)},{"mwmEnabled",i%2?"1":"0"},{"mwmIconId",std::to_string(i)}});
    std::vector<size_t> sorted{7,6,5,4,3,2,1,0};
    const int first=cat::add(bulk,"First"),second=cat::add(bulk,"Second"),third=cat::add(bulk,"Third");
    cat::setMembership(bulk.rules[2],first);cat::setMembership(bulk.rules[5],second);
    bulk.extra[cat::key(second,"collapsed")]="1";
    auto bulkRoots=cat::roots(bulk,cat::read(bulk),sorted);
    assert(cat::moveRoot(bulkRoots,{SIZE_MAX,first},{6,0},false));cat::saveSlots(bulk,bulkRoots);
    const auto oldRules=bulk.rules;const auto oldExtra=bulk.extra;
    assert(!cat::moveMembers(bulk,sorted,{0,2},999));assert(bulk.rules==oldRules&&bulk.extra==oldExtra);
    assert(!cat::moveMembers(bulk,sorted,{SIZE_MAX},second));assert(bulk.rules==oldRules&&bulk.extra==oldExtra);
    assert(cat::moveMembers(bulk,sorted,{2,7,0,7,SIZE_MAX},second));
    auto expected=oldRules;for(auto i:{0,2,7})cat::setMembership(expected[i],second);assert(bulk.rules==expected);
    assert(!cat::find(cat::read(bulk),second)->collapsed);
    std::erase_if(bulkRoots,[](const cat::Node& node){return !node.folder()&&(node.rule==0||node.rule==7);});
    verify(bulk,sorted,bulkRoots);
    assert(cat::moveMembers(bulk,sorted,{0,2,5,7},third));
    for(auto i:{0,2,5,7})cat::setMembership(expected[i],third);assert(bulk.rules==expected);
    verify(bulk,sorted,bulkRoots);
    Config bulkConfig;bulkConfig.profiles.push_back(bulk);auto roundtrip=decode(encode(bulkConfig));assert(roundtrip.profiles[0].rules==bulk.rules&&roundtrip.profiles[0].extra==bulk.extra);
    for(int t=0;t<5000;++t){
        Profile f;int n=2+rng()%30;for(int i=0;i<n;++i)f.rules.push_back({{"name",std::to_string(i)},{"mwmEnabled",i%2?"1":"0"}});
        cat::add(f,"A");cat::add(f,"B");cat::add(f,"C");
        std::vector<size_t> sorted(n);std::iota(sorted.begin(),sorted.end(),0);std::shuffle(sorted.begin(),sorted.end(),rng);
        for(int i=0;i<n;++i)cat::setMembership(f.rules[i],static_cast<int>(rng()%4));
        const int dest=1+rng()%3;std::vector<size_t> selected;for(int i=0;i<n;++i)if(rng()%2)selected.push_back(i);if(selected.empty())selected.push_back(rng()%n);
        auto roots=cat::roots(f,cat::read(f),sorted);auto expected=f.rules;
        for(auto i:selected)cat::setMembership(expected[i],dest);
        std::erase_if(roots,[&](const cat::Node& node){return !node.folder()&&std::find(selected.begin(),selected.end(),node.rule)!=selected.end();});
        assert(cat::moveMembers(f,sorted,selected,dest));assert(f.rules==expected);verify(f,sorted,roots);
    }
    std::cout<<"Bulk category moves passed: 5000 randomized cases\n";
    int permutations=0;
    for(int count=1;count<=32;++count)for(int from=0;from<count;++from)for(int span=1;span<=count-from;++span)for(int to=0;to<=count-span;++to){
        std::vector<int> expected(count);std::iota(expected.begin(),expected.end(),0);
        std::vector<int> block(expected.begin()+from,expected.begin()+from+span);
        expected.erase(expected.begin()+from,expected.begin()+from+span);expected.insert(expected.begin()+to,block.begin(),block.end());
        std::vector<int> actual(count,-1);for(int row=0;row<count;++row){int slot=cat::animatedSlot(row,from,span,to);assert(slot>=0&&slot<count&&actual[slot]==-1);actual[slot]=row;}
        assert(actual==expected);++permutations;
    }
    std::cout<<"Animation slot permutations passed: "<<permutations<<"\n";
    std::cout<<"Category model tests passed: "<<trials<<" random rule drops\n";
    // Multi-selection: folders carry children, including collapsed/hidden
    // children, without moving those rules in the engine's global vector.
    {
        Profile f;for(int i=0;i<8;++i)f.rules.push_back({{"name",std::to_string(i)}});
        const int a=cat::add(f,"A"),b=cat::add(f,"B"),c=cat::add(f,"C");
        cat::setMembership(f.rules[1],a);cat::setMembership(f.rules[2],a);cat::setMembership(f.rules[4],b);
        std::vector<size_t> order{0,1,2,3,4,5,6,7};
        auto A=cat::Node{SIZE_MAX,a},B=cat::Node{SIZE_MAX,b},C=cat::Node{SIZE_MAX,c};
        std::vector<cat::Node> nodes{R(0),A,{1,a},{2,a},R(3),B,{4,b},R(5),C,R(6),R(7)};
        std::vector<bool> selected(nodes.size());selected[1]=selected[2]=selected[5]=true;
        assert((cat::movingRows(nodes,selected)==std::vector<int>{1,2,3,5,6}));
        const auto cats=cat::read(f);const auto original=f.rules;
        auto plan=cat::planGroupDrop(f,cats,order,{A,{1,a},B},R(0),0,false);
        assert(plan.valid&&plan.members.empty()&&plan.order==order);
        cat::saveSlots(f,plan.roots);verify(f,order,plan.roots);assert(f.rules==original);
        assert(!cat::planGroupDrop(f,cats,order,{A,B},C,c,true).valid);
        plan=cat::planGroupDrop(f,cat::read(f),order,{R(0),R(3),R(7)},B,b,true);
        assert(plan.valid&&(plan.members==std::vector<size_t>{0,3,7}));
        for(auto i:plan.members)cat::setMembership(f.rules[i],b);cat::saveSlots(f,plan.roots);verify(f,plan.order,plan.roots);
        assert((plan.order==std::vector<size_t>{1,2,4,0,3,7,5,6}));
    }
    // Profiles without categories still support disjoint selections, including
    // a drop below the last row. Nonselected rules retain their relative order.
    {
        Profile f;for(int i=0;i<6;++i)f.rules.push_back({{"name",std::to_string(i)}});
        std::vector<size_t> order{0,1,2,3,4,5};
        auto plan=cat::planGroupDrop(f,{},order,{R(1),R(3)},R(5),0,true);
        assert(plan.valid&&(plan.order==std::vector<size_t>{0,2,4,5,1,3}));
        plan=cat::planGroupDrop(f,{},order,{R(1),R(3)},cat::Node{},0,true);
        assert(plan.valid&&(plan.order==std::vector<size_t>{0,2,4,5,1,3}));
        assert(!cat::planGroupDrop(f,{},order,{R(1),R(3)},R(1),0,false).valid);
    }
    // Collapsed categories contribute just the header to the preview, but
    // their hidden member rules stay assigned and in their original order.
    {
        Profile f;for(int i=0;i<6;++i)f.rules.push_back({{"name",std::to_string(i)}});
        int a=cat::add(f,"A"),b=cat::add(f,"B");
        cat::setMembership(f.rules[1],a);cat::setMembership(f.rules[3],b);
        f.extra[cat::key(a,"collapsed")]="1";f.extra[cat::key(b,"collapsed")]="1";
        auto A=cat::Node{SIZE_MAX,a},B=cat::Node{SIZE_MAX,b};
        std::vector<size_t> order{0,1,2,3,4,5};auto old=f.rules;
        std::vector<cat::Node> rows{R(0),R(2),R(4),R(5),A,B};
        assert((cat::movingRows(rows,{false,false,false,false,true,true})==std::vector<int>{4,5}));
        auto plan=cat::planGroupDrop(f,cat::read(f),order,{A,B},R(0),0,false);
        assert(plan.valid&&plan.members.empty()&&plan.order==order);
        cat::saveSlots(f,plan.roots);verify(f,order,plan.roots);
        assert(f.rules==old&&cat::find(cat::read(f),a)->collapsed&&cat::find(cat::read(f),b)->collapsed);
    }
    // Every insertion boundary through a selected run resolves to an
    // equivalent stationary anchor (or a no-op if every row is selected).
    int anchorTrials=0;
    for(int count=2;count<=10;++count){
        for(unsigned mask=1;mask<(1u<<count);++mask){
            std::vector<int> moving;
            for(int i=0;i<count;++i)if(mask&(1u<<i))moving.push_back(i);
            for(int boundary=0;boundary<=count;++boundary){
                const auto anchor=cat::groupAnchor(boundary,moving,count);
                if(static_cast<int>(moving.size())==count){assert(!anchor.valid);continue;}
                assert(anchor.valid&&anchor.row>=0&&anchor.row<count);
                assert(!std::binary_search(moving.begin(),moving.end(),anchor.row));
                assert(cat::groupInsertion(anchor.row+(anchor.after?1:0),moving,count)==cat::groupInsertion(boundary,moving,count));
                ++anchorTrials;
            }
        }
    }
    std::cout<<"Group drop boundary tests passed: "<<anchorTrials<<"\n";
    int groupTrials=0;
    for(int t=0;t<12000;++t){
        Profile f;int n=3+rng()%30;for(int i=0;i<n;++i)f.rules.push_back({{"name",std::to_string(i)},{"mwmEnabled",i%2?"1":"0"}});
        for(int i=0;i<4;++i)cat::add(f,std::to_string(i));
        std::vector<size_t> order(n);std::iota(order.begin(),order.end(),0);std::shuffle(order.begin(),order.end(),rng);
        for(int i=0;i<n;++i)cat::setMembership(f.rules[i],rng()%5);
        const auto cats=cat::read(f);auto roots=cat::roots(f,cats,order);std::vector<cat::Node> visible;
        for(auto node:roots){visible.push_back(node);if(node.folder())for(auto i:order)if(cat::membership(f,cats,i)==node.category)visible.push_back({i,node.category});}
        std::vector<bool> selected(visible.size());std::vector<cat::Node> selection;
        for(size_t i=0;i<visible.size();++i)if(rng()%4==0){selected[i]=true;selection.push_back(visible[i]);}
        if(selection.size()<2)continue;
        auto moving=cat::movingRows(visible,selected);std::vector<int> rest;
        for(int i=0;i<static_cast<int>(visible.size());++i)if(!std::binary_search(moving.begin(),moving.end(),i))rest.push_back(i);
        int boundary=rng()%(visible.size()+1),to=cat::groupInsertion(boundary,moving,static_cast<int>(visible.size()));
        auto expected=rest;expected.insert(expected.begin()+to,moving.begin(),moving.end());
        std::vector<int> actual(visible.size(),-1);
        for(int i=0;i<static_cast<int>(visible.size());++i){int slot=cat::groupSlot(i,moving,to);assert(slot>=0&&static_cast<size_t>(slot)<actual.size()&&actual[slot]==-1);actual[slot]=i;}
        assert(actual==expected);
        if(rest.empty())continue;
        auto target=visible[rest[rng()%rest.size()]];bool folders=std::any_of(selection.begin(),selection.end(),[](auto n){return n.folder();});
        int dest=folders?0:(rng()%2?target.category:0);
        if(!dest&&target.category)target={SIZE_MAX,target.category};
        auto plan=cat::planGroupDrop(f,cats,order,selection,target,dest,rng()%2!=0);
        if(!plan.valid)continue;
        auto perm=plan.order;std::sort(perm.begin(),perm.end());for(int i=0;i<n;++i)assert(perm[i]==static_cast<size_t>(i));
        auto before=order,after=plan.order;
        for(auto i:plan.members){std::erase(before,i);std::erase(after,i);cat::setMembership(f.rules[i],dest);}
        assert(before==after);cat::saveSlots(f,plan.roots);verify(f,plan.order,plan.roots);
        for(int i=0;i<n;++i)assert(num(f.rules[i],"mwmEnabled")==i%2);
        ++groupTrials;
    }
    std::cout<<"Group drag model and animation tests passed: "<<groupTrials<<" valid randomized drops\n";

}
