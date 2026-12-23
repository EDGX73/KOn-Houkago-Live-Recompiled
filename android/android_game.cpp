// Android entry point and host glue for the recompiled game.
//
// The game runtime (src/boot_probe.cpp, compiled as kon_main) renders into its
// own CPU framebuffer. GameActivity owns a SurfaceView; the JNI surface
// callbacks below hand its ANativeWindow to NativeWindow, which copies each
// finished frame. Input arrives from Java as a PSP pad bitmask (touch overlay
// or a controller); text input is delegated back to an EditText dialog.
#include "native_display_android.hpp"
#include "game_module_abi.hpp"
#include "../src/platform/scheduling.hpp"
#include "../src/platform/display_phase.hpp"
#include "native_gamepads.hpp"
#include "native_video_settings.hpp"
#include "native_logic_rate.hpp"
#include "native_game_menu.hpp"
#include "native_stats.hpp"
#include "ui_text.hpp"
#include <fstream>
#include <filesystem>
#include "kon_version.h"
#include "session_log.hpp"

#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <android/log.h>
#include <jni.h>
#include <unistd.h>
#include <dlfcn.h>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include "native_present_filter.hpp"
#include "native_vulkan_present_android.hpp"
#include <string>
#include <thread>
#include <vector>

int kon_main(int argc,char** argv);
extern "C" const char* kon_renderer_name() noexcept;

extern "C" void (*kon_android_game_register)(psprecomp::Runtime&) = nullptr;
#define KON_LOG(...) __android_log_print(ANDROID_LOG_INFO,"kon",__VA_ARGS__)

namespace kon::android_window {
namespace {
std::mutex surface_mutex;
ANativeWindow* window=nullptr;
unsigned window_w=0,window_h=0;
std::unique_ptr<AndroidVulkanPresenter> gpu_presenter; // under surface_mutex; null: frames are copied by the CPU
NativeGpuRaster* image_source=nullptr; // under surface_mutex: draws images gpu_presenter shows directly; null: only samples are asked for
void ask_for_samples(){if(image_source)image_source->set_direct_present(false);image_source=nullptr;}
std::atomic<unsigned> target_fps_{60};
std::atomic<bool> first_present_logged{false};
std::atomic<bool> focused_{true},closed_{false},surface_ready_{false};
NativeWindow* active=nullptr;
JavaVM* vm=nullptr;
jobject activity=nullptr;
std::thread game_thread;
std::mutex game_mutex;
void* loaded_module_handle=nullptr;

// Dedicated presentation thread: keeps ANativeWindow_lock/copy/unlockAndPost
// and 2x/3x/4x hires composition completely off the render/game thread.
std::mutex present_mutex;
std::condition_variable present_cv;
std::thread present_thread;
bool present_stop=false;
// Finished frames waiting for the window, oldest first. One late frame makes
// the render thread deliver two almost together: both are shown, one per
// refresh. On a screen slower than the game only the newest is kept, so
// waiting frames never add lag.
struct PendingFrame {std::vector<std::uint32_t> pixels;ScanoutCompose compose;unsigned w=0,h=0;std::chrono::steady_clock::time_point queued=std::chrono::steady_clock::now();};
constexpr std::size_t kPendingFrames=2;
kon::platform::VsyncSampler vsync_sampler;
std::deque<PendingFrame> pending_frames;
std::vector<std::uint32_t> spare_pixels;

bool drawn_by_gpu=false; // the last frame; presenter thread only

void queue_frame(PendingFrame frame){
    if(pending_frames.size()>=kPendingFrames){if(spare_pixels.empty())spare_pixels=std::move(pending_frames.front().pixels);pending_frames.pop_front();}
    pending_frames.push_back(std::move(frame));
    present_cv.notify_one();
}

void apply_frame_rate_hint(ANativeWindow* w,unsigned fps){
    if(!w || !fps)return;
    using SetFrameRateFn=int32_t(*)(ANativeWindow*,float,int8_t);
    // API 30; the library's own handle, as the default search does not see it.
    static const auto fn=[]{void* library=dlopen("libnativewindow.so",RTLD_NOW);return library?reinterpret_cast<SetFrameRateFn>(dlsym(library,"ANativeWindow_setFrameRate")):nullptr;}();
    if(fn)fn(w,static_cast<float>(fps),0);
}

// Serialize window destruction with the last post. No game memory is read
// here: a deferred compose only refers to a reserved image and frozen tiles.
void paint_surface(unsigned width,unsigned height,ScanoutCompose fill){
    if(!focused() || closed())return;
    std::lock_guard lock(surface_mutex);
    if(!window || !focused() || closed())return;
    if(gpu_presenter){
        try{
#ifdef KON_ANDROID_DIAG
            // Checks the CPU path on a window that Vulkan has already used.
            static const unsigned fail=[]{const char* v=std::getenv("KON_TEST_PRESENT_FAIL");return v?unsigned(std::strtoul(v,nullptr,10)):0u;}();static unsigned tried=0;
            if(fail && ++tried==fail)throw std::runtime_error("forced by the test");
#endif
            const bool shown=gpu_presenter->present(window,width,height,fill);
            if(!gpu_presenter->shows_images())ask_for_samples();
            if(shown){
                drawn_by_gpu=true;
                vsync_sampler.posted();
                if(!first_present_logged.exchange(true)){
                    const char* r=kon_renderer_name();
                    KON_LOG("first present %ux%u on the GPU, %u quarter turns, renderer=%s",width,height,gpu_presenter->quarter_turns(),r?r:"unknown");
                    kon::session_log().write("presenter=gpu width="+std::to_string(width)+" height="+std::to_string(height)+" renderer="+std::string(r?r:"unknown"));
                }
            }
            return;
        }catch(const std::exception& error){
            KON_LOG("GPU presentation off: %s",error.what());ask_for_samples();gpu_presenter.reset();drawn_by_gpu=false;window_w=window_h=0;
            kon::session_log().write(std::string("warning presenter gpu_off reason=")+error.what());
        }
    }
    {
        // The GPU presenter just stopped: the few frames already on their way
        // exist only as its images. The window keeps the last one meanwhile.
        ScanoutDirect frame;ScanoutTarget ask{nullptr,width,true};ask.direct=&frame;fill(ask);
        if(frame.image && !frame.samples)return;
    }
    if(width!=window_w || height!=window_h){
        if(ANativeWindow_setBuffersGeometry(window,static_cast<int32_t>(width),static_cast<int32_t>(height),WINDOW_FORMAT_RGBA_8888)!=0){
            window_w=window_h=0;
            return;
        }
        window_w=width;window_h=height;
    }
    ANativeWindow_Buffer buffer{};
    if(const auto error=ANativeWindow_lock(window,&buffer,nullptr)){
        static unsigned failures=0;if(failures++%600==0)KON_LOG("window lock failed: %d (%u)",int(error),failures);
        kon::session_log().once("presenter_lock_failed","warning presenter lock_failed");
        window_w=window_h=0;return;
    }
    if(buffer.bits && buffer.width==int(width) && buffer.height==int(height) && buffer.stride>=int(width)
            && (buffer.format==WINDOW_FORMAT_RGBA_8888 || buffer.format==WINDOW_FORMAT_RGBX_8888)){
        if(!first_present_logged.exchange(true)){
            const char* r=kon_renderer_name();
            KON_LOG("first present %ux%u (buffer %dx%d stride=%d) renderer=%s",width,height,buffer.width,buffer.height,buffer.stride,r?r:"unknown");
            kon::session_log().write("presenter=cpu width="+std::to_string(width)+" height="+std::to_string(height)+" renderer="+std::string(r?r:"unknown"));
        }
        fill(ScanoutTarget{static_cast<std::uint32_t*>(buffer.bits),unsigned(buffer.stride),true});
    }else window_w=window_h=0; // retry geometry after a surface transition
    if(ANativeWindow_unlockAndPost(window)!=0)window_w=window_h=0;
    else vsync_sampler.posted();
}

void ensure_presenter_started(){
    if(present_thread.joinable())return;
    present_stop=false;
    vsync_sampler.start();
    present_thread=std::thread([]{
        const kon::platform::FrameThreadScope scheduling(kon::platform::FrameThread::Main);
        std::vector<std::uint32_t> work_pixels;
        for(;;){
            ScanoutCompose compose;
            unsigned w=0,h=0;
            {
                std::unique_lock lock(present_mutex);
                present_cv.wait(lock,[]{return present_stop || !pending_frames.empty();});
                if(present_stop)break;
                if(const auto fps=target_fps_.load(std::memory_order_relaxed);pending_frames.size()>1 && fps &&
                   std::chrono::steady_clock::now()-pending_frames.front().queued>std::chrono::microseconds(1500000u/fps))pending_frames.pop_front();
                auto frame=std::move(pending_frames.front());pending_frames.pop_front();
                w=frame.w;h=frame.h;compose=std::move(frame.compose);
                vsync_sampler.arrived(frame.queued,!drawn_by_gpu);
                if(!compose){work_pixels.swap(frame.pixels);spare_pixels=std::move(frame.pixels);}
            }
            if(!w || !h || !focused() || closed())continue;
            if(compose){
                paint_surface(w,h,std::move(compose));
            }else if(work_pixels.size()>=static_cast<std::size_t>(w)*h){
                if(w==480 && h==272){
                    // The filter treats red and blue symmetrically. Convert
                    // once per source pixel and expand directly to the window.
                    for(auto& pixel:work_pixels)pixel=ScanoutTarget::swap_rb(pixel);
                    paint_surface(w*2,h*2,[&](ScanoutTarget target){
                        enlarge_scanout_2x(work_pixels.data(),w,h,target.pixels,target.stride);
                    });
                }else paint_surface(w,h,[&](ScanoutTarget target){
                    if(!target.pixels)return;
                    for(unsigned y=0;y<h;++y)target.copy_row(target.pixels+std::size_t(y)*target.stride,
                                                            work_pixels.data()+std::size_t(y)*w,w);
                });
            }
        }
    });
}

std::string utf8(JNIEnv* env,jstring value){
    if(!value)return {};
    const char* text=env->GetStringUTFChars(value,nullptr);
    if(!text)return {};
    std::string out(text);
    env->ReleaseStringUTFChars(value,text);
    return out;
}

std::wstring widen(const std::string& text){
    std::wstring out;out.reserve(text.size());
    for(std::size_t i=0;i<text.size();){
        const auto c=static_cast<unsigned char>(text[i++]);std::uint32_t v=c;
        if(c>=0x80){
            unsigned extra=c<0xE0?1:c<0xF0?2:3;v=c&(0x3F>>extra);
            if(i+extra>text.size()){out+=L'?';break;}
            for(unsigned n=0;n<extra;++n)v=(v<<6)|(static_cast<unsigned char>(text[i++])&0x3F);
        }
        out+=static_cast<wchar_t>(v);
    }
    return out;
}

std::string narrow(const std::wstring& text){
    std::string out;out.reserve(text.size());
    for(const wchar_t c:text){
        auto v=static_cast<std::uint32_t>(c);
        if(v<0x80)out+=char(v);
        else if(v<0x800){out+=char(0xC0|(v>>6));out+=char(0x80|(v&0x3F));}
        else if(v<0x10000){out+=char(0xE0|(v>>12));out+=char(0x80|((v>>6)&0x3F));out+=char(0x80|(v&0x3F));}
        else{out+=char(0xF0|(v>>18));out+=char(0x80|((v>>12)&0x3F));out+=char(0x80|((v>>6)&0x3F));out+=char(0x80|(v&0x3F));}
    }
    return out;
}
} // namespace

void set_surface(ANativeWindow* value){
    if(value)ANativeWindow_acquire(value);
    std::lock_guard lock(surface_mutex);
    if(gpu_presenter)gpu_presenter->detach();
    if(window)ANativeWindow_release(window);
    window=value;
    window_w=0;window_h=0;
    if(window){
        apply_frame_rate_hint(window,target_fps_.load(std::memory_order_relaxed));
    }
    surface_ready_.store(window!=nullptr,std::memory_order_release);
}

void set_target_fps(unsigned fps){
    if(!fps)return;
    target_fps_.store(fps,std::memory_order_relaxed);
    std::lock_guard lock(surface_mutex);
    if(window)apply_frame_rate_hint(window,fps);
}

void set_gpu(const NativeVulkanShare& share){
    std::lock_guard lock(surface_mutex);
    ask_for_samples();gpu_presenter.reset();
    if(!share)return;
    try{
        gpu_presenter=std::make_unique<AndroidVulkanPresenter>(share);
        // The rasterizer refuses with KON_LEGACY_SCANOUT=1 or KON_PRESENT_CAPTURE_DIR.
        if((image_source=share.raster))image_source->set_direct_present(true);
    }catch(const std::exception& error){KON_LOG("GPU presentation unavailable: %s",error.what());kon::session_log().write(std::string("warning presenter gpu_unavailable reason=")+error.what());}
}

void present_async_swap(std::vector<std::uint32_t>& pixels,unsigned width,unsigned height){
    if(pixels.empty() || !width || !height)return;
    std::lock_guard lock(present_mutex);
    ensure_presenter_started();
    PendingFrame frame{std::move(pixels),{},width,height};
    pixels=std::move(spare_pixels);spare_pixels={}; // reuse the allocation
    queue_frame(std::move(frame));
}

void present_async_compose(ScanoutCompose compose,unsigned width,unsigned height){
    if(!compose || !width || !height)return;
    std::lock_guard lock(present_mutex);
    ensure_presenter_started();
    queue_frame({{},std::move(compose),width,height});
}

void stop_presenter(){
    std::thread t;
    {
        std::lock_guard lock(present_mutex);
        present_stop=true;
        pending_frames.clear();
        t=std::move(present_thread);
    }
    present_cv.notify_all();
    if(t.joinable())t.join();
    vsync_sampler.stop();
    std::lock_guard lock(surface_mutex);
    ask_for_samples();gpu_presenter.reset(); // before the rasterizer's device goes away
}

void clear_surface(){
    // Stop starting new posts before waiting for the current one. Android
    // requires the last writer to finish before surfaceDestroyed returns.
    surface_ready_.store(false,std::memory_order_release);
    std::lock_guard lock(surface_mutex);
    if(gpu_presenter)gpu_presenter->detach();
    if(window){ANativeWindow_release(window);window=nullptr;}
    window_w=0;window_h=0;
}

bool focused(){return focused_.load(std::memory_order_relaxed) && surface_ready_.load(std::memory_order_acquire);}
void set_focused(bool value){focused_.store(value,std::memory_order_relaxed);}
bool closed(){return closed_.load(std::memory_order_relaxed);}
void set_closed(bool value){closed_.store(value,std::memory_order_relaxed);}

void set_active_window(NativeWindow* value){
    std::lock_guard lock(game_mutex);
    active=value;
}

void clear_active_window(NativeWindow* value){
    std::lock_guard lock(game_mutex);
    if(active==value)active=nullptr;
}

void request_text(std::wstring description,std::wstring initial,unsigned limit){
    JNIEnv* env=nullptr;bool attached=false;
    if(!vm)return;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK){
        if(vm->AttachCurrentThread(&env,nullptr)!=JNI_OK)return;
        attached=true;
    }
    jobject target=nullptr;
    {
        std::lock_guard lock(game_mutex);
        if(activity)target=env->NewLocalRef(activity);
    }
    if(target){
        auto to_jstring=[&](const std::wstring& s)->jstring{
            std::vector<jchar> utf16;
            utf16.reserve(s.size());
            for(wchar_t w:s){
                const auto cp=static_cast<std::uint32_t>(w);
                if(cp<=0xFFFFu)utf16.push_back(static_cast<jchar>(cp));
                else if(cp<=0x10FFFFu){
                    const auto u=cp-0x10000u;
                    utf16.push_back(static_cast<jchar>(0xD800u+(u>>10)));
                    utf16.push_back(static_cast<jchar>(0xDC00u+(u&0x3FFu)));
                }
            }
            return env->NewString(utf16.data(),static_cast<jsize>(utf16.size()));
        };
        jstring d=to_jstring(description);
        jstring i=(!env->ExceptionCheck())?to_jstring(initial):nullptr;
        jclass cls=(!env->ExceptionCheck())?env->GetObjectClass(target):nullptr;
        jmethodID method=(cls && !env->ExceptionCheck())?env->GetMethodID(cls,"requestTextInput","(Ljava/lang/String;Ljava/lang/String;I)V"):nullptr;
        if(method && d && i && !env->ExceptionCheck())env->CallVoidMethod(target,method,d,i,jint(limit));
        if(env->ExceptionCheck())env->ExceptionClear();
        if(d)env->DeleteLocalRef(d);
        if(i)env->DeleteLocalRef(i);
        if(cls)env->DeleteLocalRef(cls);
        env->DeleteLocalRef(target);
    }
    if(attached)vm->DetachCurrentThread();
}

// START + SELECT: the Activity owns the menu, so the game only asks for it.
void request_menu(){
    JNIEnv* env=nullptr;bool attached=false;
    if(!vm)return;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK){
        if(vm->AttachCurrentThread(&env,nullptr)!=JNI_OK)return;
        attached=true;
    }
    jobject target=nullptr;
    {
        std::lock_guard lock(game_mutex);
        if(activity)target=env->NewLocalRef(activity);
    }
    if(target){
        if(jclass cls=env->GetObjectClass(target)){
            if(jmethodID method=env->GetMethodID(cls,"requestMenu","()V"))env->CallVoidMethod(target,method);
            env->DeleteLocalRef(cls);
        }
        if(env->ExceptionCheck())env->ExceptionClear();
        env->DeleteLocalRef(target);
    }
    if(attached)vm->DetachCurrentThread();
}

void deliver_text_result(std::wstring text,bool accepted){
    std::lock_guard lock(game_mutex);
    if(active)active->deliver_text(std::move(text),accepted);
}

void online_result(std::wstring){}
std::wstring online_action(int,const std::wstring&){return {};}
} // namespace kon::android_window

using namespace kon::android_window;

namespace {
std::string g_root;
std::string g_language;
std::string g_module_error;

void stop_game_thread(JNIEnv* env=nullptr){
    set_closed(true);
    std::thread thread;
    {
        std::lock_guard lock(game_mutex);
        if(game_thread.joinable())thread=std::move(game_thread);
    }
    if(thread.joinable())thread.join();
    stop_presenter();
    void* old_handle=nullptr;
    jobject old_activity=nullptr;
    {
        std::lock_guard lock(game_mutex);
        kon_android_game_register=nullptr;
        kon::bind_rate_mirror(nullptr,nullptr,nullptr,nullptr,nullptr);
        old_handle=loaded_module_handle;
        loaded_module_handle=nullptr;
        if(env && activity){old_activity=activity;activity=nullptr;}
    }
    if(old_activity && env)env->DeleteGlobalRef(old_activity);
    if(old_handle)dlclose(old_handle);
}
}

extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* java,void* reserved){
    (void)reserved;
    vm=java;
    kon::session_signal_detail::refresh_modules();
    kon::session_signal_detail::install_android_crash_handler();
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeStart(JNIEnv* env,jobject thiz,jstring root,jstring language,jstring module){
    const std::string module_path=utf8(env,module);
    const std::string root_path=utf8(env,root);
    const std::string lang_value=utf8(env,language);
    g_module_error.clear();
    if(const auto saved=kon::read_port_setting(std::filesystem::path(root_path)/"config"/"settings.ini",kon::kUiLanguageKey))
        if(const auto chosen=kon::parse_ui_language(*saved))kon::ui_language()=*chosen;
    if(root_path.empty()){
        g_module_error=kon::tr("ruta de datos vacía","empty data folder");
        return JNI_FALSE;
    }
    if(module_path.empty()){
        g_module_error=kon::tr("ruta del módulo vacía","empty module path");
        KON_LOG("game module path is empty");
        return JNI_FALSE;
    }
    stop_game_thread(env);
    void* module_handle=dlopen(module_path.c_str(),RTLD_NOW|RTLD_LOCAL);
    if(!module_handle){
        const char* reason=dlerror();
        g_module_error=std::string(kon::tr("no se pudo cargar el módulo: ","the module could not be loaded: "))+(reason?reason:kon::tr("error desconocido","unknown error"));
        KON_LOG("cannot load game module %s: %s",module_path.c_str(),reason?reason:"unknown");
        return JNI_FALSE;
    }
    auto register_game=reinterpret_cast<void(*)(psprecomp::Runtime&)>(dlsym(module_handle,"kon_game_register"));
    if(!register_game){
        g_module_error=kon::tr("el módulo no exporta kon_game_register","the module does not export kon_game_register");
        KON_LOG("game module %s does not export kon_game_register",module_path.c_str());
        dlclose(module_handle);
        return JNI_FALSE;
    }
    auto game_abi=reinterpret_cast<const char*(*)()>(dlsym(module_handle,"kon_game_abi"));
    if(!game_abi || !game_abi() || std::strcmp(game_abi(),kGameModuleAbi)!=0){
        g_module_error=std::string(kon::tr("el módulo no declara la ABI ","the module does not declare ABI "))+kGameModuleAbi+
            kon::tr(" (¿preparado con otra versión de la app?)"," (prepared with another version of the app?)");
        KON_LOG("game module %s does not declare ABI %s",module_path.c_str(),kGameModuleAbi);
        dlclose(module_handle);
        return JNI_FALSE;
    }
    // Borrow the exact module owned by this session. Its symbols remain valid
    // until stop_game_thread joins both workers and unbinds the mirror.
    kon::bind_rate_mirror(
        static_cast<std::uint32_t*>(dlsym(module_handle,"kon_logic_frame_ticks")),
        static_cast<std::uint32_t*>(dlsym(module_handle,"kon_logic_step30")),
        static_cast<std::uint32_t*>(dlsym(module_handle,"kon_logic_fps")),
        static_cast<float*>(dlsym(module_handle,"kon_logic_frame_ticks_f")),
        static_cast<float*>(dlsym(module_handle,"kon_logic_smooth_factor")));
    kon_android_game_register=register_game;
    kon::session_signal_detail::refresh_modules();
    {
        std::lock_guard lock(game_mutex);
        loaded_module_handle=module_handle;
        if(activity)env->DeleteGlobalRef(activity);
        activity=env->NewGlobalRef(thiz);
    }
    g_root=root_path;
    g_language=lang_value;
    set_closed(false);
    set_focused(true);
    first_present_logged.store(false);
    kon::NativeWindow::fps_value().store(0.0,std::memory_order_relaxed);
    {
        std::lock_guard lock(game_mutex);
        game_thread=std::thread([]{
#ifdef KON_ANDROID_DIAG
            if(std::ifstream extra{g_root+"/diag_env.txt"})for(std::string line;std::getline(extra,line);)
                if(const auto at=line.find('=');at!=std::string::npos)setenv(line.substr(0,at).c_str(),line.substr(at+1).c_str(),1);
#endif
            const kon::platform::FrameThreadScope scheduling(kon::platform::FrameThread::Main);
            const std::string root=g_root,language=g_language;
            KON_LOG("starting game root=%s language=%s",root.c_str(),language.c_str());
            if(chdir(root.c_str())!=0)std::fprintf(stderr,"kon: cannot chdir to %s\n",root.c_str());
            std::vector<std::string> args{"kon_game","--root",root,"--language",language,"--window"};
#ifdef KON_ANDROID_DIAG
            // Local measurement builds only: one extra argument per line
            // (synthetic input replays). Never defined in a published APK.
            if(std::ifstream extra{"diag_args.txt"})for(std::string line;std::getline(extra,line);)if(!line.empty())args.push_back(line);
#endif
            std::vector<char*> argv;
            for(auto& arg:args)argv.push_back(arg.data());
            try{
                kon_main(static_cast<int>(argv.size()),argv.data());
                KON_LOG("game exited");
            }catch(const std::exception& error){
                KON_LOG("game failed: %s",error.what());
                std::fprintf(stderr,"kon: game failed: %s\n",error.what());
            }catch(...){
                KON_LOG("game failed with an unknown error");
                std::fprintf(stderr,"kon: game failed with an unknown error\n");
            }
            set_closed(true);
        });
    }
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeStop(JNIEnv* env,jobject){
    stop_game_thread(env);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeLastError(JNIEnv* env,jobject){
    return env->NewStringUTF(g_module_error.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeSurfaceCreated(JNIEnv* env,jobject,jobject surface){
    ANativeWindow* value=ANativeWindow_fromSurface(env,surface);
    set_surface(value);
    if(value)ANativeWindow_release(value);
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeSurfaceChanged(JNIEnv* env,jobject,jobject surface,jint,jint){
    ANativeWindow* value=ANativeWindow_fromSurface(env,surface);
    set_surface(value);
    if(value)ANativeWindow_release(value);
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeSurfaceDestroyed(JNIEnv*,jobject){
    clear_surface();
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeFocus(JNIEnv*,jobject,jboolean focused){
    const bool on=focused==JNI_TRUE;
    if(focused_.load(std::memory_order_relaxed)!=on)kon::session_log().write(on?"app foreground":"app background");
    if(!on)kon::GamepadHub::instance().clear();
    set_focused(on);
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeTouch(JNIEnv*,jobject,jint buttons,jint x,jint y,jboolean active){
    kon::PadState state;
    state.buttons=std::uint32_t(buttons);
    state.x=static_cast<std::uint8_t>(std::clamp(int(x),0,255));
    state.y=static_cast<std::uint8_t>(std::clamp(int(y),0,255));
    state.valid=active==JNI_TRUE;
    kon::GamepadHub::instance().submit(1,{"touch",0,0,kon::InputStyle::PlayStation},state);
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeGamepad(JNIEnv* env,jobject,jint device,jstring name,jint buttons,jint x,jint y,jboolean connected,jboolean controller){
    const auto id=std::uint64_t(100)+std::uint32_t(device);
    if(connected!=JNI_TRUE){
        kon::GamepadHub::instance().remove(id);
        return;
    }
    kon::PadState state;
    state.buttons=std::uint32_t(buttons);
    state.x=static_cast<std::uint8_t>(std::clamp(int(x),0,255));
    state.y=static_cast<std::uint8_t>(std::clamp(int(y),0,255));
    state.valid=true;
    const auto style=controller==JNI_TRUE?kon::InputStyle::Xbox:kon::InputStyle::Keyboard;
    kon::GamepadHub::instance().submit(id,{utf8(env,name),0,0,style},state);
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeTextResult(JNIEnv* env,jobject,jstring text,jboolean accepted){
    deliver_text_result(widen(utf8(env,text)),accepted==JNI_TRUE);
}

extern "C" JNIEXPORT jdouble JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeFps(JNIEnv*,jclass){
    return kon::NativeWindow::show_fps().load()?kon::NativeWindow::fps_value().load():-1.;
}

extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeSetVideo(JNIEnv*,jobject,jint fps,jint scale,jint fullscreen,jint show_fps){
    {
        std::string changes;
        const auto add=[&](const std::string& text){if(!changes.empty())changes+=' ';changes+=text;};
        if(fps>0)add("fps="+std::to_string(fps));
        if(scale>0)add("scale="+std::to_string(scale));
        if(fullscreen>=0)add("fullscreen="+std::to_string(fullscreen?1:0));
        if(show_fps>=0)add("show_fps="+std::to_string(show_fps?1:0));
        if(!changes.empty())kon::session_log().write("setting video "+changes);
    }
    kon::VideoRequest request;
    if(fps>0)request.fps=static_cast<unsigned>(fps);
    if(scale>0)request.scale=static_cast<unsigned>(scale);
    request.fullscreen=fullscreen<0?-1:(fullscreen?1:0);
    request.show_fps=show_fps<0?-1:(show_fps?1:0);
    kon::request_video(request);
}

// In-game menu. The runtime stops the game while it is open (not in network play).
extern "C" JNIEXPORT void JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeMenu(JNIEnv*,jclass,jboolean open){
    kon::GameMenu::instance().set_open(open==JNI_TRUE);
}

// {paused, in song, network play, fps, scale, scale limit}
extern "C" JNIEXPORT jintArray JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeMenuState(JNIEnv* env,jclass){
    const auto& menu=kon::GameMenu::instance();
    const jint values[]{menu.paused.load()?1:0,menu.in_song.load()?1:0,menu.network.load()?1:0,
        jint(menu.fps.load()),jint(menu.scale.load()),jint(menu.scale_limit.load())};
    jintArray out=env->NewIntArray(6);
    if(out)env->SetIntArrayRegion(out,0,6,values);
    return out;
}

// The game thread has finished (failure or the game's own exit).
extern "C" JNIEXPORT jboolean JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeEnded(JNIEnv*,jclass){
    return closed()?JNI_TRUE:JNI_FALSE;
}

// {speed %, frame ms, worst frame ms, width, height}; 0: not measured yet
extern "C" JNIEXPORT jdoubleArray JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeStats(JNIEnv* env,jclass){
    const auto& stats=kon::StatsValues::instance();
    const jdouble values[]{stats.speed_percent.load(),stats.frame_ms.load(),stats.worst_ms.load(),
        double(stats.width.load()),double(stats.height.load())};
    jdoubleArray out=env->NewDoubleArray(5);
    if(out)env->SetDoubleArrayRegion(out,0,5,values);
    return out;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_edgx73_konrecompiled_GameActivity_nativeRendererName(JNIEnv* env,jobject){
    const char* name=kon_renderer_name();
    return env->NewStringUTF(name?name:"unknown");
}
