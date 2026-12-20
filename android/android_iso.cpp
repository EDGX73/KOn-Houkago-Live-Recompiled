// Install the disc assets from the player's own PSP ISO/CSO over SAF.
//
// The Activity opens the disc image with ACTION_OPEN_DOCUMENT and passes its
// file descriptor here. Shared kon::DiscImage reads ISO 9660 and CISO v1 (.cso)
// directly (no mount, no root), detects unsupported archives/PS3 HD ISOs/other
// PSP games, supports Japanese and English ULJM05709 patches (including
// Prometheus EBOOT.OLD, zero-padded and re-signed ~PSP executables), extracts
// to <root>/analysis/extracted/<jp|en>, verifies integrity, and publishes the
// shared sound bank under jp/.
#include "native_disc_integrity.hpp"
#include "native_iso_reader.hpp"
#include "native_port_settings.hpp"

#include <jni.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

void ensure_shared_sound(const std::filesystem::path& target,const std::filesystem::path& extracted){
    using namespace kon::disc_integrity;
    const auto jp=extracted/"jp";
    if(valid_kon_snd_cpk(jp/sound.path))return;
    const auto to=jp/sound.path;
    const auto temporary=std::filesystem::path(to.string()+".instalando");
    std::filesystem::create_directories(to.parent_path());
    std::filesystem::copy_file(target/sound.path,temporary,std::filesystem::copy_options::overwrite_existing);
    // The verified source remains available if publishing the shared copy fails.
    publish(temporary,to);
}

std::string install(JNIEnv* env,jobject activity,int fd,const std::filesystem::path& root){
    using namespace kon::disc_integrity;
    kon::DiscImage image(fd);
    const auto info=image.inspect();
    const auto kind=info.kind;
    const auto extracted=root/"analysis"/"extracted";
    const auto target=extracted/disc_folder(kind);
    const bool already_valid=valid_disc(target,kind)
        && (kind==DiscKind::Japanese || image.matches_file(*info.std_cpk,target/"PSP_GAME/USRDIR/std.cpk"));
    if(already_valid){
        ensure_shared_sound(target,extracted);
        std::filesystem::remove(root/"install_progress.txt");
        return disc_language(kind);
    }
    const auto staging=extracted/(std::string(disc_folder(kind))+".instalando");
    std::filesystem::remove_all(staging);
    struct StagingGuard{
        std::filesystem::path staging,progress_file;
        bool active=true;
        ~StagingGuard(){
            if(!active)return;
            std::error_code ec;
            std::filesystem::remove_all(staging,ec);
            std::filesystem::remove(progress_file,ec);
        }
    } guard{staging,root/"install_progress.txt"};
    std::uint64_t total=0,done=0;for(const auto& f:image.files())total+=f.size;
    std::ofstream progress(root/"install_progress.txt",std::ios::trunc);progress<<"0 "<<total<<"\n";progress.flush();
    for(const auto& f:image.files()){
        image.extract(f,staging/std::filesystem::path(canonical_iso_path(f.path)));done+=f.size;
        progress.seekp(0);progress<<(total?done*100u/total:100u)<<" "<<total<<"\n";progress.flush();
    }
    const auto staged_eboot=staging/"PSP_GAME/SYSDIR/EBOOT.BIN";
    const auto chosen_path=staging/std::filesystem::path(canonical_iso_path(info.executable->path));
    if(chosen_path!=staged_eboot && std::filesystem::is_regular_file(chosen_path)){
        std::filesystem::copy_file(chosen_path,staged_eboot,std::filesystem::copy_options::overwrite_existing);
    }
    // Validate the new candidate even if an old compiled module or ELF exists.
    // Never publish based only on the container magic and approximate size.
    if(!normalize_verified_executable(staged_eboot,staged_eboot)){
        bool ok=false;
        if(jclass cls=env->GetObjectClass(activity)){
            jmethodID method=env->GetMethodID(cls,"verifyStagedExecutable","(Ljava/lang/String;)Z");
            if(method && !env->ExceptionCheck()){
                if(jstring path=env->NewStringUTF(staged_eboot.c_str())){
                    if(!env->ExceptionCheck())ok=env->CallBooleanMethod(activity,method,path)==JNI_TRUE;
                    env->DeleteLocalRef(path);
                }
            }
            env->DeleteLocalRef(cls);
        }
        if(env->ExceptionCheck())env->ExceptionClear();
        if(!ok || !matches_executable_file(staged_eboot)){
            throw std::runtime_error(kon::tr("No se pudo verificar el programa. Usa tu ISO japonesa limpia ULJM05709 y aplica solo el parche para PSP. Se conserva la instalación anterior.","The program could not be verified. Use your clean Japanese ULJM05709 ISO and apply only the PSP patch. The previous installation is kept."));
        }
    }
    if(const auto problem=describe_disc_problem(staging,kind);!problem.empty()){
        throw std::runtime_error(problem+kon::tr(" La instalación anterior se conserva."," The previous installation is kept."));
    }
    // The target may already exist with only the shared snd.cpk (for example
    // after installing the English disc). Rename cannot replace a non-empty
    // directory, so replace the extracted folder; it contains no saves.
    publish(staging,target);
    guard.active=false;
    // The game always reads the shared sound bank from the Japanese folder.
    ensure_shared_sound(target,extracted);
    std::error_code rm_ec;
    std::filesystem::remove(root/"install_progress.txt",rm_ec);
    return disc_language(kind);
}
} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_edgx73_konrecompiled_MainActivity_nativeInstallIso(JNIEnv* env,jobject activity,jint fd,jstring destination){
    const char* text=env->GetStringUTFChars(destination,nullptr);
    if(!text)return env->NewStringUTF("ERROR: destino no válido");
    const std::string root(text);env->ReleaseStringUTFChars(destination,text);
    if(const auto saved=kon::read_port_setting(std::filesystem::path(root)/"config"/"settings.ini",kon::kUiLanguageKey))
        if(const auto language=kon::parse_ui_language(*saved))kon::ui_language()=*language;
    std::string result;
    try{
        result=install(env,activity,fd,std::filesystem::path(root));
    }catch(const std::exception& error){
        result=std::string("ERROR: ")+error.what();
    }
    return env->NewStringUTF(result.c_str());
}
