#include "core.hpp"
#include "match_expression.hpp"
#include <cctype>
#include <climits>
#include <cwctype>
#include <chrono>
#include <string_view>
namespace mwm {
static void req(bool b,const char* s){if(!b)throw std::runtime_error(s);}
std::string get(const Fields& f,std::string_view k,const std::string& d){auto i=f.find(k);return i==f.end()?d:i->second;}
int num(const Fields& f,std::string_view k,int d){const auto it=f.find(k);if(it==f.end()||it->second.empty())return d;const auto& s=it->second;int x;int base=10;const char* p=s.data();if(s.size()>2&&s[0]=='0'&&(s[1]=='x'||s[1]=='X')){base=16;p+=2;}auto r=std::from_chars(p,s.data()+s.size(),x,base);return r.ec==std::errc{}&&r.ptr==s.data()+s.size()?x:d;}
std::vector<DesktopCommand> windowCommands(const Fields& f,const std::string& event){
 std::vector<DesktopCommand> commands;
 const int count=std::clamp(num(f,event+".count"),0,128);
 commands.reserve(count);
 for(int i=0;i<count;++i){
  const auto prefix=event+"."+std::to_string(i)+".";
  commands.push_back({num(f,prefix+"command",-1),num(f,prefix+"desktop",1)});
 }
 return commands;
}
void setWindowCommands(Fields& f,const std::string& event,const std::vector<DesktopCommand>& commands){
 const auto prefix=event+".";
 for(auto i=f.begin();i!=f.end();)if(i->first.starts_with(prefix))i=f.erase(i);else ++i;
 f[event+".count"]=std::to_string(std::min<size_t>(commands.size(),128));
 for(size_t i=0;i<commands.size()&&i<128;++i){
  const auto key=prefix+std::to_string(i)+".";
  f[key+"command"]=std::to_string(commands[i].kind);f[key+"desktop"]=std::to_string(commands[i].desktop);
 }
}
// UI metadata only; never used to determine matching priority.
uint64_t ruleCreatedAt(const Fields& f){auto it=f.find("mwmCreatedAt");if(it==f.end())return 0;const auto& s=it->second;uint64_t ms=0;auto r=std::from_chars(s.data(),s.data()+s.size(),ms);return r.ec==std::errc{}&&r.ptr==s.data()+s.size()?ms:0;}
void markRuleCreated(Fields& f){auto now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();f["mwmCreatedAt"]=std::to_string(std::max<int64_t>(1,now));}
bool validCustomIconName(std::string_view name){
 // StringFromGUID2 produces {xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}.
 if(name.size()!=42||name.front()!='{'||name[37]!='}'||name.substr(38)!=".ico")return false;
 for(size_t i=1;i<37;++i){
  const char c=name[i];
  if(i==9||i==14||i==19||i==24){if(c!='-')return false;}
  else if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')))return false;
 }
 return true;
}
Fields newRuleFields(const Fields& profileOptions){
 Fields rule={{"name","New rule"},{"caption",""},{"cmpcaption","0"},{"wndclss",""},{"cmpwndclss","0"},
              {"program",""},{"cmpprogram","0"},{"moveto","0"},{"movetomode","0"},{"x","0"},{"y","0"},
              {"sizeto","0"},{"sizetomode","0"},{"w","1000"},{"h","700"},{"stateto","0"},{"mwmEnabled","1"},
              {"mwmDeferStartupSize","0"},{"titlex","1"},{"titlextime","2000"},{"ignifex","1"},{"ignifexnum","1"},{"tretry","1"},{"tretrytime","100"}};
 constexpr std::string_view prefix="default.";
 for(const auto& [key,value]:profileOptions){
  if(key.starts_with(prefix)&&key!="default.mwmEnabled"&&key!="default.mwmSafetyBlocked"&&key!="default.ignnonmainmode"&&key!="default.ignnonmain")rule[key.substr(prefix.size())]=value;
 }
 return rule;
}
bool migrateAlwaysEnabledRules(Config& config,bool (*supported)(const Fields&)){
 if(num(config.options,"mwmAllRulesEnabled")||!supported)return false;
 for(auto& profile:config.profiles)for(auto& rule:profile.rules){
  if(num(rule,"mwmEnabled",1)||num(rule,"mwmSafetyBlocked")||num(rule,"mwmImported"))continue;
  auto candidate=rule;candidate["mwmEnabled"]="1";
  if(supported(candidate))rule["mwmEnabled"]="1";
 }
 config.options["mwmAllRulesEnabled"]="1";
 return true;
}
void applyCapturedRuleDefaults(const Profile& profile,Fields& rule){
 for(const char* field:{"ignifex","ignifexnum","tretry","tretrytime","mwmDeferStartupSize"}){
  if(auto option=profile.options.find(std::string("default.")+field);option!=profile.options.end())rule[field]=option->second;
 }
}
void removeLegacyRuleNumber(Fields& rule){
    const int stored=num(rule,"mwmRuleNumber");
    rule.erase("mwmRuleNumber");
    auto name=rule.find("name");
    if(name==rule.end())return;
    auto& label=name->second;
    const size_t digits=label.find_first_not_of("0123456789");
    if(digits==std::string::npos||digits<3||label[digits]!=' ')return;
    int number=0;
    std::from_chars(label.data(),label.data()+digits,number);
    if((stored>0&&stored==number)||(digits<=4&&label.front()=='0'&&number>0)){
        const size_t prefix=label.compare(digits,3," - ")==0?digits+3:digits+1;
        if(prefix<label.size())label.erase(0,prefix);
    }
}
// A one-time upgrade, independent of the old manual-order migration. Names
// intentionally entered after this upgrade must never be stripped on reload.
bool migrateUnnumberedRules(Config& c){
    if(num(c.options,"mwmUnnumberedNames"))return false;
    for(auto& profile:c.profiles){
        for(auto& rule:profile.rules)removeLegacyRuleNumber(rule);
        for(auto& rule:profile.templates)removeLegacyRuleNumber(rule);
        profile.options.erase("mwmLastRuleNumber");
        profile.options.erase("default.mwmRuleNumber");
    }
    c.options.erase("mwmRuleOrder");
    c.options["mwmUnnumberedNames"]="1";
    return true;
}
bool creationOrderLess(const std::vector<Fields>& rules,size_t a,size_t b,bool descending){auto x=ruleCreatedAt(rules[a]),y=ruleCreatedAt(rules[b]);if(x==y)return descending?a>b:a<b;return descending?x>y:x<y;}
std::string utf8(uint32_t c){std::string s;if(c<128)s+=(char)c;else if(c<2048){s+=(char)(192|(c>>6));s+=(char)(128|(c&63));}else if(c<65536){s+=(char)(224|(c>>12));s+=(char)(128|((c>>6)&63));s+=(char)(128|(c&63));}else{s+=(char)(240|(c>>18));s+=(char)(128|((c>>12)&63));s+=(char)(128|((c>>6)&63));s+=(char)(128|(c&63));}return s;}
// A retry is only a geometry correction, never another show/state/activation action.
Fields geometryRetryRule(Fields r){for(auto key:{"close","activate","clickthrough","orderto","desktopto","stateto"})r[key]="0";return r;}
std::wstring redactDiagnostic(std::wstring s){
 size_t pos=0;
 while((pos=s.find(L"://",pos))!=std::wstring::npos){
  size_t start=pos+3,end=s.find_first_of(L"/?# \t\r\n<>\"",start);if(end==std::wstring::npos)end=s.size();
  auto at=s.rfind(L'@',end==0?0:end-1);
  if(at!=std::wstring::npos&&at>=start&&at<end){s.replace(start,at-start,L"[redacted]");pos=start+10;}
  else pos=start;
 }
 return s;
}
std::string escapeMatchLiteral(std::string_view text){
 std::string out;out.reserve(text.size());
 for(char ch:text){out+=ch;if(ch=='|'||ch==',')out+=ch;}
 return out;
}
// Recover a literal executable path without interpreting a compound predicate
// as a path. Escaped commas are valid characters in Windows filenames.
std::optional<std::wstring> singleMatchLiteral(std::wstring_view text){
 std::wstring out;out.reserve(text.size());
 for(size_t i=0;i<text.size();++i){
  const auto ch=text[i];
  if(matching::separator(ch)){
   if(i+1==text.size()||text[i+1]!=ch)return std::nullopt;
   ++i;
  }
  out+=ch;
 }
 return out;
}
bool migrateMatchExpressions(Config& config){
 const bool oldPipes=!num(config.options,"mwmPipeAnd",0);
 const bool oldCommas=!num(config.options,"mwmCommaOr",0);
 if(!oldPipes&&!oldCommas)return false;
 const auto escape=[&](Fields& fields,const std::string& prefix){
  for(const char* key:{"caption","wndclss","program"}){
   auto it=fields.find(prefix+key);if(it==fields.end())continue;
   std::string value;value.reserve(it->second.size());
   for(char ch:it->second){value+=ch;if((oldPipes&&ch=='|')||(oldCommas&&ch==','))value+=ch;}
   it->second=std::move(value);
  }
 };
 for(auto& profile:config.profiles){
  for(auto& rule:profile.rules)escape(rule,"");
  for(auto& rule:profile.templates)escape(rule,"");
  escape(profile.options,"default.");
 }
 config.options["mwmPipeAnd"]="1";
 config.options["mwmCommaOr"]="1";
 return true;
}
static std::wstring lower(std::wstring_view text){std::wstring s(text);for(auto& c:s)c=(wchar_t)towlower(c);return s;}
CompiledTextPredicate compileTextPredicate(int mode,bool negate,std::wstring_view needle){
 CompiledTextPredicate out;
 out.mode=mode;out.negate=negate;
 if(!mode)return out;
 if(mode<1||mode>4){out.malformed=true;return out;}
 auto normalize=[mode](std::wstring term){
  if(mode==2)for(auto& ch:term)ch=static_cast<wchar_t>(towlower(ch));
  return term;
 };
 if(needle.find_first_of(L"|,")==std::wstring_view::npos){
  out.clauses.push_back({normalize(std::wstring(needle))});
  return out;
 }
 bool compound=false;
 for(size_t i=0;i<needle.size();++i)if(matching::separator(needle[i])){
  if(i+1<needle.size()&&needle[i+1]==needle[i])++i;
  else compound=true;
 }
 std::vector<std::wstring> currentAnd;
 size_t start=0;
 for(size_t i=0;;){
  if(i<needle.size()&&!matching::separator(needle[i])){++i;continue;}
  if(i+1<needle.size()&&needle[i+1]==needle[i]){i+=2;continue;}
  auto term=needle.substr(start,i-start);
  if(compound){
   term=matching::trim(term);
   if(term.empty()){out.malformed=true;out.clauses.clear();return out;}
  }
  std::wstring unescaped;unescaped.reserve(term.size());
  for(size_t j=0;j<term.size();++j){
   unescaped.push_back(term[j]);
   if(matching::separator(term[j])&&j+1<term.size()&&term[j+1]==term[j])++j;
  }
  currentAnd.push_back(normalize(std::move(unescaped)));
  if(i==needle.size()){
   out.clauses.push_back(std::move(currentAnd));
   break;
  }
  if(needle[i]==L','){
   out.clauses.push_back(std::move(currentAnd));
   currentAnd.clear();
  }
  start=++i;
 }
 return out;
}
bool matchCompiledText(const CompiledTextPredicate& pred,std::wstring_view value,std::wstring* loweredScratch){
 if(!pred.mode)return true;
 if(pred.malformed||pred.mode<1||pred.mode>4)return false;
 const auto equalI=[](wchar_t a,wchar_t b){return static_cast<wchar_t>(towlower(a))==static_cast<wchar_t>(towlower(b));};
 std::wstring localLowered;
 bool haveLowered=loweredScratch&&!loweredScratch->empty()&&loweredScratch->size()==value.size();
 auto ensureLowered=[&]()->std::wstring_view{
  if(loweredScratch){
   if(!haveLowered){
    loweredScratch->assign(value.begin(),value.end());
    for(auto& ch:*loweredScratch)ch=static_cast<wchar_t>(towlower(ch));
    haveLowered=true;
   }
   return *loweredScratch;
  }
  if(localLowered.size()!=value.size())localLowered=lower(value);
  return localLowered;
 };
 auto literal=[&](std::wstring_view term)->bool{
  switch(pred.mode){
   case 1:return value.size()==term.size()&&std::equal(term.begin(),term.end(),value.begin(),equalI);
   case 2:return term.empty()||(value.size()>=term.size()&&ensureLowered().find(term)!=std::wstring_view::npos);
   case 3:return value.size()>=term.size()&&std::equal(term.begin(),term.end(),value.begin(),equalI);
   case 4:return value.size()>=term.size()&&std::equal(term.begin(),term.end(),value.end()-term.size(),equalI);
   default:return false;
  }
 };
 bool any=false;
 for(const auto& clause:pred.clauses){
  bool all=true;
  for(const auto& term:clause){
   if(!literal(term)){all=false;break;}
  }
  if(all){any=true;break;}
 }
 return any!=pred.negate;
}
bool compareText(int mode,bool negate,const std::wstring& value,const std::wstring& needle){
 if(!mode)return true;
 if(mode<1||mode>4)return false;
 const auto equalI=[](wchar_t a,wchar_t b){return static_cast<wchar_t>(towlower(a))==static_cast<wchar_t>(towlower(b));};
 std::optional<std::wstring> loweredValue;
 const auto literal=[&](std::wstring_view term){
  switch(mode){
   case 1:return value.size()==term.size()&&std::equal(term.begin(),term.end(),value.begin(),equalI);
   case 2:{
    if(term.empty())return true;
    if(value.size()<term.size())return false;
    if(!loweredValue)loweredValue=lower(value);
    return loweredValue->find(lower(term))!=std::wstring::npos;
   }
   case 3:return value.size()>=term.size()&&std::equal(term.begin(),term.end(),value.begin(),equalI);
   case 4:return value.size()>=term.size()&&std::equal(term.begin(),term.end(),value.end()-term.size(),equalI);
   default:return false;
  }
 };
 std::wstring scratch;
 if(needle.find(L"||")!=std::wstring::npos||needle.find(L",,")!=std::wstring::npos)scratch.resize(needle.size());
 return matching::expression(mode,negate,needle,scratch.data(),scratch.size(),literal);
}
// Append directly to the writer's buffer. Preserve the existing byte format,
// including lower-case control escapes and indentation of empty collections.
static void appendQuoted(std::string& out,std::string_view text){
 constexpr char hex[]="0123456789abcdef";
 out+='"';
 size_t start=0;
 for(size_t i=0;i<text.size();++i){
  const auto c=static_cast<unsigned char>(text[i]);
  if(c>=32&&c!='"'&&c!='\\')continue;
  out.append(text.substr(start,i-start));
  if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
  else{out+='\\';out+=text[i];}
  start=i+1;
 }
 out.append(text.substr(start));out+='"';
}
static void appendObject(std::string& out,const Fields& fields,size_t depth){
 out+='{';
 bool first=true;
 for(const auto& [key,value]:fields){
  if(!first)out+=',';
  first=false;
  out+='\n';out.append(depth+2,' ');
  appendQuoted(out,key);out+=": ";appendQuoted(out,value);
 }
 if(!fields.empty()){out+='\n';out.append(depth,' ');}
 out+='}';
}
static void appendArray(std::string& out,const std::vector<Fields>& records){
 out+='[';
 for(size_t i=0;i<records.size();++i){
  if(i)out+=',';
  out+="\n      ";appendObject(out,records[i],6);
 }
 if(!records.empty())out+="\n    ";
 out+=']';
}
std::string encode(const Config& c){
 std::string out;
 out.reserve(4096);
 out="{\n  \"schemaVersion\": \"1\",\n  \"options\": ";
 appendObject(out,c.options,2);out+=",\n  \"profiles\": [";
 for(size_t i=0;i<c.profiles.size();++i){
  const auto& p=c.profiles[i];
  if(i)out+=',';
  out+="\n    {\n    \"options\": ";appendObject(out,p.options,4);
  out+=",\n    \"rules\": ";appendArray(out,p.rules);
  out+=",\n    \"templates\": ";appendArray(out,p.templates);
  out+=",\n    \"extra\": ";appendObject(out,p.extra,4);out+="\n    }";
 }
 out+="\n  ]\n}\n";return out;
}
struct J {char type=0;std::string s;std::map<std::string,J> o;std::vector<J> a;};
struct Parser{const std::string& s;size_t p=0;void ws(){while(p<s.size()&&std::isspace((unsigned char)s[p]))p++;}char peek(){ws();return p<s.size()?s[p]:0;}bool take(char c){if(peek()==c){p++;return true;}return false;}void eat(char c){req(take(c),"Invalid JSON punctuation");}uint32_t hex(){uint32_t x=0;for(int i=0;i<4;i++){req(p<s.size(),"Truncated escape");char c=s[p++];int v=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;req(v>=0,"Invalid escape");x=x*16+v;}return x;}std::string str(){eat('"');std::string r;while(p<s.size()){unsigned char c=s[p++];if(c=='"')return r;req(c>=32,"Control in JSON string");if(c!='\\'){r+=(char)c;continue;}req(p<s.size(),"Truncated escape");c=s[p++];switch(c){case '"':case '\\':case '/':r+=(char)c;break;case 'n':r+='\n';break;case 'r':r+='\r';break;case 't':r+='\t';break;case 'b':r+='\b';break;case 'f':r+='\f';break;case 'u':{auto x=hex();if(x>=0xd800&&x<=0xdbff){req(p+2<=s.size()&&s[p]=='\\'&&s[p+1]=='u',"Bad surrogate");p+=2;auto y=hex();req(y>=0xdc00&&y<=0xdfff,"Bad surrogate");x=0x10000+((x-0xd800)<<10)+(y-0xdc00);}req(!(x>=0xdc00&&x<=0xdfff),"Bad surrogate");r+=utf8(x);break;}default:throw std::runtime_error("Invalid JSON escape");}}throw std::runtime_error("Unclosed JSON string");}J val(int d=0){req(d<32,"JSON nesting limit");J j;j.type=peek();if(j.type=='"')j.s=str();else if(take('{')){if(!take('}')){do{auto k=str();eat(':');req(j.o.emplace(k,val(d+1)).second,"Duplicate JSON key");}while(take(','));eat('}');}}else if(take('[')){if(!take(']')){do{j.a.push_back(val(d+1));req(j.a.size()<100000,"JSON array limit");}while(take(','));eat(']');}}else throw std::runtime_error("Unsupported JSON value; settings use strings");return j;}};
static const J& member(const J& j,const char* k){req(j.type=='{',"Expected JSON object");auto i=j.o.find(k);req(i!=j.o.end(),"Missing settings member");return i->second;}
static Fields fields(const J& j){req(j.type=='{',"Expected settings object");Fields f;for(auto& [k,v]:j.o){req(v.type=='"',"Expected settings string");f[k]=v.s;}return f;}
static std::vector<Fields> array(const J& j){req(j.type=='[',"Expected settings array");std::vector<Fields> a;for(auto& v:j.a)a.push_back(fields(v));return a;}
// Strip fields written by older versions at the configuration boundary.
static bool removedMatchOptions(const Fields& rule){
 for(auto key:{"checkfullpath","matchxnum","ignxnum","ignsmall","ignlarge","ignrect","ignnonres","ignstate","cmdactive","cmdenable[8]"})
  if(num(rule,key))return true;
 for(auto field:{"sepan","sepor"}){
  const auto separator=get(rule,field);
  if(separator.empty())continue;
  const bool unicodeSeparator=std::any_of(separator.begin(),separator.end(),[](unsigned char value){return value>=0x80;});
  for(auto key:{"caption","wndclss","program"}){
   if(!num(rule,std::string("cmp")+key))continue;
   const auto text=get(rule,key);
   if(text.empty())continue;
   if(unicodeSeparator||std::search(text.begin(),text.end(),separator.begin(),separator.end(),
        [](unsigned char a,unsigned char b){return std::tolower(a)==std::tolower(b);})!=text.end())return true;
  }
 }
 return false;
}
static bool removedRuleField(std::string_view key){
 for(std::string_view field:{"sepan","sepor","checkfullpath","cmpfullpath","notfullpath","fullpath",
                            "matchxnum","matchxnumnum","matchxnumresetprf","matchxnumresetpid",
                            "ignxnum","ignxnumnum","ignxnumresetprf","ignxnumresetpid","ignsmall","ignsmallmode",
                            "ignsw","ignsh","ignlarge","ignlargemode","ignlw","ignlh","ignrect","ignrectmode",
                            "ignnonmain","ignnonmainmode","ignrectrc","ignnonres","ignnonresmode","ignstate","ignstatemode","cmdactive",
                            "assignonce","exclfromupdt","remviewmode","viewmode","iconsize","mwmSortCount",
                            "mouserelative",
                            "lockdesktop","transto","transval","mwmTransparencyPercent",
                            "tilecols","tilerows","lockar","keepar"})
  if(key==field)return true;
 return key.starts_with("cmdenable[")||key.starts_with("cmdtext[")||key.starts_with("mwmSort.");
}
static bool pruneRule(Fields& rule){
 const bool restricted=removedMatchOptions(rule)||(num(rule,"mwmImported")&&num(rule,"ignnonmain")&&num(rule,"ignnonmainmode"));
 const bool paused=restricted&&num(rule,"mwmEnabled",1);
 std::erase_if(rule,[](const auto& entry){return removedRuleField(entry.first);});
 if(restricted){
  rule["mwmEnabled"]="0";
  rule["mwmSafetyBlocked"]="1";
  if(get(rule,"mwmImported")=="1")rule["mwmImportPolicy"]="1";
 }
 return paused;
}
Config decode(const std::string& s,size_t* pausedRules){if(pausedRules)*pausedRules=0;req(s.size()<=32*1024*1024,"Settings too large");Parser p{s};if(s.rfind("\xef\xbb\xbf",0)==0)p.p=3;auto j=p.val();req(p.peek()==0&&p.p==s.size(),"Trailing JSON data");req(member(j,"schemaVersion").s=="1","Unsupported schema");Config c;c.options=fields(member(j,"options"));std::erase_if(c.options,[](const auto& entry){return entry.first.starts_with("hidden.");});auto& a=member(j,"profiles");req(a.type=='[',"Expected profiles array");for(auto& v:a.a){Profile q;q.options=fields(member(v,"options"));q.rules=array(member(v,"rules"));q.templates=array(member(v,"templates"));q.extra=fields(member(v,"extra"));
 for(auto& rule:q.rules)if(pruneRule(rule)&&pausedRules)++*pausedRules;
 for(auto& rule:q.templates)pruneRule(rule);
 std::erase_if(q.options,[](const auto& entry){
  std::string_view key=entry.first;
  return key.starts_with("default.")&&(key.substr(8)=="mwmEnabled"||key.substr(8)=="mwmSafetyBlocked"||removedRuleField(key.substr(8)));
 });
 c.profiles.push_back(std::move(q));}return c;}
int desktopIndex(const std::string& s){if(s.size()!=2)return -1;unsigned n=0;auto r=std::from_chars(s.data(),s.data()+s.size(),n,16);return r.ec==std::errc{}&&r.ptr==s.data()+s.size()&&n<254?static_cast<int>(n):-1;}
int ruleDesktopTarget(const Fields& f){
 if(!num(f,"desktopto")||num(f,"desktoptomode")<0||num(f,"desktoptomode")>1)return -1;
 const auto target=get(f,"desktop");
 return target==desktopPinAll?desktopPinTarget:desktopIndex(target);
}
std::string desktopCode(int i){if(i<0||i>=254)return {};const char* h="0123456789ABCDEF";return std::string{h[i>>4],h[i&15]};}
std::string importedPlacementBlocker(const Fields& f){
 if(get(f,"mwmImported")!="1")return "not an imported rule";
 if(get(f,"item","00")!="00")return "item="+get(f,"item")+" (group or unsupported record type)";
 auto n=[&](const char* k){return num(f,k);};
 auto issue=[&](const char* k){return std::string(k)+"="+get(f,k,"0");};
 if(n("close"))return "imported Close action requires review";
 if(n("imatchvdesk")&&get(f,"imatchvdeskidx")!="current"&&desktopIndex(get(f,"imatchvdeskidx"))<0)return "unknown desktop match ("+issue("imatchvdeskidx")+")";
 bool constrained=false;
 for(auto k:{"caption","wndclss","program"}){auto key=std::string("cmp")+k;auto mode=num(f,key,-1);if(!f.count(key))mode=0;if(mode<0||mode>2)return "unverified comparison ("+key+"="+get(f,key)+")";if(mode&&!get(f,k).empty())constrained=true;else if(mode&&(std::string(k)!="program"||num(f,std::string("not")+k)))return "empty active match ("+std::string(k)+")";}
 if(!constrained)return "no nonempty matching criterion";
 // Preserve compatibility checks for previously saved imported records.
 if(n("ignnonmain")&&n("ignnonmainmode"))return "unverified active filter ("+issue("ignnonmainmode")+")";
 auto coordinate=[&](const char* k){int v=num(f,k,INT_MAX);return v>=-100000&&v<=100000;};
 auto dimension=[&](const char* k){int v=num(f,k,INT_MAX);return v>0&&v<=32768;};
 if(ruleDesktopTarget(f)>=0||(n("moveto")&&n("movetomode")==0&&coordinate("x")&&coordinate("y"))||(n("sizeto")&&n("sizetomode")==0&&dimension("w")&&dimension("h"))||(n("stateto")&&n("statetomode")==0&&n("state")>=0&&n("state")<=2))return {};
 std::string reason="no verified active placement action";
 if(n("moveto"))reason+="; "+issue("movetomode")+", "+issue("x")+", "+issue("y");
 if(n("sizeto"))reason+="; "+issue("sizetomode")+", "+issue("w")+", "+issue("h");
 if(n("stateto"))reason+="; "+issue("statetomode")+", "+issue("state");
 if(n("desktopto"))reason+="; "+issue("desktoptomode")+", "+issue("desktop");
 return reason;
}
bool importedPlacementCompatible(const Fields& f){return importedPlacementBlocker(f).empty();}
bool deskRuleHasPlacement(const Fields& f){return num(f,"moveto")||num(f,"sizeto")||num(f,"stateto")||num(f,"desktopto")||num(f,"activate")||num(f,"close")||num(f,"orderto")||num(f,"clickthrough");}
bool deskRuleHasSelector(const Fields& f){for(auto k:{"caption","wndclss","program"})if(num(f,std::string("cmp")+k)&&!num(f,std::string("not")+k)&&!get(f,k).empty())return true;return false;}

}
