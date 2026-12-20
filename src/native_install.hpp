#pragma once
#include "psprecomp/sha256.hpp"
#include "native_disc_integrity.hpp"
#include "native_iso_reader.hpp"
#include "native_port_settings.hpp"
#include "ui_text.hpp"
#include <windows.h>
#include <commdlg.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <vector>
// Installation from the player's own PSP disc image (.iso or .cso), with nothing
// else needed (K-On Houkago Live Recompiled.exe asks for it the first time,
// src/launcher.cpp): reads ISO 9660 / CISO directly (no mounting), recognises
// Japanese or English ULJM05709 discs (including xdelta/Frain_Breeze patches,
// Prometheus EBOOT.OLD and zero-padded or re-signed ~PSP executables), extracts
// to analysis/extracted/<jp|en>, verifies integrity, decrypts EBOOT with
// pspdecrypt and checks the decrypted ELF SHA-256.
namespace kon {
inline constexpr const char* kElfSha="eda890135ea4aee1a8d0a82b2f00a7159060c58498a6705df7518b36e46b85b1";
inline bool installed_content_available(const std::filesystem::path& root){
    std::error_code error;
    const auto extracted=root/"analysis"/"extracted";
    const auto snd_path=extracted/"jp"/disc_integrity::sound.path;
    const auto snd_sz=std::filesystem::file_size(snd_path,error);
    if(error || (snd_sz!=disc_integrity::sound.size && !disc_integrity::valid_kon_snd_cpk(snd_path)))return false;
    auto has_exec=[](const std::filesystem::path& p){
        std::error_code ec;
        const auto sz=std::filesystem::file_size(p,ec);
        return !ec && (disc_integrity::matches_executable_size(sz) || (sz>=3u*1024u*1024u && sz<=8u*1024u*1024u));
    };
    const auto jp=extracted/"jp";
    if(has_exec(jp/disc_integrity::executable.path)
        && (std::filesystem::file_size(jp/"PSP_GAME/USRDIR/std.cpk",error)==disc_integrity::jp_std.size
            || disc_integrity::valid_kon_std_cpk(jp/"PSP_GAME/USRDIR/std.cpk")))return true;
    const auto en=extracted/"en";
    if(has_exec(en/disc_integrity::executable.path)
        && disc_integrity::valid_kon_std_cpk(en/"PSP_GAME/USRDIR/std.cpk"))return true;
    return false;
}
using IsoInstallProgress = std::function<void(const std::string& phase,unsigned percent)>;

inline bool decrypt_eboot_to_elf(const std::filesystem::path& root,
                                 const std::filesystem::path& eboot,
                                 const std::filesystem::path& staged,
                                 std::string& error_out){
    std::error_code cleanup;std::filesystem::remove(staged,cleanup);
    if(disc_integrity::matches_file_allowing_zero_pad(eboot,disc_integrity::decrypted_executable)){
        if(!disc_integrity::normalize_verified_executable(eboot,staged)){
            error_out=kon::tr("No se pudo copiar el ejecutable descifrado.","Could not copy the decrypted executable.");
            return false;
        }
        return true;
    }
    const auto tool=root/"tools"/"pspdecrypt.exe";
    if(!std::filesystem::is_regular_file(tool)){
        error_out=kon::tr("Falta tools\\pspdecrypt.exe junto al juego. Vuelve a descomprimir el paquete completo.","tools\\pspdecrypt.exe is missing next to the game. Extract the full package again.");
        return false;
    }
    std::wstring command=L"\""+tool.wstring()+L"\" \""+eboot.wstring()+L"\" -o \""+staged.wstring()+L"\"";
    STARTUPINFOW si{};si.cb=sizeof si;si.dwFlags=STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;PROCESS_INFORMATION pi{};
    if(!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,root.wstring().c_str(),&si,&pi)){
        error_out=kon::tr("No se pudo ejecutar pspdecrypt.","Could not run pspdecrypt.");
        return false;
    }
    WaitForSingleObject(pi.hProcess,INFINITE);
    DWORD exit_code=1;GetExitCodeProcess(pi.hProcess,&exit_code);
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);
    if(exit_code!=0){
        std::filesystem::remove(staged,cleanup);
        error_out=std::string(kon::tr("pspdecrypt falló al descifrar EBOOT.BIN (código ","pspdecrypt failed to decrypt EBOOT.BIN (code "))
            +std::to_string(exit_code)+kon::tr(").", ").");
        return false;
    }
    if(!std::filesystem::is_regular_file(staged) || psprecomp::sha256_file(staged)!=kElfSha){
        std::filesystem::remove(staged,cleanup);
        error_out=std::string(kon::tr("El ejecutable descifrado no corresponde a K-On! Houkago Live!! de PSP (ULJM05709).\n\n",
            "The decrypted executable is not from K-On! Houkago Live!! for PSP (ULJM05709).\n\n"))
            +std::string(disc_integrity::compatible_roms_hint());
        return false;
    }
    return true;
}

// File dialog for the disc images (several may be chosen).
inline std::vector<std::filesystem::path> choose_isos(HWND owner=nullptr){
    const std::wstring filter = std::wstring(kon::tr(L"Imagen de disco de PSP (*.iso;*.cso)",L"PSP disc image (*.iso;*.cso)")) + L'\0'
        + L"*.iso;*.cso" + L'\0'
        + kon::tr(L"Todos los archivos",L"All files") + L'\0'
        + L"*.*" + L'\0' + L'\0';
    const std::wstring title = kon::tr(
        L"Elige tu ISO/CSO de PSP de K-On! Houkago Live!! (ULJM05709, JP o EN)",
        L"Choose your K-On! Houkago Live!! PSP ISO/CSO (ULJM05709, JP or EN)");
    std::vector<wchar_t> buffer(32768,L'\0');OPENFILENAMEW o{};o.lStructSize=sizeof o;
    o.hwndOwner=owner;
    o.lpstrFilter=filter.c_str();o.lpstrFile=buffer.data();o.nMaxFile=DWORD(buffer.size());
    o.lpstrTitle=title.c_str();o.Flags=OFN_FILEMUSTEXIST|OFN_ALLOWMULTISELECT|OFN_EXPLORER|OFN_NOCHANGEDIR;
    if(!GetOpenFileNameW(&o))return {};
    std::vector<std::filesystem::path> out;const wchar_t* p=buffer.data();std::filesystem::path first=p;p+=wcslen(p)+1;
    if(!*p)return {first};
    while(*p){out.push_back(first/p);p+=wcslen(p)+1;}
    return out;
}
// Returns 0 when the game is ready to play.
inline int install_from_isos(std::filesystem::path root,std::vector<std::filesystem::path> isos,IsoInstallProgress progress={},std::string* error_out=nullptr,HWND owner=nullptr){
    auto report=[&](const std::string& phase,unsigned percent){
        if(progress)progress(phase,percent);
        else std::cout<<phase<<"\n"<<std::flush;
    };
    try{
        if(isos.empty()){
            if(!progress)std::cout<<kon::tr("Elige tu ISO o CSO de PSP (ULJM05709) en la ventana que se ha abierto...\n",
                "Choose your PSP ISO or CSO (ULJM05709) in the window that just opened...\n");
            isos=choose_isos(owner);
        }
        if(isos.empty()){
            const std::string msg=kon::tr("No se eligió ninguna ISO/CSO.","No ISO/CSO was selected.");
            if(error_out)*error_out=msg;
            if(!progress)std::cout<<msg<<kon::tr(" Abre el juego otra vez y elige tu ISO/CSO de PSP ULJM05709 (o arrástrala sobre el .exe).\n",
                " Open the game again and choose your ULJM05709 PSP ISO/CSO (or drag it onto the .exe).\n");
            return 1;
        }
        const auto extracted=root/"analysis"/"extracted";
        auto disc_label=[](disc_integrity::DiscKind kind){
            return kind==disc_integrity::DiscKind::Japanese
                ? kon::tr("japonesa","Japanese") : kon::tr("inglesa","English");
        };
        bool installed_en_now=false,installed_jp_now=false;
        for(std::size_t idx=0;idx<isos.size();++idx){
            const auto& iso=isos[idx];
            report(std::string(kon::tr("Leyendo ","Reading "))+iso.filename().string()+"...",5);
            DiscImage image(iso);
            const auto info=image.inspect();
            const auto kind=info.kind;
            if(kind==disc_integrity::DiscKind::English)installed_en_now=true;
            else installed_jp_now=true;
            const auto target=extracted/disc_integrity::disc_folder(kind);
            const bool already_valid=disc_integrity::valid_disc(target,kind)
                && (kind==disc_integrity::DiscKind::Japanese || image.matches_file(*info.std_cpk,target/"PSP_GAME/USRDIR/std.cpk"));
            if(already_valid){report(std::string(kon::tr("La versión ","The "))+disc_label(kind)+kon::tr(" ya estaba instalada."," version was already installed."),85);continue;}
            const auto staging=extracted/(std::string(disc_integrity::disc_folder(kind))+".instalando");std::filesystem::remove_all(staging);
            std::uint64_t total=0,done=0;for(const auto& f:image.files())total+=f.size;
            const std::string label=disc_label(kind);
            if(!progress)std::cout<<kon::tr("Versión ","Version ")<<label<<(image.is_cso()?" (CSO)":"")<<kon::tr(": extrayendo ",": extracting ")<<image.files().size()<<kon::tr(" archivos ("," files (")<<total/1048576u<<kon::tr(" MB)...\n"," MB)...\n");
            unsigned last_pct=999;
            for(const auto& f:image.files()){
                image.extract(f,staging/std::filesystem::path(disc_integrity::canonical_iso_path(f.path)));
                done+=f.size;
                const unsigned pct=total?unsigned(done*100u/total):100u;
                if(progress){
                    const unsigned mapped=10u+(pct*70u)/100u;
                    if(mapped!=last_pct){last_pct=mapped;progress(std::string(kon::tr("Extrayendo versión ","Extracting "))+label+kon::tr(" ("," version (")+std::to_string(pct)+"%)...",mapped);}
                }else if(pct!=last_pct){last_pct=pct;std::cout<<"\r  "<<pct<<" %   "<<std::flush;}
            }
            if(!progress)std::cout<<"\n";
            report(std::string(kon::tr("Comprobando los archivos principales (","Checking main files ("))+label+kon::tr(")..."," version)..."),82);
            // If Prometheus/patched ISO kept original executable in EBOOT.OLD or BOOT.BIN, promote it to EBOOT.BIN.
            const auto staged_eboot=staging/"PSP_GAME/SYSDIR/EBOOT.BIN";
            const auto chosen_path=staging/std::filesystem::path(disc_integrity::canonical_iso_path(info.executable->path));
            if(chosen_path!=staged_eboot && std::filesystem::is_regular_file(chosen_path)){
                std::filesystem::copy_file(chosen_path,staged_eboot,std::filesystem::copy_options::overwrite_existing);
            }
            // Trim trailing zero padding if present on encrypted/decrypted ULJM05709 executable.
            disc_integrity::normalize_verified_executable(staged_eboot,staged_eboot);
            // If EBOOT.BIN is a re-signed ~PSP (different container hash), verify by decrypting it now
            // and store the verified decrypted ELF as EBOOT.BIN so future integrity checks pass.
            if(!disc_integrity::matches_executable_file(staged_eboot)){
                report(std::string(kon::tr("Verificando ejecutable re-firmado (","Verifying re-signed executable ("))+label+kon::tr(")..."," version)..."),84);
                const auto probe_elf=staging/"pkon.verify.elf";
                std::string dec_err;
                if(!decrypt_eboot_to_elf(root,staged_eboot,probe_elf,dec_err)){
                    std::error_code cleanup;std::filesystem::remove_all(staging,cleanup);
                    throw std::runtime_error(dec_err+kon::tr(" La instalación anterior se conserva."," The previous installation is kept."));
                }
                std::filesystem::copy_file(probe_elf,staged_eboot,std::filesystem::copy_options::overwrite_existing);
                std::error_code cleanup;std::filesystem::remove(probe_elf,cleanup);
            }
            if(const auto problem=disc_integrity::describe_disc_problem(staging,kind);!problem.empty()){
                std::error_code cleanup;std::filesystem::remove_all(staging,cleanup);
                throw std::runtime_error(problem+kon::tr(" La instalación anterior se conserva."," The previous installation is kept."));
            }
            disc_integrity::publish(staging,target);
            report(std::string(kon::tr("Versión ","The "))+label+kon::tr(" instalada."," version was installed."),88);
        }
        const bool jp=disc_integrity::valid_disc(extracted/"jp",disc_integrity::DiscKind::Japanese);
        const bool en=disc_integrity::valid_disc(extracted/"en",disc_integrity::DiscKind::English);
        if(!jp && !en)throw std::runtime_error(kon::tr("No hay ninguna versión instalada.","No version is installed."));
        // The game reads the shared sound bank (same in both discs) from the Japanese folder.
        if(!disc_integrity::valid_kon_snd_cpk(extracted/"jp"/disc_integrity::sound.path)){
            report(kon::tr("Preparando banco de sonido compartido...","Preparing shared sound bank..."),90);
            const auto from=extracted/"en/PSP_GAME/USRDIR/snd.cpk",to=extracted/"jp/PSP_GAME/USRDIR/snd.cpk";
            std::filesystem::create_directories(to.parent_path());
            auto staged=to;staged+=".instalando";
            std::filesystem::copy_file(from,staged,std::filesystem::copy_options::overwrite_existing);
            disc_integrity::publish(staged,to);
        }
        const auto elf=root/"analysis"/"executables"/"pkon.elf";
        if(!std::filesystem::is_regular_file(elf) || psprecomp::sha256_file(elf)!=kElfSha){
            std::filesystem::create_directories(elf.parent_path());
            const auto eboot=extracted/(jp?"jp":"en")/"PSP_GAME/SYSDIR/EBOOT.BIN";
            auto staged=elf;staged+=".instalando";
            report(kon::tr("Descifrando el programa del juego...","Decrypting the game program..."),94);
            std::string dec_err;
            if(!decrypt_eboot_to_elf(root,eboot,staged,dec_err))throw std::runtime_error(dec_err);
            disc_integrity::publish(staged,elf);
        }
        // Switch language cleanly: if the user installed an English disc (or only English is present),
        // activate English immediately; if only Japanese is present (or user explicitly installed only JP), set Japanese.
        const auto settings=root/"config"/"settings.ini";
        if(installed_en_now && en)kon::write_port_setting(settings,"language","en");
        else if(!en)kon::write_port_setting(settings,"language","ja");
        else if(installed_jp_now && !installed_en_now && jp && !kon::read_port_setting(settings,"language"))kon::write_port_setting(settings,"language","ja");
        report(kon::tr("Disco instalado correctamente.","Disc installed successfully."),100);
        if(!progress)std::cout<<kon::tr("\nDisco instalado. Configura idioma, FPS y gráficos desde el lanzador.\nPara jugar online: dentro del juego pulsa F8.\n",
            "\nDisc installed. Set language, FPS and graphics in the launcher.\nTo play online: press F8 in the game.\n");
        return 0;
    }catch(const std::exception& e){
        if(error_out)*error_out=e.what();
        if(!progress)std::cout<<"\nERROR: "<<e.what()<<kon::tr("\nNo se ha completado la instalación. Si vuelve a pasar, adjunta este mensaje en un issue.\n",
            "\nThe installation was not completed. If it happens again, attach this message to an issue.\n");
        return 1;
    }
}
}
