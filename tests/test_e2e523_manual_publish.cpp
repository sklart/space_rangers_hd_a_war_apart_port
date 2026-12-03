// Real captured RSG64 saves and production transaction; libc fault injection
// distinguishes the two ENOENT sites without guessing the console's failure.
#include "quicksave_transaction.hpp"
#include "manual_save_name.hpp"
#include "user_root.hpp"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
namespace fs=std::filesystem;
using namespace srhd_awa::platform;
using namespace srhd_awa::platform::quicksave;
namespace {
enum class Inject {none,source_open,destination_create,destination_full};
Inject armed{};
int target_fd=-1;
std::string source_path,target_path;
std::vector<char> Bytes(const fs::path& path){
    std::ifstream f(path,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
}
extern "C" FILE* __real_fopen(const char*,const char*);
extern "C" int __real_open(const char*,int,...);
extern "C" std::size_t __real_fwrite(const void*,std::size_t,std::size_t,FILE*);
extern "C" FILE* __wrap_fopen(const char* path,const char* mode){
    if(armed==Inject::source_open && source_path==path && std::string(mode)=="rb"){
        armed=Inject::none;errno=ENOENT;return nullptr;
    }
    return __real_fopen(path,mode);
}
extern "C" int __wrap_open(const char* path,int flags,...){
    mode_t mode{};
    if(flags&O_CREAT){va_list args;va_start(args,flags);mode=va_arg(args,int);va_end(args);}
    if(armed==Inject::destination_create && target_path==path && (flags&O_EXCL)){
        armed=Inject::none;errno=ENOENT;return -1;
    }
    const int fd=flags&O_CREAT?__real_open(path,flags,mode):__real_open(path,flags);
    if(armed==Inject::destination_full && target_path==path && (flags&O_EXCL))target_fd=fd;
    return fd;
}
extern "C" std::size_t __wrap_fwrite(const void* data,std::size_t size,std::size_t count,FILE* file){
    if(armed!=Inject::destination_full || target_fd<0 || fileno(file)!=target_fd)
        return __real_fwrite(data,size,count,file);
    armed=Inject::none;
    const auto written=__real_fwrite(data,size,count/2,file);
    errno=ENOSPC;
    return written;
}
int main(int argc,char** argv){
    if(argc!=4)return 2;
    const auto old_source=fs::absolute(argv[1]),new_source=fs::absolute(argv[2]),output=fs::absolute(argv[3]);
    assert(!fs::exists(output));
    const auto old_bytes=Bytes(old_source),new_bytes=Bytes(new_source);
    std::string detail;
    assert(ValidateSave(old_source,detail) && ValidateSave(new_source,detail));
    assert(!manual_save_name::NeedsPortableName(u"qw"));
    assert(manual_save_name::NeedsPortableName(u"\u0421\u0438\u0441\u0442\u0435\u043c\u0430 \u0421\u043e\u043b\u043d\u0446\u0435"));
    const auto portable_name = manual_save_name::MakePortableName(u"Sistema Solnce");
    assert(portable_name == u"named-Sistema-Solnce");
    assert(!manual_save_name::NeedsPortableName(portable_name));
    assert(manual_save_name::MakePortableName(u"\u661f\u7cfb") == u"named-save");
    {
        const auto root = output / "portable-name";
        const auto directory = root / "config" / "Save";
        fs::create_directories(directory);
        const auto temp = directory / "save.tmp";
        const auto target = directory / fs::path(portable_name + u".sav");
        fs::copy_file(new_source, temp);
        user_root::SetRoot(root.string());
        const auto result = ReplaceGameSavePath(temp.u16string().c_str(), target.u16string().c_str());
        assert(result.ok && Bytes(target) == new_bytes && ValidateSave(target, detail));
        std::puts("Portable manual filename: serialized save retained byte for byte");
    }
    for(bool occupied:{false,true})for(auto failure:{Inject::source_open,Inject::destination_create,Inject::destination_full}){
        const char* phase=failure==Inject::source_open?"source-open":failure==Inject::destination_create?"destination-create":"write";
        const auto root=output/(std::string(occupied?"occupied-":"new-")+phase);
        const auto directory=root/"config"/"Save";
        fs::create_directories(directory);
        const auto temp=directory/"save.tmp",target=directory/fs::path(u"Солнце.sav");
        fs::copy_file(new_source,temp);
        if(occupied)fs::copy_file(old_source,target);
        user_root::SetRoot(root.string());
        source_path=temp.string();target_path=target.string();
        target_fd=-1;
        bool boundary=false;
        const auto result=ReplaceGameSavePath(temp.u16string().c_str(),target.u16string().c_str(),[&](const char* operation){
            if(std::string(operation)=="manual-publish"){boundary=true;armed=failure;}
            return true;
        });
        assert(boundary && armed==Inject::none && !result.ok);
        assert(result.detail.find(std::string("phase=")+phase)!=std::string::npos);
        const int expected_errno=failure==Inject::destination_full?ENOSPC:ENOENT;
        const auto copied=failure==Inject::destination_full?std::min<std::size_t>(32768,new_bytes.size())/2:0;
        assert(result.detail.find("error_code="+std::to_string(expected_errno))!=std::string::npos);
        assert(result.detail.find("copied="+std::to_string(copied))!=std::string::npos);
        // Actual UTF-8 bytes of Солнце, not a lossy ANSI rendering.
        assert(result.detail.find("d0a1d0bed0bbd0bdd186d0b5")!=std::string::npos);
        assert(Bytes(temp)==new_bytes);
        if(occupied)assert(Bytes(target)==old_bytes);else assert(!fs::exists(target));
        const auto retry=ReplaceGameSavePath(temp.u16string().c_str(),target.u16string().c_str());
        assert(retry.ok && Bytes(target)==new_bytes && ValidateSave(target,detail));
        assert(!fs::exists(temp)); // Production commit releases the closed temporary generation.
        fs::copy_file(new_source,temp); // The next real save supplies a fresh serialized generation.
        // Repeated recovery/re-entry is a real transaction, not an injected OK.
        const auto again=ReplaceGameSavePath(temp.u16string().c_str(),target.u16string().c_str());
        assert(again.ok && Bytes(target)==new_bytes && ValidateSave(target,detail));
        std::printf("%s: %s after %zu bytes, preserved temp/old slot, Unicode publish and retry PASS\n",
                    root.filename().string().c_str(),failure==Inject::destination_full?"ENOSPC":"ENOENT",copied);
    }
    assert(Bytes(old_source)==old_bytes && Bytes(new_source)==new_bytes);
    std::puts("Captured original inputs unchanged; console ENOENT cause NOT IDENTIFIED by injected failures");
}
