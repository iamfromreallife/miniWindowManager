#include "../src/core.hpp"
#include "../src/rounded_aa.hpp"
#include "../src/check_aa.hpp"
#include <cassert>
#include <random>
#include <iostream>
#include <cwctype>
#include <clocale>
using namespace mwm;
static std::wstring fold(std::wstring v){for(auto& c:v)c=(wchar_t)towlower(c);return v;}
static bool oldCompare(int m,bool neg,const std::wstring& value,const std::wstring& needle){if(!m)return true;const auto text=fold(value),term=fold(needle);bool matched;switch(m){case 1:matched=text==term;break;case 2:matched=text.find(term)!=std::wstring::npos;break;case 3:matched=text.starts_with(term);break;case 4:matched=text.ends_with(term);break;default:return false;}return matched!=neg;}
static int oldNum(const Fields& f,const std::string& k,int d){auto s=get(f,k);if(s.empty())return d;int x;int base=10;const char* p=s.data();if(s.size()>2&&s[0]=='0'&&(s[1]=='x'||s[1]=='X')){base=16;p+=2;}auto r=std::from_chars(p,s.data()+s.size(),x,base);return r.ec==std::errc{}&&r.ptr==s.data()+s.size()?x:d;}
static void retiredActionFields(){
 Config cfg;cfg.profiles.resize(1);auto& p=cfg.profiles[0];
 Fields rule{{"mwmEnabled","1"},{"moveto","1"},{"offmode","4"},{"offx","-25"},{"offy","50"},{"tilecols","7"},{"tilerows","2"},{"sizeto","1"},{"w","844"},{"h","781"},{"locksize","1"},{"lockar","1"},{"keepar","1"}};
 p.rules.push_back(rule);p.templates.push_back(rule);
 for(auto key:{"tilecols","tilerows","lockar","keepar","offx","offy","locksize"})p.options[std::string("default.")+key]=get(rule,key);
 size_t paused=999;auto restored=decode(encode(cfg),&paused);assert(paused==0);
 auto& profile=restored.profiles[0];
 for(auto key:{"tilecols","tilerows","lockar","keepar"}){
  assert(!profile.rules[0].contains(key));assert(!profile.templates[0].contains(key));assert(!profile.options.contains(std::string("default.")+key));
 }
 for(auto key:{"mwmEnabled","moveto","offmode","offx","offy","sizeto","w","h","locksize"}){
  assert(get(profile.rules[0],key)==get(rule,key));assert(get(profile.templates[0],key)==get(rule,key));
 }
 auto defaults=newRuleFields(profile.options);assert(num(defaults,"offx")==-25&&num(defaults,"offy")==50&&num(defaults,"locksize")==1);
 for(auto key:{"tilecols","tilerows","lockar","keepar"})assert(!defaults.contains(key));
 assert(encode(decode(encode(restored)))==encode(restored));
 std::cout<<"Retired action settings migration: PASS\n";
}
static void andExpressions(){
 assert(compareText(2,false,L"LOL - Music",L"Lol | Music"));
 assert(compareText(2,false,L"music - lol",L"Lol|Music"));
 assert(!compareText(2,false,L"Lol",L"Lol | Music"));
 assert(!compareText(2,false,L"Music",L"Lol | Music"));
 assert(!compareText(2,false,L"Other",L"Lol | Music"));
 assert(compareText(2,false,L"a b c",L"C | a | B"));
 assert(compareText(2,false,L"WinUIDesktopWin32WindowClass",L"winui | WindowClass"));
 assert(compareText(2,false,L"C:\\Apps\\miniDownloader.exe",L"Apps | miniDownloader.exe"));
 assert(compareText(2,true,L"Lol",L"Lol | Music"));
 assert(!compareText(2,true,L"lol music",L"Lol | Music"));
 assert(!compareText(1,false,L"Lol Music",L"Lol | Music"));
 assert(compareText(1,false,L"Lol",L"Lol | LOL"));
 assert(compareText(3,false,L"Music Player",L"Mu | Music"));
 assert(!compareText(3,false,L"Music Player",L"Music | Player"));
 assert(compareText(4,false,L"Music Player",L"ayer | Player"));
 for(auto malformed:{L"|",L"A |",L"| A",L"A |  | B",L"Missing | "})for(bool negate:{false,true})
  assert(!compareText(2,negate,L"A B",malformed));
 assert(compareText(0,true,L"anything",L"A |"));
 assert(!compareText(5,true,L"a b",L"A | B"));
 assert(compareText(1,false,L" A | B ",L" A || B "));
 assert(compareText(2,false,L"A | B - Music",L"A || B | Music"));
 assert(compareText(1,false,L"||",L"||||"));
 assert(compareText(2,false,L"  a b",L"a \t| b"));
 // The old application treated every pipe literally. Preserve those values
 // once, including defaults and templates; new expressions survive reloads.
 Config cfg;cfg.profiles.resize(2);
 for(auto& profile:cfg.profiles){
  Fields f{{"caption","A | B"},{"wndclss","C||D"},{"program","app.exe"},{"name","A | B"}};
  profile.rules.push_back(f);profile.templates.push_back(f);profile.options["default.caption"]="A|B";
 }
 assert(migrateMatchExpressions(cfg));
 for(auto& profile:cfg.profiles){
  for(const auto* fields:{&profile.rules[0],&profile.templates[0]}){
   assert(get(*fields,"caption")=="A || B"&&get(*fields,"wndclss")=="C||||D");
   assert(get(*fields,"name")=="A | B"&&get(*fields,"program")=="app.exe");
  }
  assert(get(profile.options,"default.caption")=="A||B");
 }
 cfg.profiles[0].rules[0]["caption"]="Lol | Music";
 auto restored=decode(encode(cfg));assert(!migrateMatchExpressions(restored));
 assert(get(restored.profiles[0].rules[0],"caption")=="Lol | Music");
 assert(escapeMatchLiteral("a|b||c")=="a||b||||c");
 std::mt19937 rng(89);unsigned checked=0;
 const std::wstring alphabet=L"aAbB xX";
 auto randomText=[&]{std::wstring text;for(unsigned n=rng()%24;n;--n)text+=alphabet[rng()%alphabet.size()];return text;};
 for(int i=0;i<2000;++i){auto value=randomText();auto a=randomText(),b=randomText();
  if(a.find_first_not_of(L' ')==std::wstring::npos)a=L"a";
  if(b.find_first_not_of(L' ')==std::wstring::npos)b=L"b";
  auto trim=[](std::wstring text){auto start=text.find_first_not_of(L' ');auto end=text.find_last_not_of(L' ');return text.substr(start,end-start+1);};
  for(int mode=1;mode<=4;++mode)for(bool neg:{false,true}){
   const bool expected=(oldCompare(mode,false,value,trim(a))&&oldCompare(mode,false,value,trim(b)))!=neg;
   assert(compareText(mode,neg,value,a+L" | "+b)==expected);++checked;
  }
 }
 std::cout<<checked<<" AND expression equivalence cases; literals and migration: PASS\n";
}
static void orExpressions(){
 for(auto value:{L"lol",L"music",L"LOL Music"})assert(compareText(2,false,value,L"lol, music"));
 assert(!compareText(2,false,L"Radio",L"lol, music"));
 assert(compareText(2,false,L"Radio",L"lol | music, Radio"));
 assert(compareText(2,false,L"lol music",L"lol | music, Radio"));
 assert(!compareText(2,false,L"lol",L"lol | music, Radio"));
 assert(compareText(2,false,L"lol",L"lol, music | radio"));
 assert(!compareText(2,false,L"music",L"lol, music | radio"));
 assert(compareText(2,true,L"other",L"lol, music"));
 assert(!compareText(2,true,L"music",L"lol, music"));
 assert(compareText(1,false,L"Music",L"lol, music"));
 assert(compareText(3,false,L"Music Player",L"lol, music"));
 assert(compareText(4,false,L"Play Music",L"lol, music"));
 assert(compareText(1,false,L" a,b ",L" a,,b "));
 assert(compareText(1,false,L",,",L",,,,"));
 assert(compareText(2,false,L"A, B | C",L"A,, B || C, Music"));
 for(auto bad:{L",",L", a",L"a,",L"a, , b",L"a | , b",L"a, b |",L"a, | b"})for(bool neg:{false,true})
  assert(!compareText(2,neg,L"a b",bad));
 assert(escapeMatchLiteral("a,b||c,,d")=="a,,b||||c,,,,d");
 assert(singleMatchLiteral(L"C:\\Apps\\a,,b.exe")==L"C:\\Apps\\a,b.exe");
 assert(singleMatchLiteral(L"a||b,,c")==L"a|b,c");
 assert(!singleMatchLiteral(L"a,b")&&!singleMatchLiteral(L"a|b"));
 Config cfg;cfg.options["mwmPipeAnd"]="1";cfg.profiles.resize(2);
 for(auto& profile:cfg.profiles){
  Fields f{{"caption","a | b,c"},{"wndclss","a||b,c"},{"program","C:\\Apps\\a,b.exe"},{"name","a,b"}};
  profile.rules.push_back(f);profile.templates.push_back(f);profile.options["default.caption"]="a,,b | c";
 }
 assert(migrateMatchExpressions(cfg));
 for(auto& profile:cfg.profiles){
  for(const auto* fields:{&profile.rules[0],&profile.templates[0]}){
   assert(get(*fields,"caption")=="a | b,,c"&&get(*fields,"wndclss")=="a||b,,c");
   assert(get(*fields,"program")=="C:\\Apps\\a,,b.exe"&&get(*fields,"name")=="a,b");
  }
  assert(get(profile.options,"default.caption")=="a,,,,b | c");
 }
 cfg.profiles[0].rules[0]["caption"]="a,b | c";
 auto restored=decode(encode(cfg));assert(!migrateMatchExpressions(restored));
 assert(get(restored.profiles[0].rules[0],"caption")=="a,b | c");
 Config legacy;legacy.profiles.resize(1);legacy.profiles[0].rules.push_back({{"caption","a|b,c"}});
 assert(migrateMatchExpressions(legacy));assert(get(legacy.profiles[0].rules[0],"caption")=="a||b,,c");
 std::mt19937 rng(90);unsigned checked=0;const std::wstring alphabet=L"aAbB xX";
 auto randomText=[&]{std::wstring text;for(unsigned n=rng()%24;n;--n)text+=alphabet[rng()%alphabet.size()];return text;};
 auto term=[&]{auto text=randomText();const auto first=text.find_first_not_of(L' ');if(first==std::wstring::npos)return std::wstring(L"a");return text.substr(first,text.find_last_not_of(L' ')-first+1);};
 for(int i=0;i<2000;++i){auto value=randomText(),a=term(),b=term(),c=term();
  for(int mode=1;mode<=4;++mode)for(bool neg:{false,true}){
   bool x=oldCompare(mode,false,value,a),y=oldCompare(mode,false,value,b),z=oldCompare(mode,false,value,c);
   assert(compareText(mode,neg,value,a+L", "+b)==((x||y)!=neg));
   assert(compareText(mode,neg,value,a+L" | "+b+L", "+c)==(((x&&y)||z)!=neg));
   assert(compareText(mode,neg,value,a+L", "+b+L" | "+c)==((x||(y&&z))!=neg));
   checked+=3;
  }
 }
 std::cout<<checked<<" OR and mixed-expression checks; escapes and migration: PASS\n";
}
int main(){retiredActionFields();andExpressions();orExpressions();std::setlocale(LC_CTYPE,"");std::mt19937 rnd(0x144);const std::wstring chars=L"AaBbCcXxYyZz_ -123áÁçÇéÉΩωЖжßẞİiIı";auto text=[&]{std::wstring s;for(unsigned i=rnd()%80;i>0;--i)s+=chars[rnd()%chars.size()];return s;};unsigned cases=0;for(int i=0;i<10000;++i){auto a=text();auto b=(i%3==0)?a.substr(a.empty()?0:rnd()%a.size(),rnd()%80):text();if(i%7==0)a.push_back(0);std::wstring scratch;for(int m=-1;m<=6;++m)for(bool n:{false,true}){const bool expected=oldCompare(m,n,a,b);assert(compareText(m,n,a,b)==expected);const auto compiled=compileTextPredicate(m,n,b);assert(matchCompiledText(compiled,a,&scratch)==expected);++cases;}}
 for(auto expr:{L"Lol | Music, Radio",L"A || B | C,, D",L"|",L"a, , b",L"  exact  "}){
  for(auto sample:{L"lol music",L"Radio",L"A | B and C, D",L"  exact  ",L"other"}){
   for(int m=0;m<=5;++m)for(bool n:{false,true}){
    std::wstring scratch;
    assert(matchCompiledText(compileTextPredicate(m,n,expr),sample,&scratch)==compareText(m,n,sample,expr));
   }
  }
 }
 Fields f;for(auto val:{"","0","42","-22","+5","0x10","0Xff","0x","0x-12"," 42","42 ","2147483647","-2147483648","2147483648","-2147483649","nan","1.2"}){f["field"]=val;for(int d:{-999,0,999})assert(num(f,"field",d)==oldNum(f,"field",d));}assert(num(f,"missing",42)==42);assert(num(f,std::string_view("field"),7)==7);Config cfg;cfg.profiles.resize(1);cfg.profiles[0].rules.push_back(f);auto j=encode(cfg);assert(encode(decode(j))==j);std::vector<DesktopCommand> cmds{{1,4},{0,1},{2,1}};setWindowCommands(f,"onopen",cmds);assert(windowCommands(f,"onopen")==cmds);for(int rad=1;rad<=32;++rad){rounded_aa::Mask m{};rounded_aa::make_mask(m,rad,1);for(int i=0;i<rad*rad;++i){assert(m.inner[i]<=m.outer[i]);assert(m.outer[i]<=64);}}for(int size:{12,15,18,23,30,45,60}){unsigned total=0;for(int y=0;y<size;++y)for(int x=0;x<size;++x){int c=check_aa::coverage(x,y,size);assert(c>=0&&c<=64);total+=c;}assert(total>0);}std::cout<<cases<<" matching equivalence cases; numeric parsing, JSON, command round-trip, corner and checkmark bounds: PASS\n";}
