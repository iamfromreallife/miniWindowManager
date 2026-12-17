#pragma once
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <optional>
#include <algorithm>
namespace mwm::analysis {
// Values own their identity token (a live process handle on Windows). Never
// reuse an entry just because its numeric PID matches; validate the token.
// A failed lookup is not cached, so transient access failures can recover.
template<class Key,class Value,std::size_t Capacity=256>
class IdentityCache {
 static_assert(Capacity>0);
 struct Entry {Value value;std::uint64_t used;};
 std::unordered_map<Key,Entry> entries;
 std::uint64_t nextPrune{};
public:
 template<class Valid,class Load>
 const Value* get(Key key,std::uint64_t now,Valid valid,Load load){
  if(now>=nextPrune){
   std::erase_if(entries,[&](const auto& pair){return now-pair.second.used>=30000||!valid(pair.second.value);});
   nextPrune=now+5000;
  }
  auto it=entries.find(key);
  if(it!=entries.end()){
   if(valid(it->second.value)){it->second.used=now;return &it->second.value;}
   entries.erase(it);
  }
  auto value=load(key);if(!value||!valid(*value))return nullptr;
  if(entries.size()>=Capacity){
   auto oldest=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});
   entries.erase(oldest);
  }
  return &entries.emplace(key,Entry{std::move(*value),now}).first->second.value;
 }
 void clear(){entries.clear();nextPrune=0;}
 std::size_t size()const{return entries.size();}
};
}
