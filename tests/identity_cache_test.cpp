#include "../src/identity_cache.hpp"
#include <cassert>
#include <memory>
#include <iostream>
using mwm::analysis::IdentityCache;
struct FakeProcess {unsigned generation;bool live=true;};
int main(){
 using Token=std::shared_ptr<FakeProcess>;
 IdentityCache<unsigned,Token,4> cache;
 unsigned loads=0;bool deny=false;
 Token process=std::make_shared<FakeProcess>(FakeProcess{1});
 const auto valid=[](const Token& p){return p&&p->live;};
 const auto load=[&](unsigned)->std::optional<Token>{++loads;if(deny)return {};return process;};
 for(unsigned i=0;i<10000;++i)assert((*cache.get(42,i,valid,load))->generation==1);
 assert(loads==1&&cache.size()==1);
 // Reuse of the numeric PID must invalidate the terminated process token.
 process->live=false;process=std::make_shared<FakeProcess>(FakeProcess{2});
 assert((*cache.get(42,10000,valid,load))->generation==2&&loads==2);
 deny=true;assert(!cache.get(43,10001,valid,load));deny=false;
 assert(cache.get(43,10002,valid,load)&&loads==4);
 // Capacity and LRU eviction keep kernel handles bounded.
 assert(cache.get(44,10003,valid,load));assert(cache.get(45,10004,valid,load));assert(cache.size()==4);
 assert(cache.get(42,10005,valid,load));assert(cache.get(46,10006,valid,load)&&cache.size()==4);
 unsigned before=loads;assert(cache.get(42,10007,valid,load)&&loads==before);
 assert(cache.get(43,10008,valid,load)&&loads==before+1);
 // Idle entries expire even if the original process continues running.
 assert(cache.get(42,50000,valid,load));assert(cache.size()==1);
 cache.clear();assert(cache.size()==0);
 std::cout<<"Identity cache: 10,000 hits, PID reuse, failed lookup retry, capacity and expiry passed\n";
}
