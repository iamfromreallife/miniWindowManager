#include "../src/icon_cache_content.hpp"
#include <cassert>
#include <chrono>
#include <iostream>
using namespace mwm;
using namespace mwm::icon_cache;
int main(){
    auto root=fs::temp_directory_path()/("mwm-icons-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup{fs::path root;~Cleanup(){std::error_code ec;fs::remove_all(root,ec);}} cleanup{root};
    fs::create_directories(root/"Custom");
    auto write=[&](const fs::path& name,const std::string& data){std::ofstream out(root/name,std::ios::binary|std::ios::trunc);out.write(data.data(),static_cast<std::streamsize>(data.size()));assert(out);};
    std::string data(33001,'\x01');data[16384]='\x00';auto different=data;different.back()='\x02';
    write("Brave.ico",data);write("ChatGPT (long-old-guid).ico",data);write("Gmail.ICO",data);write("Different.ico",different);write("Smaller.ico",data.substr(0,32000));
    write("empty.ico","");write("not-an-icon.txt",data);
    assert(identical(root/"Brave.ico",root/"Gmail.ICO"));
    assert(!identical(root/"Brave.ico",root/"Different.ico"));
    assert(!identical(root/"Brave.ico",root/"Smaller.ico"));
    assert(!identical(root/"empty.ico",root/"empty.ico"));
    assert(!identical(root/"Brave.ico",root/"missing.ico"));
    auto aliases=duplicates(root);assert(aliases.size()==2);
    assert(canonicalName(aliases,L"Gmail.ICO")==L"Brave.ico");
    assert(canonicalName(aliases,L"ChatGPT (long-old-guid).ico")==L"Brave.ico");
    assert(canonicalName(aliases,L"Different.ico")==L"Different.ico");
    write("Gmail.ICO",different);verifyAliases(root,aliases);assert(aliases.size()==1);
    const std::string custom1="{00000000-0000-0000-0000-000000000001}.ico",custom2="{00000000-0000-0000-0000-000000000002}.ico";
    auto c1=fs::path("Custom")/custom1,c2=fs::path("Custom")/custom2;
    write(c1,data);write(c2,data);write("Custom/keep-my-icon.ico",data);
    aliases=duplicates(root,true);assert(aliases.size()==1&&canonicalName(aliases,c2.wstring())==c1.wstring());
    Config config;config.profiles.resize(2);config.profiles[0].rules={{{"mwmCustomIcon",custom2},{"name","One"}}};
    config.profiles[1].rules={{{"mwmCustomIcon",custom2},{"name","Two"}}};
    config.profiles[0].templates={{{"mwmCustomIcon",custom2}}};config.profiles[1].options["default.mwmCustomIcon"]=custom2;
    auto draft=config;assert(remapCustomRefs(draft,aliases));assert(!remapCustomRefs(draft,aliases));
    assert(get(config.profiles[0].rules[0],"mwmCustomIcon")==custom2);
    assert(get(draft.profiles[0].rules[0],"name")=="One");
    unsigned references=0;visitCustomRefs(draft,[&](const auto& value){assert(value==custom1);++references;});assert(references==4);
    auto roundTrip=decode(encode(draft));references=0;visitCustomRefs(roundTrip,[&](const auto& value){assert(value==custom1);++references;});assert(references==4);
    aliases=duplicates(root);assert(canonicalName(aliases,L"Brave.ico")==L"Brave.ico");
    assert(canonicalName(aliases,L"ChatGPT (long-old-guid).ico")==L"Brave.ico");
    assert(remapCustomRefs(draft,aliases));references=0;visitCustomRefs(draft,[&](const auto& value){assert(value=="cache:Brave.ico");++references;});assert(references==4);
    assert(customRefPath("cache:Brave.ico")==fs::path("Brave.ico"));
    assert(customRefValue(fs::path("Brave.ico"))=="cache:Brave.ico");
    assert(!customRefPath("cache:../Brave.ico"));assert(!customRefPath("cache:C:\\Brave.ico"));
    assert(!customRefPath("cache:Custom/Brave.ico"));assert(!customRefPath("cache:Brave.exe"));
    roundTrip=decode(encode(draft));visitCustomRefs(roundTrip,[&](const auto& value){assert(value=="cache:Brave.ico");});
    assert(!aliases.contains((fs::path("Custom")/"keep-my-icon.ico").wstring()));
    for(const auto& [duplicate,canonical]:aliases){assert(identical(root/duplicate,root/canonical));assert(fs::remove(root/duplicate));}
    assert(fs::exists(root/"Brave.ico"));assert(!fs::exists(root/c1));assert(!fs::exists(root/c2));assert(duplicates(root).empty());
    assert(fs::exists(root/"Custom/keep-my-icon.ico"));assert(fs::exists(root/"Smaller.ico"));
    // Regression: a second rule must find the existing ICO before any suffix is allocated.
    std::vector<std::uint8_t> bytes(data.begin(),data.end());
    assert(identicalBytes(root/"Brave.ico",bytes));
    assert(!identicalBytes(root/"Different.ico",bytes));
    assert(!identicalBytes(root/"Smaller.ico",bytes));
    assert(findIdentical(root,bytes)==fs::path("Brave.ico"));
    write("Brave (2).ico",data);write("Brave (3).ico",data);
    assert(findIdentical(root,bytes)==fs::path("Brave.ico"));
    auto numbered=duplicates(root);assert(numbered.size()==2);
    assert(canonicalName(numbered,L"Brave (2).ico")==L"Brave.ico");
    assert(canonicalName(numbered,L"Brave (3).ico")==L"Brave.ico");
    for(const auto& [duplicate,canonical]:numbered){assert(identical(root/duplicate,root/canonical));assert(fs::remove(root/duplicate));}
    for(int rule=0;rule<100;++rule)assert(findIdentical(root,bytes)==fs::path("Brave.ico"));
    assert(!fs::exists(root/"Brave (2).ico"));assert(duplicates(root).empty());
    bytes.back()=3;assert(!findIdentical(root,bytes));
    // Numbered cache variants must collapse even when their bytes differ.
    write("Audacity.ico",data);write("Audacity (2).ico",different);
    write("Audacity (10).ico",data.substr(0,32000));
    write("Orphan (2).ico",different);write("Orphan (3).ico",data);
    write("Legitimate (x86).ico",different);
    assert(numberedOriginal(fs::path("Audacity (2) (3).ICO"))==fs::path("Audacity.ico"));
    assert(!numberedOriginal(fs::path("Legitimate (x86).ico")));
    assert(automaticName(L"Audacity (2)")==L"Audacity.ico");
    auto usable=[](const fs::path& path){return fingerprint(path).has_value();};
    auto publish=[](const fs::path& a,const fs::path& b){std::error_code ec;return fs::copy_file(a,b,fs::copy_options::none,ec)&&!ec;};
    auto legacy=numberedAliases(root,usable,publish);
    assert(legacy.size()==4);
    assert(canonicalName(legacy,L"Audacity (2).ico")==L"Audacity.ico");
    assert(canonicalName(legacy,L"Audacity (10).ico")==L"Audacity.ico");
    assert(!identical(root/"Audacity.ico",root/"Audacity (2).ico"));
    assert(identical(root/"Orphan.ico",root/"Orphan (2).ico"));
    Config migration;migration.profiles.resize(2);
    migration.profiles[0].rules={{{"mwmCustomIcon","cache:Audacity (2).ico"}}};
    migration.profiles[1].rules={{{"mwmCustomIcon","cache:Orphan (3).ico"}}};
    migration.profiles[1].options["default.mwmCustomIcon"]="cache:Audacity (10).ico";
    assert(remapCustomRefs(migration,legacy));
    auto restored=decode(encode(migration));
    assert(get(restored.profiles[0].rules[0],"mwmCustomIcon")=="cache:Audacity.ico");
    assert(get(restored.profiles[1].rules[0],"mwmCustomIcon")=="cache:Orphan.ico");
    assert(get(restored.profiles[1].options,"default.mwmCustomIcon")=="cache:Audacity.ico");
    std::vector<IndexRecord> index{{"rule1","Audacity (2).ico","a.exe"},{"rule2","Orphan (3).ico","b.exe"},{"rule3","Audacity.ico","a.exe"}};
    std::istringstream input(writeIndex(index));std::vector<IndexRecord> parsed;
    assert(readIndex(input,parsed)&&parsed.size()==3&&parsed[1].file=="Orphan (3).ico");
    std::istringstream bad("MWM_ICON_CACHE_2\n\"id\" \"file\"");assert(!readIndex(bad,parsed)&&parsed.size()==3);
    for(auto& record:parsed)record.file=fs::path(canonicalName(legacy,fs::path(record.file).wstring())).string();
    std::istringstream saved(writeIndex(parsed));assert(readIndex(saved,index)&&index[0].file=="Audacity.ico"&&index[1].file=="Orphan.ico"&&index[2].file=="Audacity.ico");
    for(const auto& [duplicate,canonical]:legacy){assert(usable(root/canonical));assert(fs::remove(root/duplicate));}
    assert(numberedAliases(root,usable,publish).empty());
    assert(fs::exists(root/"Legitimate (x86).ico"));
    write("Unpublished (2).ico",data);
    assert(numberedAliases(root,usable,[](const auto&,const auto&){return false;}).empty());
    assert(fs::exists(root/"Unpublished (2).ico"));
    std::cout<<"Icon cache byte equality, stable canonical selection, cross-profile custom reference migration and cleanup passed.\n";
}
