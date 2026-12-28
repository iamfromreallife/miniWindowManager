#pragma once
#include "placement_shared.hpp"
#include "startup_policy.hpp"
namespace mwm::pre {
// No desktop scan or foreign-process open. The only queried HWNDs are the
// small list of actual owners and provisional claims for this one rule.
// A possible future title match must never reserve a slot during the scan.
inline startup::FirstAdmission admitFirst(FirstTable* table,const Snapshot* snap,HWND h,unsigned index,unsigned limit,bool reserve=true){
 using A=startup::FirstAdmission;
 if(!table||!snap||!limit||limit>firstCapacity)return A::Uncertain;
 A result=A::Uncertain;
  const DWORD key=windowKey(h),revision=snap->revision;const LONG64 token=claimToken(revision,key);
  for(unsigned attempt=0;attempt<4;++attempt){
   LONG seq=table->seq;MemoryBarrier();
   if((seq&1)||table->version!=magic||table->owner!=snap->owner||table->revision!=revision||!table->ready||index>=table->count)break;
   auto& row=table->rows[index];FirstOwners owners=row.owners;
   if(owners.overflow||owners.count>firstCapacity)break;
   DWORD live[firstCapacity]{};unsigned n=0;bool selfOwned=false,selfClaimed=false;
   for(unsigned j=0;j<owners.count;++j){auto w=owners.windows[j];DWORD pid=0;auto hw=keyWindow(w.hwnd);
    if(!IsWindowVisible(hw)||!GetWindowThreadProcessId(hw,&pid)||pid!=w.pid)continue;
    live[n++]=w.hwnd;if(w.hwnd==key)selfOwned=true;
   }
   unsigned claims=0;int empty=-1;LONG64 emptyValue=0;
   for(unsigned j=0;j<limit;++j){auto val=readClaim(&row.claims[j]);DWORD k=claimKey(val);
    if(!val||claimRevision(val)!=revision||(k!=key&&!GetWindowThreadProcessId(keyWindow(k),nullptr))){if(empty<0){empty=static_cast<int>(j);emptyValue=val;}continue;}
    bool owned=false;for(unsigned x=0;x<n;++x)if(live[x]==k){owned=true;break;}if(owned)continue;
    ++claims;if(k==key)selfClaimed=true;
   }
   MemoryBarrier();if(table->seq!=seq)continue;
   auto admission=mwm::startup::ownershipAdmission(n,claims,limit,selfOwned,selfClaimed,true);
   if(!reserve||admission!=A::Allowed||selfOwned||selfClaimed){result=admission;break;}
   if(empty<0)break;
   if(!exchangeClaim(&row.claims[empty],emptyValue,token))continue;
   MemoryBarrier();if(table->seq!=seq){exchangeClaim(&row.claims[empty],token,0);continue;}
   result=A::Allowed;break;
  }
 return result;
}
}
