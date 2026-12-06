#include "win.hpp"
#include "rule_icons.hpp"
#include "icon_cache_names.hpp"
#include "icon_cache_content.hpp"
#include <shlobj.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <system_error>

namespace mwm {
namespace {
bool isFile(const std::filesystem::path& path){
    const DWORD attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring resolve(std::wstring source){
    if(source.size()>1&&source.front()==L'"'&&source.back()==L'"')source=source.substr(1,source.size()-2);
    wchar_t buffer[32768];
    if(const DWORD size=ExpandEnvironmentStringsW(source.c_str(),buffer,ARRAYSIZE(buffer));size&&size<=ARRAYSIZE(buffer))
        source=buffer;
    std::filesystem::path path(source);
    if(_wcsicmp(path.extension().c_str(),L".exe")!=0)return {};
    if(path.is_absolute())return isFile(path)?path.wstring():std::wstring{};
    const auto name=path.filename();
    if(path.has_parent_path()){
        for(const auto* root:{L"ProgramFiles",L"ProgramFiles(x86)",L"LocalAppData",L"AppData"}){
            const DWORD size=GetEnvironmentVariableW(root,buffer,ARRAYSIZE(buffer));
            if(!size||size>=ARRAYSIZE(buffer))continue;
            auto candidate=std::filesystem::path(buffer)/path;
            if(isFile(candidate))return candidate.wstring();
        }
    }
    const auto key=L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\"+name.wstring();
    for(auto hive:{HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE}){
        DWORD bytes=sizeof buffer;
        if(RegGetValueW(hive,key.c_str(),nullptr,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,buffer,&bytes)==ERROR_SUCCESS&&isFile(buffer))
            return buffer;
    }
    const auto found=SearchPathW(nullptr,name.c_str(),nullptr,ARRAYSIZE(buffer),buffer,nullptr);
    if(found&&found<ARRAYSIZE(buffer)&&isFile(buffer))return buffer;
    return {};
}
// Compare using the Windows ordinal case-insensitive rules for cache paths.
struct CacheNameLess {
    bool operator()(const std::wstring& a,const std::wstring& b) const {
        const int result=CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE);
        return result?result==CSTR_LESS_THAN:a<b;
    }
};
// The index may refer to a shared automatic ICO or an immutable Custom ICO.
// Never accept an absolute path, traversal or a nested arbitrary filename.
bool validCachePath(const std::wstring& name){
    const std::filesystem::path path(name);
    if(name.empty()||path.has_root_path()||!icon_cache::icoExtension(path))return false;
    if(path.filename()==path)return name.find_first_of(L"/:\\") == std::wstring::npos;
    return path.parent_path()==std::filesystem::path(L"Custom")&&validCustomIconName(narrow(path.filename().wstring()));
}
HICON windowIcon(const RuleIconSource& source){
    DWORD pid{};
    if(!source.window||!GetWindowThreadProcessId(source.window,&pid)||pid!=source.pid)return nullptr;
    for(WPARAM size:{ICON_BIG,ICON_SMALL2,ICON_SMALL}){
        DWORD_PTR icon{};
        if(SendMessageTimeoutW(source.window,WM_GETICON,size,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,60,&icon)&&icon){
            if(auto copy=CopyIcon(reinterpret_cast<HICON>(icon)))return copy;
        }
    }
    for(int index:{GCLP_HICON,GCLP_HICONSM})
        if(auto icon=reinterpret_cast<HICON>(GetClassLongPtrW(source.window,index)))if(auto copy=CopyIcon(icon))return copy;
    return nullptr;
}
struct Pixels { int width{},height{};std::vector<uint32_t> data; };
HBITMAP dib(int width,int height,void** data){
 BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
 return CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,data,nullptr,0);
}
Pixels iconPixels(HICON icon){
 ICONINFO info{};Pixels result;
 if(!GetIconInfo(icon,&info))return result;
 BITMAP dimensions{};GetObjectW(info.hbmColor?info.hbmColor:info.hbmMask,sizeof dimensions,&dimensions);
 result.width=dimensions.bmWidth;result.height=info.hbmColor?dimensions.bmHeight:dimensions.bmHeight/2;
 if(info.hbmColor)DeleteObject(info.hbmColor);if(info.hbmMask)DeleteObject(info.hbmMask);
 if(result.width<=0||result.height<=0||result.width>512||result.height>512)return {};
 void* data{};auto bitmap=dib(result.width,result.height,&data);if(!bitmap)return {};
 const auto dc=CreateCompatibleDC(nullptr);auto old=SelectObject(dc,bitmap);
 const size_t count=static_cast<size_t>(result.width)*result.height;
 memset(data,0,count*4);DrawIconEx(dc,0,0,icon,result.width,result.height,0,nullptr,DI_NORMAL);
 result.data.assign(static_cast<uint32_t*>(data),static_cast<uint32_t*>(data)+count);
 const bool alpha=std::any_of(result.data.begin(),result.data.end(),[](uint32_t pixel){return (pixel>>24)!=0;});
 if(!alpha){
  memset(data,255,count*4);DrawIconEx(dc,0,0,icon,result.width,result.height,0,nullptr,DI_MASK);
  for(size_t i=0;i<count;++i)result.data[i]=(static_cast<uint32_t*>(data)[i]&0xffffff)?0:(result.data[i]|0xff000000);
 }
 SelectObject(dc,old);DeleteDC(dc);DeleteObject(bitmap);return result;
}
HBITMAP scaledIcon(HICON icon,int size){
 const auto source=iconPixels(icon);if(source.data.empty())return nullptr;
 void* bytes{};auto bitmap=dib(size,size,&bytes);if(!bitmap)return nullptr;
 auto output=static_cast<uint32_t*>(bytes);
 // Area sampling in premultiplied alpha avoids dark fringes around transparent edges.
 for(int y=0;y<size;++y)for(int x=0;x<size;++x){
  const double left=double(x)*source.width/size,right=double(x+1)*source.width/size;
  const double top=double(y)*source.height/size,bottom=double(y+1)*source.height/size;
  double channels[4]{},weight=0;
  for(int sy=static_cast<int>(top);sy<bottom&&sy<source.height;++sy)for(int sx=static_cast<int>(left);sx<right&&sx<source.width;++sx){
   const double area=(std::min(right,double(sx+1))-std::max(left,double(sx)))*(std::min(bottom,double(sy+1))-std::max(top,double(sy)));
   const auto pixel=source.data[static_cast<size_t>(sy)*source.width+sx];weight+=area;
   for(int c=0;c<4;++c)channels[c]+=((pixel>>(c*8))&255)*area;
  }
  uint32_t pixel=0;for(int c=0;c<4;++c)pixel|=static_cast<uint32_t>(std::clamp(channels[c]/weight+0.5,0.0,255.0))<<(c*8);
  output[static_cast<size_t>(y)*size+x]=pixel;
 }
 return bitmap;
}
std::vector<uint8_t> encodeIcon(HICON icon){
 const auto pixels=iconPixels(icon);if(pixels.data.empty()||pixels.width>256||pixels.height>256)return {};
 const int maskStride=((pixels.width+31)/32)*4;
 const uint32_t imageSize=40+pixels.width*pixels.height*4+maskStride*pixels.height;
 std::vector<uint8_t> bytes;
 auto word=[&](uint16_t value){bytes.push_back(static_cast<uint8_t>(value));bytes.push_back(static_cast<uint8_t>(value>>8));};
 auto dword=[&](uint32_t value){word(static_cast<uint16_t>(value));word(static_cast<uint16_t>(value>>16));};
 word(0);word(1);word(1);bytes.push_back(static_cast<uint8_t>(pixels.width));bytes.push_back(static_cast<uint8_t>(pixels.height));word(0);word(1);word(32);dword(imageSize);dword(22);
 dword(40);dword(pixels.width);dword(pixels.height*2);word(1);word(32);dword(BI_RGB);dword(imageSize-40);dword(0);dword(0);dword(0);dword(0);
 for(int y=pixels.height-1;y>=0;--y)for(int x=0;x<pixels.width;++x){
  const auto pixel=pixels.data[static_cast<size_t>(y)*pixels.width+x];const auto alpha=pixel>>24;
  for(int c=0;c<3;++c)bytes.push_back(static_cast<uint8_t>(alpha?std::min(255u,(((pixel>>(c*8))&255)*255+alpha/2)/alpha):0));
  bytes.push_back(static_cast<uint8_t>(alpha));
 }
 for(int y=pixels.height-1;y>=0;--y)for(int b=0;b<maskStride;++b){
  uint8_t mask=0;for(int bit=0;bit<8;++bit){const int x=b*8+bit;if(x<pixels.width&&!(pixels.data[static_cast<size_t>(y)*pixels.width+x]>>24))mask|=static_cast<uint8_t>(128>>bit);}bytes.push_back(mask);
 }
 return bytes;
}
bool writeIcon(const std::vector<uint8_t>& bytes,const std::filesystem::path& path){
 if(bytes.empty())return false;
 // Publish a new immutable file, never overwrite a shared icon.
 auto tmp=path;tmp+=L".new";
 HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
 if(f==INVALID_HANDLE_VALUE)return false;
 DWORD written{};const auto length=static_cast<DWORD>(bytes.size());
 bool ok=WriteFile(f,bytes.data(),length,&written,nullptr)&&written==length&&FlushFileBuffers(f);
 CloseHandle(f);
 if(ok)ok=MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH)!=FALSE;
 if(!ok)DeleteFileW(tmp.c_str());return ok;
}
bool usableIcon(const std::filesystem::path& path){
    std::error_code ec;
    if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(path,ec))||ec)return false;
    auto icon=static_cast<HICON>(LoadImageW(nullptr,path.c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE));
    if(!icon)return false;DestroyIcon(icon);return true;
}
bool publishOriginal(const std::filesystem::path& source,const std::filesystem::path& dest){
    std::error_code ec;const auto size=std::filesystem::file_size(source,ec);
    if(ec||!size||size>32u*1024u*1024u)return false;
    std::ifstream in(source,std::ios::binary);if(!in)return false;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if(!in.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()))||in.peek()!=std::char_traits<char>::eof()||in.bad())return false;
    return writeIcon(bytes,dest);
}
}

struct RuleIcons::State {
    struct Entry {
        RuleIconSource source;
        std::wstring diskFile;
        HICON icon{};
        std::map<int,HBITMAP> rendered;
        bool dirty=true;
    };
    std::mutex lock;
    std::condition_variable idle;
    std::map<std::wstring,Entry> entries;
    std::map<std::wstring,std::pair<std::wstring,std::wstring>> stored;
    std::filesystem::path directory;
    HWND window{};
    UINT message{};
    bool started{},cleanup{true},startupCleanup{true};
    std::set<std::wstring,CacheNameLess> protectedCustom;
    uint64_t revision{};

    ~State(){for(const auto& [id,entry]:entries){if(entry.icon)DestroyIcon(entry.icon);for(const auto& [size,bitmap]:entry.rendered)DeleteObject(bitmap);}}
    void start(const std::shared_ptr<State>& self){
        if(started||!window)return;
        auto context=std::make_unique<std::shared_ptr<State>>(self);
        if(TrySubmitThreadpoolCallback(load,context.get(),nullptr)){context.release();started=true;}
    }
    static void CALLBACK load(PTP_CALLBACK_INSTANCE,void* context){
        std::unique_ptr<std::shared_ptr<State>> holder(static_cast<std::shared_ptr<State>*>(context));
        auto& self=**holder;
        const HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        for(;;){
            RuleIconSource source;
            std::wstring diskFile;
            HICON icon{};
            bool observe=false,cached=false;
            uint64_t revision{};
            {
                std::unique_lock guard(self.lock);
                if(!self.window)break;
                auto next=std::find_if(self.entries.begin(),self.entries.end(),[](const auto& pair){return pair.second.dirty;});
                if(self.startupCleanup||next==self.entries.end()){
                    if(self.cleanup){
                        // Hash and compare in the worker without blocking UI painting.
                        // Rule changes do not invalidate file aliases: after reacquiring
                        // the lock, commit against the current entries and protected refs.
                        guard.unlock();
                        icon_cache::Aliases<CacheNameLess> aliases;
                        try{aliases=icon_cache::duplicates<CacheNameLess>(self.directory);}catch(...){ }
                        guard.lock();
                        if(!self.window)break;
                        self.startupCleanup=false;
                        try{icon_cache::verifyAliases(self.directory,aliases);}catch(...){aliases.clear();}
                        std::set<std::wstring,CacheNameLess> retained=self.protectedCustom;
                        std::ostringstream index;index<<"MWM_ICON_CACHE_2\n";
                        decltype(self.stored) committed;
                        for(const auto& [id,entry]:self.entries){
                            if(entry.diskFile.empty())continue;
                            auto file=icon_cache::canonicalName(aliases,entry.diskFile);
                            retained.insert(file);
                            committed.emplace(id,std::make_pair(file,entry.source.executable));
                            index<<std::quoted(narrow(id))<<' '<<std::quoted(narrow(file))<<' '
                                 <<std::quoted(narrow(entry.source.executable))<<'\n';
                        }
                        // Only delete after the many-to-one index is durable. A failed
                        // write leaves the old files and old references intact.
                        try{
                            if(std::filesystem::exists(self.directory))saveFile(self.directory/L"index.txt",index.str());
                            else{self.cleanup=false;break;}
                        }catch(...){self.cleanup=false;break;}
                        for(auto& [id,entry]:self.entries){
                            if(auto mapped=committed.find(id);mapped!=committed.end())entry.diskFile=mapped->second.first;
                        }
                        self.stored=std::move(committed);
                        for(const auto& [duplicate,canonical]:aliases){
                            if(retained.contains(duplicate))continue;
                            // Recheck identity immediately before deletion, in case an
                            // external program modified an icon after the scan.
                            if(icon_cache::identical(self.directory/duplicate,self.directory/canonical))
                                DeleteFileW((self.directory/duplicate).c_str());
                        }
                        // Keep unique unindexed ICOs available in the picker. In
                        // particular, never delete an icon only because its rule vanished.
                        self.cleanup=false;
                    }
                    self.startupCleanup=false;
                    break;
                }
                const auto& entry=next->second;
                source=entry.source;diskFile=entry.diskFile;revision=self.revision;
                observe=source.customIcon.empty()&&source.window&&!entry.icon;
                cached=entry.icon&&!entry.diskFile.empty();
                if(entry.icon)icon=CopyIcon(entry.icon);
            }
            try{
                if(!source.customIcon.empty()){
                    // A manual override is exclusive. Never fall back to a live window,
                    // the executable or the ordinary automatically maintained cache.
                    if(!icon)if(auto path=icon_cache::customRefPath(narrow(source.customIcon)))
                        icon=static_cast<HICON>(LoadImageW(nullptr,(self.directory/ *path).c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE));
                }else{
                    if(!icon&&!diskFile.empty()){
                        icon=static_cast<HICON>(LoadImageW(nullptr,(self.directory/diskFile).c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE));
                        cached=icon!=nullptr;
                    }
                    if(observe&&!icon)icon=windowIcon(source);
                    if(!icon){
                        auto path=resolve(source.executable);
                        if(source.window){
                            DWORD pid{};
                            if(GetWindowThreadProcessId(source.window,&pid)&&pid==source.pid){
                                if(auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid)){
                                    wchar_t executable[32768];DWORD length=ARRAYSIZE(executable);
                                    if(QueryFullProcessImageNameW(process,0,executable,&length))path.assign(executable,length);
                                    CloseHandle(process);
                                }
                            }
                        }
                        if(!path.empty())SHDefExtractIconW(path.c_str(),0,0,&icon,nullptr,MAKELONG(48,0));
                    }
                }
            }catch(...){}
            std::vector<uint8_t> bytes;
            if(icon&&source.customIcon.empty()&&!cached)try{bytes=encodeIcon(icon);}catch(...){}
            std::lock_guard guard(self.lock);
            auto found=self.entries.find(source.id);
            if(!self.window||revision!=self.revision||found==self.entries.end()){
                if(icon)DestroyIcon(icon);
                continue;
            }
            auto& entry=found->second;
            if(entry.icon)DestroyIcon(entry.icon);
            for(const auto& [size,bitmap]:entry.rendered)DeleteObject(bitmap);entry.rendered.clear();
            entry.icon=icon;entry.dirty=false;
            if(icon&&source.customIcon.empty()){
                std::error_code error;
                std::filesystem::create_directories(self.directory,error);
                if(!error){
                    if(cached&&!diskFile.empty()&&isFile(self.directory/diskFile)){
                        // Renaming/reordering a rule must not rename its shared file.
                        entry.diskFile=diskFile;
                    }else{
                        entry.diskFile.clear();
                        // Never create a numbered duplicate just to remove it later.
                        // The comparison and publication are serialized with custom-icon selection.
                        try{
                            if(auto identical=icon_cache::findIdentical(self.directory,bytes))entry.diskFile=identical->wstring();
                            else if(!bytes.empty()){
                                const auto name=icon_cache::automaticName(source.name);
                                const auto path=self.directory/name;
                                // Same-name collisions always reuse the original ICO.
                                // Never allocate a numbered variant, even if the capture differs.
                                if(auto original=static_cast<HICON>(LoadImageW(nullptr,path.c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE))){
                                    DestroyIcon(entry.icon);entry.icon=original;entry.diskFile=name;
                                }else if(writeIcon(bytes,path))entry.diskFile=name;
                            }
                        }catch(...){/* The live icon remains usable if the disk cache is unavailable. */}
                    }
                }
            }
            // The startup pass may have committed the index before this rule was loaded.
            self.cleanup=true;
            // Also repaint on a failed manual icon load, clearing any stale image.
            if(entry.icon||!source.customIcon.empty())PostMessageW(self.window,self.message,0,0);
        }
        if(SUCCEEDED(com))CoUninitialize();
        {
            std::lock_guard guard(self.lock);
            self.started=false;
            const bool more=self.window&&(self.cleanup||std::any_of(self.entries.begin(),self.entries.end(),[](const auto& pair){return pair.second.dirty;}));
            if(more)self.start(*holder);
            self.idle.notify_all();
        }
    }
};

RuleIcons::RuleIcons():state(std::make_shared<State>()){}
RuleIcons::~RuleIcons(){detach();}
void RuleIcons::migrateCustomIcons(Config& config){
    try{
        const auto directory=configPath().parent_path()/L"Icon Cache";
        // This runs before attaching the cache worker, so there is no race
        // with rule loading or icon picking. Original filenames win even if
        // old numbered captures have different bytes or pixel dimensions.
        auto numbered=icon_cache::numberedAliases<CacheNameLess>(directory,usableIcon,publishOriginal);
        if(!numbered.empty()){
            auto indexPath=directory/L"index.txt";
            std::vector<icon_cache::IndexRecord> records;
            std::error_code ec;const bool hasIndex=std::filesystem::exists(indexPath,ec);
            if(ec)return;
            if(hasIndex){std::ifstream in(indexPath);if(!in||!icon_cache::readIndex(in,records))return;}
            Config draft=config;
            if(icon_cache::remapCustomRefs(draft,numbered)){saveFile(configPath(),encode(draft));config=std::move(draft);}
            bool indexChanged=false;
            for(auto& record:records){
                const auto previous=wide(record.file);auto canonical=icon_cache::canonicalName(numbered,previous);
                if(canonical!=previous){record.file=narrow(canonical);indexChanged=true;}
            }
            if(indexChanged)saveFile(indexPath,icon_cache::writeIndex(records));
            // Both persisted reference stores are now safe. Do not remove
            // anything whose replacement became unavailable during migration.
            for(const auto& [duplicate,canonical]:numbered){
                if(usableIcon(directory/canonical))DeleteFileW((directory/duplicate).c_str());
            }
        }
        auto aliases=icon_cache::duplicates<CacheNameLess>(directory);
        if(aliases.empty())return;
        icon_cache::verifyAliases(directory,aliases);
        Config draft=config;
        if(icon_cache::remapCustomRefs(draft,aliases)){saveFile(configPath(),encode(draft));config=std::move(draft);}
        // The worker removes duplicate files only after saving its own index,
        // so an interruption between these two commits cannot lose an icon.
    }catch(...){/* Leave original config and all still-referenced copies intact. */}
}
void RuleIcons::attach(HWND window,UINT readyMessage){
    const auto directory=configPath().parent_path()/L"Icon Cache";
    std::lock_guard guard(state->lock);
    state->window=window;state->message=readyMessage;state->directory=directory;
    std::ifstream index(directory/L"index.txt");
    std::string id,file,executable,version;
    if(!std::getline(index,version)||version!="MWM_ICON_CACHE_2")return;
    while(index>>std::quoted(id)>>std::quoted(file)>>std::quoted(executable)){
        const auto name=wide(file);
        if(validCachePath(name))
            state->stored[wide(id)]={name,wide(executable)};
    }
}
void RuleIcons::detach(){
    std::lock_guard guard(state->lock);
    state->window=nullptr;
}
bool RuleIcons::waitForIdle(DWORD milliseconds){
    std::unique_lock lock(state->lock);
    return state->idle.wait_for(lock,std::chrono::milliseconds(milliseconds),[this]{return !state->started;});
}
void RuleIcons::synchronize(std::vector<RuleIconSource> rules,const Config& config){
    std::lock_guard guard(state->lock);
    if(!state->window)return;
    std::set<std::wstring> retained;
    std::set<std::wstring,CacheNameLess> protectedNames;
    icon_cache::visitCustomRefs(config,[&](const std::string& value){
        if(auto path=icon_cache::customRefPath(value))protectedNames.insert(path->wstring());
    });
    // Keep references seen during the entire session protected, even if a
    // later configuration write fails. The next launch can safely compact them.
    const auto previousProtected=state->protectedCustom.size();
    state->protectedCustom.insert(protectedNames.begin(),protectedNames.end());
    bool changed=previousProtected!=state->protectedCustom.size();
    std::sort(rules.begin(),rules.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    for(auto& rule:rules){
        retained.insert(rule.id);
        if(!rule.customIcon.empty()){rule.window=nullptr;rule.pid=0;}
        auto found=state->entries.find(rule.id);
        if(found==state->entries.end()){
            const auto id=rule.id;
            State::Entry entry;
            entry.source=std::move(rule);
            if(auto cached=state->stored.find(id);entry.source.customIcon.empty()&&cached!=state->stored.end()&&cached->second.second==entry.source.executable)
                entry.diskFile=cached->second.first;
            state->entries.emplace(id,std::move(entry));
            changed=true;continue;
        }
        auto& entry=found->second;
        if(rule.customIcon.empty()&&(!rule.window||entry.icon||!entry.diskFile.empty())&&entry.source.executable==rule.executable){
            rule.window=entry.source.window;rule.pid=entry.source.pid;
        }
        if(entry.source==rule)continue;
        if(entry.source.customIcon!=rule.customIcon||
           (rule.customIcon.empty()&&entry.source.executable!=rule.executable)){
            if(entry.icon)DestroyIcon(entry.icon);
            entry.icon=nullptr;
            for(const auto& [size,bitmap]:entry.rendered)DeleteObject(bitmap);entry.rendered.clear();
            entry.diskFile.clear();
        }
        entry.source=std::move(rule);entry.dirty=true;
        changed=true;
    }
    for(auto it=state->entries.begin();it!=state->entries.end();){
        if(retained.contains(it->first)){++it;continue;}
        if(it->second.icon)DestroyIcon(it->second.icon);
        for(const auto& [size,bitmap]:it->second.rendered)DeleteObject(bitmap);
        it=state->entries.erase(it);changed=true;
    }
    if(!changed){if(state->cleanup)state->start(state);return;}
    ++state->revision;state->cleanup=true;state->start(state);
}
std::wstring RuleIcons::chooseCustomIcon(HWND owner,const wchar_t* title,const wchar_t* filter,bool& cancelled){
    cancelled=false;
    const auto directory=configPath().parent_path()/L"Icon Cache";
    std::error_code error;
    std::filesystem::create_directories(directory,error);
    if(error)return {};
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(dialog.GetAddressOf()))))return {};
    FILEOPENDIALOGOPTIONS flags{};
    if(FAILED(dialog->GetOptions(&flags))||FAILED(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR)))return {};
    COMDLG_FILTERSPEC types[]={{filter,L"*.ico"}};
    if(FAILED(dialog->SetFileTypes(ARRAYSIZE(types),types)))return {};
    dialog->SetTitle(title);
    ComPtr<IShellItem> folder;
    if(FAILED(SHCreateItemFromParsingName(directory.c_str(),nullptr,IID_PPV_ARGS(folder.GetAddressOf())))||FAILED(dialog->SetFolder(folder.Get())))return {};
    const HRESULT shown=dialog->Show(owner);
    if(FAILED(shown)){cancelled=shown==HRESULT_FROM_WIN32(ERROR_CANCELLED);return {};}
    ComPtr<IShellItem> item;
    PWSTR raw{};
    if(FAILED(dialog->GetResult(item.GetAddressOf()))||FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))||!raw)return {};
    struct FreePath {void operator()(wchar_t* p)const{CoTaskMemFree(p);}};
    std::unique_ptr<wchar_t,FreePath> selected(raw);
    const std::filesystem::path source(selected.get());
    if(_wcsicmp(source.extension().c_str(),L".ico")!=0)return {};
    const auto custom=directory/L"Custom";
    std::filesystem::create_directories(custom,error);
    if(error)return {};
    // Reuse any existing cache file if it is byte-for-byte identical.
    // Protect the chosen file until the caller persists its new reference.
    std::lock_guard guard(state->lock);
    for(const auto& candidate:icon_cache::files(directory)){
        if(!icon_cache::identical(source,directory/candidate))continue;
        auto chosen=candidate;
        if(auto original=icon_cache::numberedOriginal(candidate);original&&usableIcon(directory/ *original))chosen=*original;
        const auto reference=icon_cache::customRefValue(chosen);if(reference.empty())continue;
        auto icon=static_cast<HICON>(LoadImageW(nullptr,(directory/chosen).c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE));
        if(!icon)continue;
        DestroyIcon(icon);state->protectedCustom.insert(chosen.wstring());
        return wide(reference);
    }
    GUID id{};wchar_t guid[40]{};
    if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,guid,ARRAYSIZE(guid)))return {};
    const std::wstring name=std::wstring(guid)+L".ico";
    const auto dest=custom/name;
    if(!std::filesystem::copy_file(source,dest,std::filesystem::copy_options::none,error)||error)return {};
    // Validate the actual private copy before committing the rule preference.
    auto icon=static_cast<HICON>(LoadImageW(nullptr,dest.c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE));
    if(!icon){std::filesystem::remove(dest,error);return {};}
    DestroyIcon(icon);
    state->protectedCustom.insert((std::filesystem::path(L"Custom")/name).wstring());
    return name;
}
void RuleIcons::draw(HDC dc,int x,int y,int size,const std::wstring& ruleId){
    std::lock_guard guard(state->lock);
    if(size<=0||size>512)return;
    if(auto found=state->entries.find(ruleId);found!=state->entries.end()&&found->second.icon){
        auto& entry=found->second;auto& bitmap=entry.rendered[size];
        if(!bitmap)bitmap=scaledIcon(entry.icon,size);
        if(!bitmap)return;
        auto memory=CreateCompatibleDC(dc);auto old=SelectObject(memory,bitmap);
        AlphaBlend(dc,x,y,size,size,memory,0,0,size,size,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
        SelectObject(memory,old);DeleteDC(memory);
    }
}
}
