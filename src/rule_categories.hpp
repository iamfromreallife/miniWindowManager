#pragma once
#include "core.hpp"
#include <climits>
#include <numeric>
namespace mwm::categories {
// UI-only metadata. No category nodes are inserted into Profile::rules.
struct Category { int id{}; std::string name; int slot{},order{}; bool collapsed{}; };
struct Node { size_t rule=SIZE_MAX; int category{}; bool folder() const { return rule==SIZE_MAX; } bool operator==(const Node&)const=default; };
inline std::string key(int id,std::string_view suffix){return "mwmCategory."+std::to_string(id)+"."+std::string(suffix);}
inline std::vector<Category> read(const Profile& p){
    std::vector<Category> out;
    constexpr std::string_view prefix="mwmCategory.",suffix=".name";
    for(const auto& [k,v]:p.extra){
        if(!k.starts_with(prefix)||!k.ends_with(suffix)||v.empty()||k.size()<=prefix.size()+suffix.size())continue;
        auto mid=std::string_view(k).substr(prefix.size(),k.size()-prefix.size()-suffix.size());
        int id{};auto [end,ec]=std::from_chars(mid.data(),mid.data()+mid.size(),id);
        if(ec!=std::errc{}||end!=mid.data()+mid.size()||id<=0||std::to_string(id)!=mid)continue;
        out.push_back({id,v,std::max(0,num(p.extra,key(id,"slot"))),num(p.extra,key(id,"order")),num(p.extra,key(id,"collapsed"))!=0});
    }
    std::stable_sort(out.begin(),out.end(),[](const auto& a,const auto& b){if(a.slot!=b.slot)return a.slot<b.slot;if(a.order!=b.order)return a.order<b.order;return a.id<b.id;});
    return out;
}
inline const Category* find(const std::vector<Category>& cats,int id){for(const auto& c:cats)if(c.id==id)return &c;return nullptr;}
inline int membership(const Profile& p,const std::vector<Category>& cats,size_t i){if(i>=p.rules.size())return 0;int id=num(p.rules[i],"mwmCategory");return find(cats,id)?id:0;}
inline void setMembership(Fields& rule,int id){if(id>0)rule["mwmCategory"]=std::to_string(id);else rule.erase("mwmCategory");}
inline size_t encoded(int id){return SIZE_MAX-static_cast<size_t>(id);}
inline std::vector<Node> roots(const Profile& p,const std::vector<Category>& cats,const std::vector<size_t>& order){
    std::vector<Node> out;out.reserve(order.size()+cats.size());size_t next=0;int slot=0;
    for(auto i:order){if(i>=p.rules.size()||membership(p,cats,i))continue;while(next<cats.size()&&cats[next].slot<=slot)out.push_back({SIZE_MAX,cats[next++].id});out.push_back({i,0});++slot;}
    while(next<cats.size())out.push_back({SIZE_MAX,cats[next++].id});return out;
}
inline void saveSlots(Profile& p,const std::vector<Node>& nodes){int slot=0,order=0;for(auto n:nodes){if(n.folder()){p.extra[key(n.category,"slot")]=std::to_string(slot);p.extra[key(n.category,"order")]=std::to_string(order++);}else ++slot;}}
inline int add(Profile& p,const std::string& name){auto cats=read(p);int id=1;for(auto& c:cats){if(c.id==INT_MAX)return 0;id=std::max(id,c.id+1);}int rootCount=0;for(size_t i=0;i<p.rules.size();++i)if(!membership(p,cats,i))++rootCount;p.extra[key(id,"name")]=name;p.extra[key(id,"slot")]=std::to_string(rootCount);p.extra[key(id,"order")]=std::to_string(cats.size());p.extra[key(id,"collapsed")]="0";return id;}
inline void remove(Profile& p,int id){if(num(p.options,"default.mwmCategory")==id)p.options.erase("default.mwmCategory");for(auto suffix:{"name","slot","order","collapsed"})p.extra.erase(key(id,suffix));for(auto& rule:p.rules)if(num(rule,"mwmCategory")==id)setMembership(rule,0);}
// Copy a selection across profiles without changing source rules or destination
// priority. Category IDs are local to each profile; resolve names before copying.
// A selected folder includes every member, not only the visible rows.
template<class SameName,class NewIdentity>
inline bool copySelection(const Profile& source,Profile& destination,
                          const std::vector<Node>& selection,SameName sameName,NewIdentity newIdentity){
    if(&source==&destination)return false;
    const auto sourceCats=read(source);
    std::vector<bool> selected(source.rules.size(),false);
    std::map<int,int> mapping;
    for(auto node:selection){
        if(node.folder()){
            if(find(sourceCats,node.category))mapping.emplace(node.category,0);
        }else if(node.rule<selected.size()){
            // A nonzero category supplied by the UI must agree with the
            // current model. Never silently flatten a stale selection.
            if(node.category&&membership(source,sourceCats,node.rule)!=node.category)return false;
            selected[node.rule]=true;
        }
    }
    const auto selectedFolders=mapping;
    for(size_t i=0;i<selected.size();++i){
        const int cat=membership(source,sourceCats,i);
        if(selectedFolders.contains(cat))selected[i]=true;
        if(selected[i]&&cat)mapping.emplace(cat,0);
    }
    if(mapping.empty()&&std::none_of(selected.begin(),selected.end(),[](bool on){return on;}))return false;
    Profile draft=destination;
    auto destCats=read(draft);
    for(const auto& cat:sourceCats){
        auto mapped=mapping.find(cat.id);if(mapped==mapping.end())continue;
        auto existing=std::find_if(destCats.begin(),destCats.end(),[&](const Category& other){return cat.name==other.name;});
        if(existing==destCats.end())existing=std::find_if(destCats.begin(),destCats.end(),[&](const Category& other){return sameName(cat.name,other.name);});
        if(existing!=destCats.end()){mapped->second=existing->id;continue;}
        const int id=add(draft,cat.name);if(!id)return false;
        mapped->second=id;
        draft.extra[key(id,"collapsed")]=cat.collapsed?"1":"0";
        destCats=read(draft);
    }
    for(size_t i=0;i<selected.size();++i){
        if(!selected[i])continue;
        Fields copy=source.rules[i];
        auto identity=newIdentity();if(identity.empty())return false;
        copy["mwmIconId"]=std::move(identity);
        markRuleCreated(copy);
        const int cat=membership(source,sourceCats,i);
        const int destinationCategory=cat?mapping.at(cat):0;
        if(cat&&(!destinationCategory||!find(destCats,destinationCategory)))return false;
        setMembership(copy,destinationCategory);
        draft.rules.push_back(std::move(copy));
    }
    destination=std::move(draft);return true;
}
// Stage the entire configuration, save it atomically, then commit ONLY the
// inactive destination profile. No engine publication, profile switch, or
// source-profile assignment is needed for a copy. The writer must not pump
// UI messages or mutate the live configuration.
template<class SameName,class NewIdentity,class Save>
inline bool copyProfileSelection(Config& live,size_t source,size_t destination,
                                 const std::vector<Node>& selection,SameName sameName,NewIdentity newIdentity,Save save){
    if(source==destination||source>=live.profiles.size()||destination>=live.profiles.size())return false;
    Config draft=live;
    if(!copySelection(draft.profiles[source],draft.profiles[destination],selection,sameName,newIdentity))return false;
    if(!save(static_cast<const Config&>(draft)))return false;
    live.profiles[destination]=std::move(draft.profiles[destination]);
    return true;
}
// Bulk membership changes are presentation-only. Preserve the global rule
// vector, the sort mode, and the relative positions of unaffected root nodes.
inline bool moveMembers(Profile& p,const std::vector<size_t>& order,const std::vector<size_t>& selected,int destination){
    const auto cats=read(p);if(!find(cats,destination)||selected.empty())return false;
    std::vector<bool> moving(p.rules.size(),false);bool any=false;
    for(auto i:selected)if(i<p.rules.size()){moving[i]=true;any=true;}
    if(!any)return false;
    auto nodes=roots(p,cats,order);
    std::erase_if(nodes,[&](const Node& n){return !n.folder()&&moving[n.rule];});
    for(size_t i=0;i<moving.size();++i)if(moving[i])setMembership(p.rules[i],destination);
    p.extra[key(destination,"collapsed")]="0";
    saveSlots(p,nodes);return true;
}
// Detach only the selected rules. Keep the global priority and the existing
// relative order of folders/root rules, even in a sorted view.
inline bool removeMembers(Profile& p,const std::vector<size_t>& order,const std::vector<size_t>& selected){
    const auto cats=read(p);
    const auto oldRoots=roots(p,cats,order);
    bool changed=false;
    for(auto i:selected)if(i<p.rules.size())changed|=p.rules[i].erase("mwmCategory")!=0;
    if(!changed)return false;
    std::vector<Node> nodes;nodes.reserve(oldRoots.size()+selected.size());
    auto next=order.begin();
    for(auto node:oldRoots){
        if(!node.folder()){
            while(next!=order.end()&&*next!=node.rule){
                if(*next<p.rules.size()&&!membership(p,cats,*next))nodes.push_back({*next,0});
                ++next;
            }
            if(next!=order.end())++next;
        }
        nodes.push_back(node);
    }
    while(next!=order.end()){
        if(*next<p.rules.size()&&!membership(p,cats,*next))nodes.push_back({*next,0});
        ++next;
    }
    saveSlots(p,nodes);return true;
}
inline bool moveRoot(std::vector<Node>& nodes,Node source,Node target,bool after){auto from=std::find(nodes.begin(),nodes.end(),source);if(from==nodes.end()||source==target)return false;nodes.erase(from);auto to=std::find(nodes.begin(),nodes.end(),target);if(to!=nodes.end()&&after)++to;nodes.insert(to,source);return true;}
inline void moveRule(std::vector<size_t>& order,size_t source,size_t boundary){auto from=std::find(order.begin(),order.end(),source);if(from==order.end())return;size_t old=static_cast<size_t>(from-order.begin());boundary=std::min(boundary,order.size());order.erase(from);if(old<boundary)--boundary;order.insert(order.begin()+static_cast<std::ptrdiff_t>(boundary),source);}
// Permutation used by the existing eased drag painter. The source span is
// contiguous (one rule or a folder with all of its visible descendants).
inline int animatedSlot(int row,int from,int span,int to){
    if(row>=from&&row<from+span)return to+(row-from);
    int slot=row<from?row:row-span;
    return slot>=to?slot+span:slot;
}
struct RuleDrop { std::vector<size_t> order; std::vector<Node> roots; };
// The visual folder layout and global rule order are separate. A single rule
// drag uses the existing global ordering; folder-only drags use moveRoot.
inline RuleDrop planRuleDrop(const Profile& p,const std::vector<Category>& cats,std::vector<size_t> order,size_t source,Node target,int newMembership,bool after){
    auto root=roots(p,cats,order);
    const int oldMembership=membership(p,cats,source);
    auto rank=[&](size_t index){return static_cast<size_t>(std::find(order.begin(),order.end(),index)-order.begin());};
    if(source>=p.rules.size()||rank(source)==order.size())return {std::move(order),std::move(root)};
    size_t boundary=order.size();
    const auto rootTarget=target.category?Node{SIZE_MAX,target.category}:target;
    if(newMembership){
        if(!target.folder())boundary=rank(target.rule)+(after?1:0);
        else{
            bool found=false;for(size_t i=0;i<order.size();++i)if(order[i]!=source&&membership(p,cats,order[i])==newMembership){boundary=i+1;found=true;}
            if(!found){auto to=std::find(root.begin(),root.end(),rootTarget);if(to!=root.end())for(++to;to!=root.end();++to)if(!to->folder()){boundary=rank(to->rule);break;}}
        }
        if(!oldMembership){auto from=std::find(root.begin(),root.end(),Node{source,0});if(from!=root.end())root.erase(from);}
    }else{
        auto from=std::find(root.begin(),root.end(),Node{source,0});if(from!=root.end())root.erase(from);
        auto to=std::find(root.begin(),root.end(),rootTarget);if(to!=root.end()&&after)++to;
        auto placed=root.insert(to,Node{source,0});
        for(auto it=placed+1;it!=root.end();++it)if(!it->folder()){boundary=rank(it->rule);break;}
        if(!target.folder()&&!target.category)boundary=rank(target.rule)+(after?1:0);
    }
    moveRule(order,source,boundary);
    return {std::move(order),std::move(root)};
}

// Selected rows may be disjoint; include each selected folder's visible
// descendants exactly once. A selected descendant is not a separate move.
inline std::vector<int> movingRows(const std::vector<Node>& rows,const std::vector<bool>& selected){
    std::vector<int> out;int parent=0;
    for(size_t i=0;i<rows.size();++i){
        const bool on=i<selected.size()&&selected[i];
        if(rows[i].folder())parent=on?rows[i].category:0;
        if(on||(!rows[i].folder()&&parent&&rows[i].category==parent))out.push_back(static_cast<int>(i));
        if(!rows[i].folder()&&rows[i].category!=parent)parent=0;
    }
    return out;
}
inline int groupInsertion(int boundary,const std::vector<int>& moving,int count){
    return std::clamp(boundary-static_cast<int>(std::lower_bound(moving.begin(),moving.end(),boundary)-moving.begin()),0,count-static_cast<int>(moving.size()));
}
// A boundary inside a selected run still represents a valid insertion
// position if a stationary row exists. Prefer the next row, or the end.
struct GroupAnchor {int row=-1;bool after=false,valid=false;};
inline GroupAnchor groupAnchor(int boundary,const std::vector<int>& moving,int count){
    if(count<=0||static_cast<int>(moving.size())>=count)return {};
    boundary=std::clamp(boundary,0,count);
    for(int i=boundary;i<count;++i)if(!std::binary_search(moving.begin(),moving.end(),i))return {i,false,true};
    for(int i=boundary-1;i>=0;--i)if(!std::binary_search(moving.begin(),moving.end(),i))return {i,true,true};
    return {};
}
inline int groupSlot(int row,const std::vector<int>& moving,int to){
    auto it=std::lower_bound(moving.begin(),moving.end(),row);int rank=static_cast<int>(it-moving.begin());
    if(it!=moving.end()&&*it==row)return to+rank;
    int slot=row-rank;return slot>=to?slot+static_cast<int>(moving.size()):slot;
}
// Plan a multi-selection drop using original rule indices. Folder moves are
// visual only. Independent rules move as one stable block, with membership
// changes applied by the caller only after the plan succeeds. No nesting.
struct GroupDrop {std::vector<size_t> order;std::vector<Node> roots;std::vector<size_t> members;bool valid=false;};
inline GroupDrop planGroupDrop(const Profile& p,const std::vector<Category>& cats,std::vector<size_t> order,
                              const std::vector<Node>& selection,Node target,int destination,bool after){
    GroupDrop result;result.order=order;result.roots=roots(p,cats,order);
    std::vector<int> folders;for(auto n:selection)if(n.folder()&&find(cats,n.category)&&std::find(folders.begin(),folders.end(),n.category)==folders.end())folders.push_back(n.category);
    if(!folders.empty()&&destination)return result;
    if(destination&&!find(cats,destination))return result;
    std::vector<Node> block;std::vector<bool> moving(p.rules.size());
    for(auto n:selection){
        if(n.folder()){
            if(find(cats,n.category)&&std::find(block.begin(),block.end(),n)==block.end())block.push_back(n);
        }else if(n.rule<p.rules.size()&&!moving[n.rule]&&std::find(folders.begin(),folders.end(),membership(p,cats,n.rule))==folders.end()){
            moving[n.rule]=true;result.members.push_back(n.rule);block.push_back({n.rule,0});
        }
    }
    if(block.empty()||(!target.folder()&&(target.rule>=moving.size()||moving[target.rule]))||
       (target.category&&std::find(folders.begin(),folders.end(),target.category)!=folders.end()))return result;
    const Node rootTarget=target.category?Node{SIZE_MAX,target.category}:target;
    std::erase_if(result.roots,[&](Node n){return n.folder()?std::find(folders.begin(),folders.end(),n.category)!=folders.end():moving[n.rule];});
    std::erase_if(result.order,[&](size_t i){return moving[i];});
    auto rank=[&](size_t i){return std::find(result.order.begin(),result.order.end(),i);};
    auto at=std::find(result.roots.begin(),result.roots.end(),rootTarget);
    auto boundary=result.order.end();
    if(destination){
        if(!target.folder()){
            boundary=rank(target.rule);if(boundary!=result.order.end()&&after)++boundary;
        }else{
            bool found=false;for(auto it=result.order.begin();it!=result.order.end();++it)if(membership(p,cats,*it)==destination){boundary=it+1;found=true;}
            if(!found&&at!=result.roots.end())for(auto it=at+1;it!=result.roots.end();++it)if(!it->folder()){boundary=rank(it->rule);break;}
        }
    }else{
        if(at!=result.roots.end()&&after)++at;
        if(!target.folder()&&!target.category){boundary=rank(target.rule);if(boundary!=result.order.end()&&after)++boundary;}
        else for(auto it=at;it!=result.roots.end();++it)if(!it->folder()){boundary=rank(it->rule);break;}
        result.roots.insert(at,block.begin(),block.end());
    }
    result.order.insert(boundary,result.members.begin(),result.members.end());result.valid=true;return result;
}

}
