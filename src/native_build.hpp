#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "kon_version.h"
#include "native_build_policy.hpp"
#include "ui_text.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <exception>
#include <fstream>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
// Builds the player's game on their own PC from their own disc, as the release
// package contains none of the game's code: psp_recomp translates the decrypted
// executable (analysis/executables/pkon.elf) into C++, the PC frame-rate patch is
// applied, zig compiles it and links it with the port's runtime libraries.
//
// Everything stays inside the installation folder:
//   recomp/          the toolkit from the package (zig, python, psp_recomp, libs)
//   recomp_cache/    generated code, objects and stamps (rebuilt when needed)
//   bin/             the built game
// Updates replace recomp/; only what changed is rebuilt (a new runtime only
// relinks; a new translator or patch regenerates and recompiles the units
// whose source changed).
namespace kon {
inline std::string sha256_bytes(const void* data,std::size_t size){
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;unsigned char digest[32]{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)!=0)throw std::runtime_error(kon::tr("SHA-256 no disponible","SHA-256 unavailable"));
    auto status=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0);
    const auto* p=static_cast<const unsigned char*>(data);
    while(!status && size){
        const ULONG n=ULONG(std::min<std::size_t>(size,1u<<30));
        status=BCryptHashData(hash,const_cast<PUCHAR>(p),n,0);
        p+=n;size-=n;
    }
    if(!status)status=BCryptFinishHash(hash,digest,32,0);
    if(hash)BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    if(status)throw std::runtime_error(kon::tr("No se pudo calcular SHA-256","Could not compute SHA-256"));
    static const char* hex="0123456789abcdef";std::string out;for(const auto b:digest){out+=hex[b>>4];out+=hex[b&15];}
    return out;
}
inline std::string read_file(const std::filesystem::path& path){
    std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error(std::string(kon::tr("No se puede leer ","Cannot read "))+path.string());
    std::ostringstream s;s<<in.rdbuf();return s.str();
}
inline std::string read_text_or_empty(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);std::ostringstream s;s<<in.rdbuf();return s.str();}
inline void write_text(const std::filesystem::path& path,const std::string& text){
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out<<text;
    out.close();
    if(!out)throw std::runtime_error(std::string(kon::tr("No se pudo escribir ","Could not write "))+path.string());
}

// Keep exceptions on the launching thread, including errors from file I/O
// and the progress callback. Join every started worker before unwinding.
template<class Work>
void run_build_workers(unsigned count,std::atomic<bool>& failed,Work work){
    std::mutex mutex;
    std::exception_ptr error;
    std::vector<std::jthread> pool;
    pool.reserve(count);
    for(unsigned n=0;n<count && !failed;++n){
        pool.emplace_back([&]{
            try{work();}
            catch(...){
                failed=true;
                std::lock_guard lock(mutex);
                if(!error)error=std::current_exception();
            }
        });
    }
    for(auto& thread:pool)thread.join();
    if(error)std::rethrow_exception(error);
}
inline std::string sha256_of_file(const std::filesystem::path& path){const auto s=read_file(path);return sha256_bytes(s.data(),s.size());}

// Runs a program hidden, its output appended to a log; returns the exit code.
inline DWORD run_hidden(std::wstring command,const std::filesystem::path& cwd,const std::filesystem::path& log){
    SECURITY_ATTRIBUTES sa{sizeof sa,nullptr,TRUE};
    HANDLE out=CreateFileW(log.wstring().c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    STARTUPINFOW si{};si.cb=sizeof si;si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;
    si.hStdOutput=out;si.hStdError=out;si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    const BOOL ok=CreateProcessW(nullptr,command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,cwd.wstring().c_str(),&si,&pi);
    if(out!=INVALID_HANDLE_VALUE)CloseHandle(out);
    if(!ok)return DWORD(-1);
    WaitForSingleObject(pi.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return code;
}
inline std::wstring quoted(const std::filesystem::path& p){return L"\""+p.wstring()+L"\"";}

// Copies every resource of a compiled .res file (icon, version) into an executable
// (zig c++ does not link .res files); same as tools/embed_resources.py.
inline void embed_resources(const std::filesystem::path& res,const std::filesystem::path& exe){
    const auto data=read_file(res);
    auto u16=[&](std::size_t at){
        if(at>data.size() || data.size()-at<2)throw std::runtime_error(kon::tr("Archivo .res truncado","Truncated .res file"));
        return std::uint16_t(std::uint8_t(data[at])|(std::uint8_t(data[at+1])<<8));
    };
    auto u32=[&](std::size_t at){return std::uint32_t(u16(at))|(std::uint32_t(u16(at+2))<<16);};
    struct Id{bool number;WORD value;std::wstring name;LPCWSTR get()const{return number?MAKEINTRESOURCEW(value):name.c_str();}};
    auto read_id=[&](std::size_t& at,std::size_t limit){
        Id id{};
        if(at>limit || limit-at<2)throw std::runtime_error(kon::tr("Cabecera .res truncada","Truncated .res header"));
        if(u16(at)==0xFFFF){
            if(limit-at<4)throw std::runtime_error(kon::tr("Identificador .res truncado","Truncated .res identifier"));
            id.number=true;id.value=u16(at+2);at+=4;
        }else{
            for(;;){
                if(at>limit || limit-at<2)throw std::runtime_error(kon::tr("Nombre de recurso .res sin terminador","Unterminated .res resource name"));
                const auto ch=u16(at);at+=2;
                if(!ch)break;
                id.name+=wchar_t(ch);
            }
        }
        return id;
    };
    struct ResourceUpdateGuard{
        HANDLE handle=nullptr;
        ~ResourceUpdateGuard(){if(handle)EndUpdateResourceW(handle,TRUE);}
    } guard{BeginUpdateResourceW(exe.wstring().c_str(),FALSE)};
    if(!guard.handle)throw std::runtime_error(kon::tr("No se pudo poner el icono al juego","Could not set the game icon"));
    for(std::size_t at=0;at+8<=data.size();){
        const std::size_t size=u32(at),header=u32(at+4);
        if(header<32 || header>data.size()-at || size>data.size()-at-header)
            throw std::runtime_error(kon::tr("Cabecera .res inválida","Invalid .res header"));
        const std::size_t header_end=at+header;
        std::size_t p=at+8;
        const auto type=read_id(p,header_end),name=read_id(p,header_end);
        p=(p+3)&~std::size_t(3);
        if(p>header_end || header_end-p<8)throw std::runtime_error(kon::tr("Metadatos .res truncados","Truncated .res metadata"));
        const WORD language=u16(p+6);
        if(!(type.number && type.value==0 && name.number && name.value==0))
            if(!UpdateResourceW(guard.handle,type.get(),name.get(),language,const_cast<char*>(data.data()+header_end),DWORD(size)))
                throw std::runtime_error(kon::tr("No se pudo poner el icono al juego","Could not set the game icon"));
        const std::size_t step=(header+size+3)&~std::size_t(3);
        if(step<header || step>data.size()-at)break;
        at+=step;
    }
    HANDLE h=guard.handle;guard.handle=nullptr;
    if(!EndUpdateResourceW(h,FALSE))throw std::runtime_error(kon::tr("No se pudo poner el icono al juego","Could not set the game icon"));
}

struct GameBuild {
    using BuildProgress = std::function<void(const std::string& phase,unsigned percent)>;
    std::filesystem::path root;
    std::filesystem::path kit()const{return root/"recomp";}
    std::filesystem::path cache()const{return root/"recomp_cache";}
    std::filesystem::path game()const{return root/"bin"/"K-On Houkago Live Recompiled (juego).exe";}
    std::filesystem::path elf()const{return root/"analysis"/"executables"/"pkon.elf";}
    std::filesystem::path log()const{return cache()/"compilacion.log";}
    bool has_toolkit()const{return std::filesystem::is_regular_file(kit()/"zig"/"zig.exe");}
    // The package's identity (written by tools/make_release.py): when it differs
    // from the one the game was built with, something has to be rebuilt.
    std::string kit_id()const{return read_text_or_empty(kit()/"kit_id.txt");}
    bool up_to_date()const{
        std::error_code ec;
        return std::filesystem::is_regular_file(game(),ec) && !ec && !kit_id().empty() && read_text_or_empty(cache()/"built_with.txt")==kit_id();
    }
    void build(BuildProgress progress={}){
        if(!has_toolkit())throw std::runtime_error(kon::tr("Falta la carpeta recomp junto al juego (vuelve a descomprimir el paquete)","The recomp folder is missing next to the game (extract the package again)"));
        std::filesystem::create_directories(cache());
        write_text(log(),"K-On! Houkago Live!! Recompiled " KON_VERSION_STRING "\n");
        // zig keeps its caches inside the installation folder too.
        SetEnvironmentVariableW(L"ZIG_GLOBAL_CACHE_DIR",(cache()/"zig-global").wstring().c_str());
        SetEnvironmentVariableW(L"ZIG_LOCAL_CACHE_DIR",(cache()/"zig-local").wstring().c_str());
        const auto corpus=generate(progress);
        const auto objects=compile(corpus,progress);
        link(objects,progress);
        write_text(cache()/"built_with.txt",kit_id());
        if(progress)progress(kon::tr("Juego preparado.","Game prepared."),100);
    }
private:
    // 1. Translation: regenerated when the disc, the translator or the patch changes.
    std::filesystem::path generate(const BuildProgress& progress){
        const auto corpus=cache()/"corpus";
        std::string identity=sha256_of_file(elf())+" "+sha256_of_file(kit()/"psp_recomp.exe");
        for(const auto& e:std::filesystem::directory_iterator(kit()/"patches"))if(e.path().extension()==".py")identity+=" "+e.path().filename().string()+"="+sha256_of_file(e.path());
        if(std::filesystem::is_regular_file(corpus/"generated_registry.cpp") && read_text_or_empty(corpus/".identity")==identity){
            if(progress)progress(kon::tr("Traducción del juego: ya hecha.","Game translation: already done."),25);
            else std::cout<<kon::tr("  Traducción del juego: ya hecha.\n","  Game translation: already done.\n");
            return corpus;
        }
        if(progress)progress(kon::tr("Traduciendo el código del juego a PC (1-3 minutos)...","Translating the game code to PC (1-3 minutes)..."),8);
        else std::cout<<kon::tr("  Traduciendo el código del juego a PC (1-3 minutos)...\n","  Translating the game code to PC (1-3 minutes)...\n")<<std::flush;
        const auto staging=cache()/"corpus.nuevo";std::filesystem::remove_all(staging);std::filesystem::create_directories(staging);
        SetEnvironmentVariableW(L"PSPRECOMP_PLAIN_AUTO",L"1");
        if(run_hidden(quoted(kit()/"psp_recomp.exe")+L" "+quoted(elf())+L" --auto "+quoted(staging)+L" 0x08804000 16384",root,log()))
            throw std::runtime_error(kon::tr("La traducción del juego ha fallado (mira recomp_cache\\compilacion.log)","Game translation failed (see recomp_cache\\compilacion.log)"));
        if(read_text_or_empty(staging/"auto_codegen_report.json").find("\"import_wrappers\": 238")==std::string::npos)
            throw std::runtime_error(kon::tr("La traducción no es la esperada (mira recomp_cache\\compilacion.log)","Unexpected translation result (see recomp_cache\\compilacion.log)"));
        if(progress)progress(kon::tr("Aplicando el parche de FPS de PC...","Applying the PC FPS patch..."),22);
        else std::cout<<kon::tr("  Aplicando el parche de FPS de PC...\n","  Applying the PC FPS patch...\n")<<std::flush;
        if(run_hidden(quoted(kit()/"python"/"python.exe")+L" -I "+quoted(kit()/"patches"/"apply_logic_rate_patch.py")+L" "+quoted(staging),root,log()))
            throw std::runtime_error(kon::tr("El parche de FPS ha fallado (mira recomp_cache\\compilacion.log)","The FPS patch failed (see recomp_cache\\compilacion.log)"));
        write_text(staging/".identity",identity);
        std::filesystem::remove_all(corpus);std::filesystem::rename(staging,corpus);
        return corpus;
    }
    // 2. Compilation: one object per unit, recompiled only when its source,
    // the runtime headers or the flags change.
    std::vector<std::filesystem::path> compile(const std::filesystem::path& corpus,const BuildProgress& progress){
        static const std::wstring flags=L"-target x86_64-windows-gnu -O2 -DNDEBUG -std=c++20 -fno-sanitize=undefined -g0";
        std::string headers;for(const auto& e:std::filesystem::recursive_directory_iterator(kit()/"include"))if(e.is_regular_file())headers+=sha256_of_file(e.path());
        headers+=read_text_or_empty(kit()/"zig"/"version.txt");headers+=sha256_of_file(corpus/"generated_units.hpp");
        headers.append(flags.begin(),flags.end());
        const auto header_key=sha256_bytes(headers.data(),headers.size());
        const auto obj=cache()/"obj";std::filesystem::create_directories(obj);
        struct Job{std::filesystem::path source,object,key_file;std::string key;};
        std::vector<Job> all,todo;
        for(const auto& e:std::filesystem::directory_iterator(corpus)){
            const auto& p=e.path();if(p.extension()!=".cpp" || p.filename().string().rfind("generated_",0)!=0)continue;
            const auto source=read_file(p);std::string key=sha256_bytes(source.data(),source.size())+header_key;key=sha256_bytes(key.data(),key.size());
            Job job{p,obj/(p.stem().string()+".o"),obj/(p.stem().string()+".key"),key};
            if(!(std::filesystem::is_regular_file(job.object) && read_text_or_empty(job.key_file)==key))todo.push_back(job);
            all.push_back(job);
        }
        std::sort(all.begin(),all.end(),[](const Job& a,const Job& b){return a.object<b.object;});
        if(todo.empty()){
            if(progress)progress(kon::tr("Compilación: ya hecha.","Compilation: already done."),92);
            else std::cout<<kon::tr("  Compilación: ya hecha.\n","  Compilation: already done.\n");
        }else{
            if(progress)progress(std::string(kon::tr("Compilando el juego (","Compiling the game ("))+"0 / "+std::to_string(todo.size())+")...",26);
            else std::cout<<"  "<<kon::tr("Compilando el juego (","Compiling the game (")<<todo.size()<<kon::tr(" partes; la primera vez tarda varios minutos)...\n"," parts; the first time takes several minutes)...\n")<<std::flush;
            std::atomic<std::size_t> next=0,done=0;std::atomic<bool> failed=false;std::mutex print;
            MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
            const auto available=GlobalMemoryStatusEx(&memory)?memory.ullAvailPhys:0;
            const unsigned workers=native_build_workers(std::thread::hardware_concurrency(),todo.size(),available);
            run_build_workers(workers,failed,[&]{
                for(std::size_t i;!failed && (i=next++)<todo.size();){
                    const auto& job=todo[i];std::filesystem::remove(job.key_file);
                    const auto command=quoted(kit()/"zig"/"zig.exe")+L" c++ "+flags+L" -I"+quoted(corpus)+L" -isystem "+quoted(kit()/"include")+L" -c "+quoted(job.source)+L" -o "+quoted(job.object);
                    if(run_hidden(command,root,log())){failed=true;break;}
                    write_text(job.key_file,job.key);
                    const auto n=++done;std::lock_guard lock(print);
                    if(progress){
                        const unsigned pct=26u+unsigned((n*66u)/todo.size());
                        progress(std::string(kon::tr("Compilando el juego (","Compiling the game ("))+std::to_string(n)+" / "+std::to_string(todo.size())+")...",pct);
                    }else std::cout<<"\r  "<<n*100/todo.size()<<" %   "<<std::flush;
                }
            });
            if(!progress)std::cout<<"\n";
            if(failed)throw std::runtime_error(kon::tr("La compilación ha fallado (mira recomp_cache\\compilacion.log)","Compilation failed (see recomp_cache\\compilacion.log)"));
        }
        std::vector<std::filesystem::path> objects;for(const auto& j:all)objects.push_back(j.object);
        return objects;
    }
    // 3. Linking with the port's runtime (recomp/lib), then the icon.
    void link(const std::vector<std::filesystem::path>& objects,const BuildProgress& progress){
        if(progress)progress(kon::tr("Montando el ejecutable del juego...","Assembling the game executable..."),95);
        else std::cout<<kon::tr("  Montando el ejecutable...\n","  Assembling the executable...\n")<<std::flush;
        std::filesystem::create_directories(game().parent_path());
        auto slash=[](const std::filesystem::path& p){
            const auto u8=p.generic_u8string();
            return "\""+std::string(reinterpret_cast<const char*>(u8.data()),u8.size())+"\"";
        };
        std::string rsp;for(const auto& o:objects)rsp+=slash(o)+"\n";
        for(const char* lib:{"libkon_host.a","libkon_native_media.a","libkon_native_vulkan.a","libpsprecomp_core.a"})rsp+=slash(kit()/"lib"/lib)+"\n";
        rsp+="-luser32 -lgdi32 -lwinmm -liphlpapi -lole32 -ldbghelp -lhid -lws2_32 -lcomdlg32 -lkernel32 -lshell32 -loleaut32 -luuid -ladvapi32\n";
        write_text(cache()/"link.rsp",rsp);
        // Linked in the cache and then moved, with its symbols (crash reports), next to the
        // data; a failed link never leaves a broken game behind.
        const auto staging=cache()/game().filename();std::filesystem::remove(staging);
        if(run_hidden(quoted(kit()/"zig"/"zig.exe")+L" c++ -target x86_64-windows-gnu -O2 @"+quoted(cache()/"link.rsp")+L" -o "+quoted(staging),root,log()) || !std::filesystem::is_regular_file(staging))
            throw std::runtime_error(kon::tr("No se pudo montar el ejecutable (mira recomp_cache\\compilacion.log)","Could not assemble the executable (see recomp_cache\\compilacion.log)"));
        embed_resources(kit()/"app.res",staging);
        std::error_code e;
        std::filesystem::rename(staging,game(),e);
        if(e)throw std::system_error(e,kon::tr("No se pudo reemplazar el ejecutable. Cierra el juego antes de actualizarlo","Could not replace the executable. Close the game before updating it"));
        auto pdb=staging;pdb.replace_extension(".pdb");auto lib=staging;lib.replace_extension(".lib");
        if(std::filesystem::is_regular_file(pdb)){auto to=game();to.replace_extension(".pdb");std::filesystem::rename(pdb,to,e);}
        std::filesystem::remove(lib,e);
    }
};
}
