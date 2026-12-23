#pragma once
#include "native_gpu_raster.hpp"
#include "native_port_settings.hpp"
#include "native_present_filter.hpp"
#include "psprecomp/guest_memory.hpp"
#include "native_controls.hpp"
#include "native_gamepads.hpp"
#include "native_memory_view.hpp"
#include "kon_version.h"
#if defined(KON_HAS_NATIVE_VULKAN) && defined(_WIN32)
#include "native_vulkan_present.hpp"
#endif
#ifdef _WIN32
#include "native_menu_windows.hpp"
#include "native_stats_windows.hpp"
#include "bug_report_windows.hpp"
#include "session_log.hpp"
#else
#include "native_stats.hpp"
#endif
#ifdef __ANDROID__
#include <iostream>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif
#include <cwchar>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <functional>
#include <stdexcept>
#include <vector>
#ifndef _WIN32
#include "native_display_android.hpp"
#endif
namespace kon {
inline std::uint32_t psp_pixel_bgra(std::uint32_t pixel,unsigned format) {
    unsigned r,g,b,a;
    const auto five=[](unsigned c){return (c<<3u)|(c>>2u);};
    if(format==0){r=five(pixel&31);g=((pixel>>5)&63);g=(g<<2u)|(g>>4u);b=five((pixel>>11)&31);a=255;}
    else if(format==1){r=five(pixel&31);g=five((pixel>>5)&31);b=five((pixel>>10)&31);a=(pixel&0x8000u)?255:0;}
    else if(format==2){r=(pixel&15)*17;g=((pixel>>4)&15)*17;b=((pixel>>8)&15)*17;a=((pixel>>12)&15)*17;}
    else if(format==3){r=pixel&255;g=(pixel>>8)&255;b=(pixel>>16)&255;a=pixel>>24;}
    else throw std::invalid_argument("Unknown framebuffer pixel format");
    return b|(g<<8u)|(r<<16u)|(a<<24u);
}
// The window, its message loop and all GDI painting run on a dedicated
// presentation thread, so painting never delays original game code. The game
// thread only hands over finished pixel buffers and reads keyboard bits.
#ifdef _WIN32
class NativeWindow {
public:
    // Process-wide presentation settings, set once before the window exists.
    static std::string& preferred_adapter(){static std::string name;return name;}
#ifdef KON_HAS_NATIVE_VULKAN
    static NativeVulkanShare& gpu_share(){static NativeVulkanShare share;return share;}
#endif
    static bool& gdi_only(){static bool value=false;return value;}
    // Silent test runs: the window still presents, but off screen, unfocused and off the taskbar.
    static bool& hidden(){static bool value=false;return value;}
    // Full screen when the window opens (the saved setting); F11 toggles it.
    static bool& start_fullscreen(){static bool value=false;return value;}
    // FPS counter in the corner: F3 shows/hides it at any time; the services
    // set the saved state before the window opens and save each change.
    static std::atomic<bool>& show_fps(){static std::atomic<bool> value{true};return value;}
    static std::atomic<int>& fps_position(){static std::atomic<int> value{int(FpsPosition::TopLeft)};return value;}
    static std::atomic<int>& fps_size(){static std::atomic<int> value{int(FpsSize::Small)};return value;}
    static std::atomic<int>& fps_style(){static std::atomic<int> value{int(FpsStyle::Clean)};return value;}
    static std::function<void(bool)>& fps_toggled(){static std::function<void(bool)> f;return f;}
    // In-game menu: where its settings are saved, and the folder with the last failure report.
    static std::function<void(const std::string&,const std::string&)>& save_setting(){static std::function<void(const std::string&,const std::string&)> f;return f;}
    static std::filesystem::path& root_folder(){static std::filesystem::path path;return path;}
    void request_menu(){if(const auto w=window_.load())PostMessageW(w,WM_APP+4,0,0);}
    std::string presenter_name()const{std::lock_guard lock(mutex_);return presenter_name_;}
    // Borderless full screen on the window's monitor (any thread).
    bool fullscreen()const{return fullscreen_.load();}
    void set_fullscreen(bool on){if(const auto w=window_.load())PostMessageW(w,WM_APP+2,on?1:0,0);}
    NativeWindow(){
        thread_=std::thread([this]{run();});
        std::unique_lock lock(mutex_);ready_cv_.wait(lock,[this]{return ready_;});
        if(!window_){lock.unlock();thread_.join();throw std::runtime_error("Cannot create native game window");}
    }
    ~NativeWindow(){if(const auto w=window_.load())PostMessageW(w,WM_APP+1,0,0);if(thread_.joinable())thread_.join();release_overlay();}
    void pump(){} // the presentation thread owns the message loop
    bool closed() const{return closed_.load();}
    bool minimized() const{const auto w=window_.load();return w && IsIconic(w);}
    // Frames handed to the window (the title's FPS counts these).
    std::uint64_t window_frames() const{return frames_submitted_.load(std::memory_order_relaxed);}
    bool focused() const{const auto w=window_.load();return w && GetForegroundWindow()==w;}
    std::uint32_t consume_key_presses(){if(!focused())keyboard_.lose_focus();return keyboard_.consume();}
    std::uint32_t peek_key_presses(){if(!focused())keyboard_.lose_focus();return keyboard_.peek();}
    void acknowledge_key_presses(std::uint32_t delivered){keyboard_.acknowledge(delivered);}
    // On-screen keyboard (sceUtilityOsk): a text box over the game window. The
    // game keeps running; the result is polled until the player accepts or cancels.
    struct TextInput {std::wstring text;bool accepted=false;};
    void begin_text_input(std::wstring description,std::wstring initial,unsigned limit){
        {std::lock_guard lock(mutex_);text_description_=std::move(description);text_initial_=std::move(initial);text_limit_=limit;text_result_.reset();}
        if(const auto w=window_.load())PostMessageW(w,WM_APP+3,0,0);
        else{std::lock_guard lock(mutex_);text_result_=TextInput{text_initial_,false};}
    }
    std::optional<TextInput> text_input_result(){std::lock_guard lock(mutex_);auto result=std::move(text_result_);text_result_.reset();return result;}
    // Online play window (F8, see native_online.hpp): the services carry out
    // each action and answer with the text to show (Code: the room code).
    enum class OnlineAction {Status,Host,Join,Leave,Code};
    using OnlineHandler=std::function<std::wstring(OnlineAction,const std::wstring&)>;
    void set_online_handler(OnlineHandler handler){
        {std::lock_guard lock(mutex_);online_handler_=std::move(handler);}
        // Diagnostic (KON_OPEN_ONLINE): open the window at once, as F8 does.
        if(std::getenv("KON_OPEN_ONLINE"))if(const auto w=window_.load())PostMessageW(w,WM_KEYDOWN,VK_F8,0);
    }
    static std::uint64_t host_us(){return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
    // Input latency inside the port: from the controller read used by a frame
    // to that frame's hand-off to Vulkan (DWM and the monitor come after).
    struct Latency {std::uint64_t frames=0,total_us=0,max_us=0;};
    Latency take_latency(){std::lock_guard lock(mutex_);const auto result=latency_;latency_={};return result;}
    // Hands `pixels` over and returns the previous unconsumed buffer in it, so
    // a caller presenting every frame reuses two buffers instead of allocating.
    void present_swap(std::vector<std::uint32_t>& pixels,unsigned width,unsigned height,bool new_frame,std::uint64_t input_us=0) {
        {std::lock_guard lock(mutex_);incoming_compose_={};incoming_.swap(pixels);incoming_width_=width;incoming_height_=height;if(new_frame)incoming_input_us_=input_us;}
        if(new_frame)frames_submitted_.fetch_add(1,std::memory_order_relaxed);
        if(const auto w=window_.load())InvalidateRect(w,nullptr,FALSE);
    }
    // Deferred image: `compose` fills the pixels on the presentation thread
    // (large internal-resolution frames are built there, off the render thread).
    // A newer submission replaces one not yet shown; it is then never called.
    using Compose=ScanoutCompose;
    void present_compose(Compose compose,unsigned width,unsigned height,bool new_frame,std::uint64_t input_us=0){
        {std::lock_guard lock(mutex_);incoming_compose_=std::move(compose);incoming_.clear();incoming_width_=width;incoming_height_=height;if(new_frame)incoming_input_us_=input_us;}
        if(new_frame)frames_submitted_.fetch_add(1,std::memory_order_relaxed);
        if(const auto w=window_.load())InvalidateRect(w,nullptr,FALSE);
    }
    void present(std::vector<std::uint32_t> pixels,unsigned width,unsigned height,bool new_frame,std::uint64_t input_us=0) {
        {std::lock_guard lock(mutex_);incoming_compose_={};incoming_=std::move(pixels);incoming_width_=width;incoming_height_=height;if(new_frame)incoming_input_us_=input_us;}
        if(new_frame)frames_submitted_.fetch_add(1,std::memory_order_relaxed);
        if(const auto w=window_.load())InvalidateRect(w,nullptr,FALSE);
    }
private:
    std::thread thread_;mutable std::mutex mutex_;std::string presenter_name_="gdi";std::condition_variable ready_cv_;bool ready_=false;
    std::atomic<HWND> window_{nullptr};std::atomic<bool> closed_{false},fullscreen_{false};std::atomic<std::uint64_t> frames_submitted_{0};
    WINDOWPLACEMENT placement_{sizeof(WINDOWPLACEMENT)}; // windowed position, kept while full screen
    void apply_fullscreen(HWND hwnd,bool on){
        if(on==fullscreen_.load() || hidden())return;
        if(on){
            GetWindowPlacement(hwnd,&placement_);MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor);
            SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_VISIBLE);
            const auto& r=monitor.rcMonitor;SetWindowPos(hwnd,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED|SWP_NOOWNERZORDER);
        }else{
            SetWindowLongPtrW(hwnd,GWL_STYLE,WS_OVERLAPPEDWINDOW|WS_VISIBLE);SetWindowPlacement(hwnd,&placement_);
            SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_FRAMECHANGED);
        }
        fullscreen_=on;
#ifdef KON_HAS_NATIVE_VULKAN
        if(vulkan_)vulkan_->resized();
#endif
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    NativeKeyboard keyboard_;
    std::wstring text_description_,text_initial_;unsigned text_limit_=0;std::optional<TextInput> text_result_; // guarded by mutex_
    HWND text_box_=nullptr,text_edit_=nullptr;HFONT text_font_=nullptr; // presentation thread
    void open_text_input(HWND parent){
        std::wstring description,initial;unsigned limit;
        {std::lock_guard lock(mutex_);description=text_description_;initial=text_initial_;limit=text_limit_;}
        if(text_box_)finish_text_input(false);
        if(hidden()){std::lock_guard lock(mutex_);text_result_=TextInput{initial,false};return;} // silent tests keep the original text
        static bool registered=false;const auto instance=GetModuleHandleW(nullptr);
        if(!registered){WNDCLASSW wc{};wc.lpfnWndProc=text_procedure;wc.hInstance=instance;wc.lpszClassName=L"KonTextInput";wc.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));registered=RegisterClassW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;}
        using GetDpi=UINT(WINAPI*)(HWND);unsigned dpi=96;
        if(const auto get=reinterpret_cast<GetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow")))dpi=std::max(96u,get(parent));
        const auto px=[dpi](int v){return MulDiv(v,int(dpi),96);};
        const int width=px(460),height=px(150);
        RECT game{};GetWindowRect(parent,&game);
        text_box_=CreateWindowExW(WS_EX_TOPMOST|WS_EX_DLGMODALFRAME,L"KonTextInput",tr(L"Teclado de la PSP",L"PSP keyboard"),WS_POPUP|WS_CAPTION|WS_SYSMENU,
            (game.left+game.right-width)/2,(game.top+game.bottom-height)/2,width,height,parent,nullptr,instance,this);
        if(!text_box_){std::lock_guard lock(mutex_);text_result_=TextInput{initial,false};return;}
        RECT client{};GetClientRect(text_box_,&client);
        text_font_=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        const auto make=[&](const wchar_t* type,const wchar_t* text,DWORD style,int x,int y,int w,int h,int id){
            const auto control=CreateWindowExW(std::wcscmp(type,L"EDIT")==0?WS_EX_CLIENTEDGE:0,type,text,WS_CHILD|WS_VISIBLE|style,x,y,w,h,text_box_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
            SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(text_font_),TRUE);return control;};
        const int margin=px(12),inner=client.right-2*margin;
        make(L"STATIC",description.empty()?tr(L"Escribe el texto:",L"Type the text:"):description.c_str(),SS_LEFT|SS_NOPREFIX,margin,px(10),inner,px(22),0);
        text_edit_=make(L"EDIT",initial.c_str(),ES_AUTOHSCROLL|WS_TABSTOP,margin,px(38),inner,px(28),100);
        if(limit)SendMessageW(text_edit_,EM_SETLIMITTEXT,limit,0);
        make(L"BUTTON",tr(L"Aceptar (Intro)",L"Accept (Enter)"),BS_DEFPUSHBUTTON|WS_TABSTOP,client.right-margin-px(250),client.bottom-px(42),px(130),px(30),IDOK);
        make(L"BUTTON",tr(L"Cancelar (Esc)",L"Cancel (Esc)"),BS_PUSHBUTTON|WS_TABSTOP,client.right-margin-px(112),client.bottom-px(42),px(112),px(30),IDCANCEL);
        const auto previous=SetWindowLongPtrW(text_edit_,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(edit_procedure));SetPropW(text_edit_,L"KonPrevious",reinterpret_cast<HANDLE>(previous));
        EnableWindow(parent,FALSE);ShowWindow(text_box_,SW_SHOW);SetForegroundWindow(text_box_);SetFocus(text_edit_);SendMessageW(text_edit_,EM_SETSEL,0,-1);
    }
    void finish_text_input(bool accepted){
        if(!text_box_)return;
        std::wstring text;
        if(text_edit_){text.resize(std::size_t(GetWindowTextLengthW(text_edit_))+1u);text.resize(std::size_t(GetWindowTextW(text_edit_,text.data(),int(text.size()))));}
        const auto box=text_box_;text_box_=nullptr;text_edit_=nullptr;
        if(const auto parent=GetParent(box)){EnableWindow(parent,TRUE);SetForegroundWindow(parent);SetFocus(parent);}
        DestroyWindow(box);if(text_font_){DeleteObject(text_font_);text_font_=nullptr;}
        std::lock_guard lock(mutex_);if(!accepted)text=text_initial_;text_result_=TextInput{std::move(text),accepted};
    }
    OnlineHandler online_handler_; // guarded by mutex_
    HWND online_box_=nullptr,online_status_=nullptr,online_edit_=nullptr;HFONT online_font_=nullptr; // presentation thread
    std::wstring online_call(OnlineAction action,const std::wstring& text={}){
        OnlineHandler handler;{std::lock_guard lock(mutex_);handler=online_handler_;}
        return handler?handler(action,text):std::wstring(tr(L"El modo online no está disponible en esta ejecución.",L"Online play is not available in this session."));
    }
    void open_online(HWND parent){
        if(online_box_){ShowWindow(online_box_,SW_SHOW);SetForegroundWindow(online_box_);return;}
        static bool registered=false;const auto instance=GetModuleHandleW(nullptr);
        if(!registered){WNDCLASSW wc{};wc.lpfnWndProc=online_procedure;wc.hInstance=instance;wc.lpszClassName=L"KonOnline";wc.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));registered=RegisterClassW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;}
        using GetDpi=UINT(WINAPI*)(HWND);unsigned dpi=96;
        if(const auto get=reinterpret_cast<GetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetDpiForWindow")))dpi=std::max(96u,get(parent));
        const auto px=[dpi](int v){return MulDiv(v,int(dpi),96);};
        const int width=px(560),height=px(430);RECT game{};GetWindowRect(parent,&game);
        online_box_=CreateWindowExW(WS_EX_TOPMOST|WS_EX_DLGMODALFRAME,L"KonOnline",tr(L"Jugar online (F8) - v" KON_VERSION_WIDE,L"Online play (F8) - v" KON_VERSION_WIDE),WS_POPUP|WS_CAPTION|WS_SYSMENU,
            (game.left+game.right-width)/2,(game.top+game.bottom-height)/2,width,height,parent,nullptr,instance,this);
        if(!online_box_)return;
        RECT client{};GetClientRect(online_box_,&client);
        online_font_=CreateFontW(-px(15),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        const auto make=[&](const wchar_t* type,const wchar_t* text,DWORD style,int x,int y,int w,int h,int id){
            const auto control=CreateWindowExW(std::wcscmp(type,L"EDIT")==0?WS_EX_CLIENTEDGE:0,type,text,WS_CHILD|WS_VISIBLE|style,x,y,w,h,online_box_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
            SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(online_font_),TRUE);return control;};
        const int m=px(12),inner=client.right-2*m;
        make(L"STATIC",tr(L"Crea una sala y pasa el código a tu amigo; tu amigo lo escribe abajo y pulsa Unirse. Después entrad los dos en つうしん! (Local) dentro del juego: uno crea la banda y el otro se une.",L"Create a room and send the code to your friend, who types it below and presses Join. Then both of you open つうしん! (Local) in the game: one creates the band and the other joins."),SS_LEFT,m,px(8),inner,px(60),0);
        make(L"BUTTON",tr(L"Crear sala",L"Create room"),BS_PUSHBUTTON|WS_TABSTOP,m,px(74),px(150),px(30),301);
        make(L"BUTTON",tr(L"Copiar código",L"Copy code"),BS_PUSHBUTTON|WS_TABSTOP,m+px(160),px(74),px(150),px(30),304);
        make(L"BUTTON",tr(L"Salir de la sala",L"Leave room"),BS_PUSHBUTTON|WS_TABSTOP,m+px(320),px(74),inner-px(320),px(30),305);
        make(L"STATIC",tr(L"Código de la sala de tu amigo:",L"Your friend's room code:"),SS_LEFT,m,px(116),inner,px(22),0);
        online_edit_=make(L"EDIT",L"",ES_AUTOHSCROLL|ES_UPPERCASE|WS_TABSTOP,m,px(140),inner-px(130),px(28),302);
        make(L"BUTTON",tr(L"Unirse",L"Join"),BS_DEFPUSHBUTTON|WS_TABSTOP,client.right-m-px(120),px(139),px(120),px(30),303);
        online_status_=make(L"STATIC",L"",SS_LEFT|SS_NOPREFIX,m,px(182),inner,client.bottom-px(190),306);
        refresh_online();SetTimer(online_box_,1,1000,nullptr);
        ShowWindow(online_box_,SW_SHOW);SetForegroundWindow(online_box_);SetFocus(online_edit_);
    }
    void refresh_online(){if(online_status_)SetWindowTextW(online_status_,online_call(OnlineAction::Status).c_str());}
    void close_online(){
        if(!online_box_)return;const auto box=online_box_;online_box_=online_status_=online_edit_=nullptr;
        KillTimer(box,1);if(const auto parent=GetParent(box)){SetForegroundWindow(parent);SetFocus(parent);}
        DestroyWindow(box);if(online_font_){DeleteObject(online_font_);online_font_=nullptr;}
    }
    static void copy_to_clipboard(HWND owner,const std::wstring& text){
        if(text.empty() || !OpenClipboard(owner))return;EmptyClipboard();
        if(const auto memory=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t))){
            if(void* locked=GlobalLock(memory)){
                std::memcpy(locked,text.c_str(),(text.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);
                if(!SetClipboardData(CF_UNICODETEXT,memory))GlobalFree(memory);
            }else GlobalFree(memory);
        }
        CloseClipboard();
    }
    static LRESULT CALLBACK online_procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l){
        auto* self=reinterpret_cast<NativeWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<NativeWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(self && message==WM_TIMER){self->refresh_online();return 0;}
        if(self && message==WM_COMMAND){
            const auto id=LOWORD(w);
            if(id==301)self->online_call(OnlineAction::Host);
            else if(id==303 || id==IDOK){std::wstring code(std::size_t(GetWindowTextLengthW(self->online_edit_))+1u,L'\0');code.resize(std::size_t(GetWindowTextW(self->online_edit_,code.data(),int(code.size()))));
                self->online_call(OnlineAction::Join,code);}
            else if(id==304)copy_to_clipboard(hwnd,self->online_call(OnlineAction::Code));
            else if(id==305)self->online_call(OnlineAction::Leave);
            else if(id==IDCANCEL){self->close_online();return 0;}
            else return DefWindowProcW(hwnd,message,w,l);
            self->refresh_online();return 0;
        }
        if(self && message==WM_CLOSE){self->close_online();return 0;}
        return DefWindowProcW(hwnd,message,w,l);
    }
    // Enter and Esc in the single-line box accept or cancel.
    static LRESULT CALLBACK edit_procedure(HWND edit,UINT message,WPARAM w,LPARAM l){
        const auto previous=reinterpret_cast<WNDPROC>(GetPropW(edit,L"KonPrevious"));
        if((message==WM_KEYDOWN || message==WM_CHAR) && (w==VK_RETURN || w==VK_ESCAPE)){
            // A key still held from the game (Enter is START) repeats; only a new press counts.
            if(message==WM_KEYDOWN && !(l&(1ll<<30)))PostMessageW(GetParent(edit),WM_COMMAND,w==VK_RETURN?IDOK:IDCANCEL,0);return 0;}
        if(message==WM_NCDESTROY)RemovePropW(edit,L"KonPrevious");
        return CallWindowProcW(previous,edit,message,w,l);
    }
    static LRESULT CALLBACK text_procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l){
        auto* self=reinterpret_cast<NativeWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<NativeWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(self && message==WM_COMMAND && (LOWORD(w)==IDOK || LOWORD(w)==IDCANCEL)){self->finish_text_input(LOWORD(w)==IDOK);return 0;}
        if(self && message==WM_CLOSE){self->finish_text_input(false);return 0;}
        if(self && message==WM_ACTIVATE && LOWORD(w)!=WA_INACTIVE && self->text_edit_){SetFocus(self->text_edit_);return 0;}
        return DefWindowProcW(hwnd,message,w,l);
    }
    std::vector<std::uint32_t> incoming_;unsigned incoming_width_=480,incoming_height_=272; // guarded by mutex_
    std::uint64_t incoming_input_us_=0;Latency latency_;Compose incoming_compose_; // guarded by mutex_
    // Owned by the presentation thread only.
    std::vector<std::uint32_t> pixels_;unsigned width_=480,height_=272;
    std::uint64_t fps_frames_=0;std::chrono::steady_clock::time_point fps_started_=std::chrono::steady_clock::now();
    std::wstring fps_text_=L"-- FPS";double fps_shown_=-1.0;WindowsStats stats_;
    static bool show_stats(){return show_fps().load(std::memory_order_relaxed) || stats_mask().load(std::memory_order_relaxed);}
    WindowsGameMenu menu_;std::uint32_t menu_pad_=0;std::uint64_t menu_repeat_=0; // presentation thread
    void refresh_stats_text(){fps_text_=stats_.text(stats_mask().load(),show_fps().load(),fps_shown_);}
    void open_menu(HWND hwnd){
        if(menu_.visible() || (hidden() && !std::getenv("KON_TEST_MENU")) || text_box_)return;
        auto& h=menu_.hooks;
        h.save=save_setting();h.show_fps=&show_fps();h.position=&fps_position();h.size=&fps_size();h.style=&fps_style();
        h.fullscreen=[this]{return fullscreen_.load();};h.set_fullscreen=[this,hwnd](bool on){apply_fullscreen(hwnd,on);};
        h.online=[this,hwnd]{open_online(hwnd);};
        h.report=[this,hwnd]{show_bug_report(hwnd,root_folder(),presenter_name());};
        // The game reads video_auto from settings.ini when the menu closes.
        h.auto_video=nullptr;h.set_auto_video=nullptr;
        if(GameMenu::instance().auto_available){h.auto_video=[]{return GameMenu::instance().auto_video.load();};
        h.set_auto_video=[](bool on){GameMenu::instance().auto_video=on;if(!save_setting())return;save_setting()("video_auto",on?"1":"0");
            if(on){save_setting()("auto_fps","0");save_setting()("auto_scale","0");}};}
        h.exit=[hwnd]{PostMessageW(hwnd,WM_CLOSE,0,0);};
        h.changed=[this,hwnd]{refresh_stats_text();InvalidateRect(hwnd,nullptr,FALSE);};
        menu_pad_=GamepadHub::instance().read().buttons|~0u;menu_repeat_=0;keyboard_.lose_focus();
        menu_.open();sync_direct_present();SetTimer(hwnd,2,16,nullptr);
    }
    // Controllers are polled while the menu is open: the game may be stopped.
    void menu_tick(HWND hwnd){
        const auto now=GetTickCount64();menu_.tick(now);
        if(!menu_.visible()){KillTimer(hwnd,2);sync_direct_present();return;}
        if(!focused())return;
        const auto pad=GamepadHub::instance().read();
        std::uint32_t buttons=pad.buttons;
        using namespace psp_button;
        if(pad.y<64)buttons|=up;if(pad.y>192)buttons|=down;if(pad.x<64)buttons|=left;if(pad.x>192)buttons|=right;
        const auto pressed=buttons&~menu_pad_,directions=std::uint32_t(up|down|left|right);
        const bool repeat=(buttons&directions) && (buttons&directions)==(menu_pad_&directions) && menu_repeat_ && now>=menu_repeat_;
        if(pressed&directions)menu_repeat_=now+400;else if(repeat)menu_repeat_=now+110;else if(!(buttons&directions))menu_repeat_=0;
        menu_pad_=buttons;
        const auto act=pressed|(repeat?buttons&directions:0u);
        if(act&up)menu_.key(WindowsGameMenu::Up,now);if(act&down)menu_.key(WindowsGameMenu::Down,now);
        if(act&left)menu_.key(WindowsGameMenu::Left,now);if(act&right)menu_.key(WindowsGameMenu::Right,now);
        if(pressed&circle)menu_.key(WindowsGameMenu::Accept,now);else if(pressed&cross)menu_.key(WindowsGameMenu::Back,now);
    }
    // The picture keeps its shape inside the window, as the presenters draw it.
    POINT image_point(HWND hwnd,LPARAM l)const{
        RECT client{};GetClientRect(hwnd,&client);const int x=int(short(LOWORD(l))),y=int(short(HIWORD(l)));
        const bool gdi=menu_target_.cx==client.right && menu_target_.cy==client.bottom;
        if(gdi || !menu_target_.cx || !menu_target_.cy)return {x,y};
        const double scale=std::min(double(client.right)/menu_target_.cx,double(client.bottom)/menu_target_.cy);if(scale<=0)return {-1,-1};
        return {LONG((x-(client.right-menu_target_.cx*scale)/2)/scale),LONG((y-(client.bottom-menu_target_.cy*scale)/2)/scale)};
    }
    SIZE menu_target_{};
    HDC paint_dc_=nullptr;HBITMAP paint_bitmap_=nullptr;HGDIOBJ paint_previous_=nullptr;
    int paint_width_=0,paint_height_=0;
    void sync_direct_present(){
#ifdef KON_HAS_NATIVE_VULKAN
        if(!direct_source_)return;
        const bool want=vulkan_ && vulkan_->supports_direct() && vulkan_->supports_overlay();
        direct_source_->set_direct_present(want);
        if(!want)direct_image_={};
#endif
    }
#ifdef KON_HAS_NATIVE_VULKAN
    std::unique_ptr<NativeVulkanPresenter> vulkan_;
    NativeGpuRaster* direct_source_=nullptr;
    NativePresentImage direct_image_{};
    HDC fps_ov_dc_=nullptr;HBITMAP fps_ov_bmp_=nullptr;HGDIOBJ fps_ov_prev_=nullptr;
    std::uint32_t* fps_ov_bits_=nullptr;int fps_ov_w_=0,fps_ov_h_=0;
    std::vector<std::uint32_t> fps_ov_bgra_;
    std::uint64_t fps_ov_version_=0;
    std::wstring fps_ov_key_text_;int fps_ov_key_pos_=-1,fps_ov_key_size_=-1,fps_ov_key_style_=-1;
    int fps_ov_key_cw_=0,fps_ov_key_ch_=0,fps_ov_dst_x_=0,fps_ov_dst_y_=0;
    bool fps_ov_key_show_=false;
    void disable_direct_present(){
        direct_image_={};
        if(direct_source_){direct_source_->set_direct_present(false);direct_source_=nullptr;}
    }
    void release_fps_overlay(){
        if(fps_ov_dc_ && fps_ov_prev_)SelectObject(fps_ov_dc_,fps_ov_prev_);
        if(fps_ov_bmp_)DeleteObject(fps_ov_bmp_);
        if(fps_ov_dc_)DeleteDC(fps_ov_dc_);
        fps_ov_dc_=nullptr;fps_ov_bmp_=nullptr;fps_ov_prev_=nullptr;fps_ov_bits_=nullptr;
        fps_ov_w_=fps_ov_h_=0;fps_ov_bgra_.clear();
    }
    static void blend_over(std::uint32_t& dst,unsigned sr,unsigned sg,unsigned sb,unsigned sa){
        if(!sa)return;
        const unsigned da=dst>>24,dr=(dst>>16)&255u,dg=(dst>>8)&255u,db=dst&255u;
        const unsigned out_a=sa+(da*(255u-sa)+127u)/255u;
        if(!out_a){dst=0;return;}
        const unsigned wr=sa*255u,wd=da*(255u-sa),den=out_a*255u;
        const unsigned orr=(sr*wr+dr*wd+den/2u)/den;
        const unsigned og=(sg*wr+dg*wd+den/2u)/den;
        const unsigned ob=(sb*wr+db*wd+den/2u)/den;
        dst=ob|(og<<8u)|(orr<<16u)|(out_a<<24u);
    }
    const OverlaySlice* prepare_fps_overlay(int cw,int ch,OverlaySlice& out){
        const bool menu=menu_.visible();
        const bool show=menu || show_stats();
        if(!show){fps_ov_key_show_=false;return nullptr;}
        const int pos=fps_position().load(std::memory_order_relaxed);
        const int sz=fps_size().load(std::memory_order_relaxed);
        const int sty=fps_style().load(std::memory_order_relaxed);
        const bool dirty=menu || !fps_ov_key_show_ || fps_ov_key_text_!=fps_text_ ||
            fps_ov_key_pos_!=pos || fps_ov_key_size_!=sz || fps_ov_key_style_!=sty ||
            fps_ov_key_cw_!=cw || fps_ov_key_ch_!=ch;
        if(dirty){
            if(!fps_ov_dc_)fps_ov_dc_=CreateCompatibleDC(nullptr);
            const auto rects=overlay_layout(fps_ov_dc_,cw,ch);
            const auto& bounds=menu?rects.help:rects.fps;
            const int w=std::max<int>(1,int(bounds.right-bounds.left));
            const int h=std::max<int>(1,int(bounds.bottom-bounds.top));
            if(w!=fps_ov_w_ || h!=fps_ov_h_){
                if(fps_ov_dc_ && fps_ov_prev_)SelectObject(fps_ov_dc_,fps_ov_prev_);
                if(fps_ov_bmp_)DeleteObject(fps_ov_bmp_);
                BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
                info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-h;
                info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
                void* bits=nullptr;fps_ov_bmp_=CreateDIBSection(fps_ov_dc_,&info,DIB_RGB_COLORS,&bits,nullptr,0);
                if(!fps_ov_bmp_ || !bits){release_fps_overlay();return nullptr;}
                fps_ov_prev_=SelectObject(fps_ov_dc_,fps_ov_bmp_);
                fps_ov_bits_=static_cast<std::uint32_t*>(bits);fps_ov_w_=w;fps_ov_h_=h;
            }
            if(menu){
                // While paused there may be no new frame to compose. Draw the
                // opaque menu panel over the retained GPU image, in client coordinates.
                fps_ov_key_show_=false;
                menu_target_={cw,ch};
                POINT old_origin{};
                SetViewportOrgEx(fps_ov_dc_,-bounds.left,-bounds.top,&old_origin);
                menu_.draw(fps_ov_dc_,cw,ch);
                SetViewportOrgEx(fps_ov_dc_,old_origin.x,old_origin.y,nullptr);
                GdiFlush();
                for(std::size_t i=0;i<std::size_t(w)*h;++i)fps_ov_bits_[i]|=0xff000000u;
                out={fps_ov_bits_,unsigned(w),unsigned(h),unsigned(w),
                     int(bounds.left),int(bounds.top),unsigned(w),unsigned(h),0,false};
                return &out;
            }
            fps_ov_bgra_.assign(std::size_t(w)*h,0u);
            const bool pill=static_cast<FpsStyle>(sty)==FpsStyle::Pill;
            const double scale=overlay_scale(cw,ch);
            const int fps_px=fps_font_px(scale);
            const int pad_x=pill?std::max(8,fps_px/2):std::max(4,fps_px/4);
            const int pad_y=pill?std::max(4,fps_px/4):std::max(3,fps_px/6);
            RECT local{pad_x,pad_y,w-pad_x,h-pad_y};
            const UINT align=((pos&1)?DT_RIGHT:DT_LEFT)|DT_TOP|DT_NOPREFIX;
            const auto face=fps_font(fps_px);
            const auto prev_f=face?SelectObject(fps_ov_dc_,face):nullptr;
            SetBkMode(fps_ov_dc_,TRANSPARENT);
            SetTextColor(fps_ov_dc_,RGB(255,255,255));
            if(pill){
                const float rad=std::min(float(h)*0.45f,std::max(4.0f,float(h)*0.32f));
                const float cx0=rad,cx1=float(w)-rad,cy0=rad,cy1=float(h)-rad;
                for(int y=0;y<h;++y){
                    const float fy=float(y)+0.5f,dy=fy<cy0?cy0-fy:(fy>cy1?fy-cy1:0.0f);
                    for(int x=0;x<w;++x){
                        const float fx=float(x)+0.5f,dx=fx<cx0?cx0-fx:(fx>cx1?fx-cx1:0.0f);
                        const float dist=std::sqrt(dx*dx+dy*dy)-rad;
                        if(dist>=0.75f)continue;
                        const float cov=std::clamp(0.75f-dist,0.0f,1.0f);
                        const bool rim=dist>-1.2f;
                        const unsigned a=unsigned(cov*(rim?64.0f:158.0f)+0.5f);
                        fps_ov_bgra_[std::size_t(y)*w+x]=(rim?240u:32u)|((rim?210u:14u)<<8u)|((rim?220u:18u)<<16u)|(a<<24u);
                    }
                }
            }else{
                std::memset(fps_ov_bits_,0,std::size_t(w)*h*4u);
                for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(dx||dy){
                    RECT sh=local;OffsetRect(&sh,dx,dy);
                    DrawTextW(fps_ov_dc_,fps_text_.c_str(),-1,&sh,align);
                }
                GdiFlush();
                for(int i=0;i<w*h;++i){
                    const unsigned cov=fps_ov_bits_[i]&255u;
                    if(cov)blend_over(fps_ov_bgra_[i],18u,16u,28u,cov);
                }
            }
            std::memset(fps_ov_bits_,0,std::size_t(w)*h*4u);
            DrawTextW(fps_ov_dc_,fps_text_.c_str(),-1,&local,align);
            GdiFlush();
            for(int i=0;i<w*h;++i){
                const unsigned cov=fps_ov_bits_[i]&255u;
                if(cov)blend_over(fps_ov_bgra_[i],255u,255u,255u,cov);
            }
            if(prev_f)SelectObject(fps_ov_dc_,prev_f);
            fps_ov_dst_x_=int(rects.fps.left);fps_ov_dst_y_=int(rects.fps.top);
            fps_ov_key_show_=true;fps_ov_key_text_=fps_text_;
            fps_ov_key_pos_=pos;fps_ov_key_size_=sz;fps_ov_key_style_=sty;
            fps_ov_key_cw_=cw;fps_ov_key_ch_=ch;
            ++fps_ov_version_;
        }
        out={fps_ov_bgra_.data(),unsigned(fps_ov_w_),unsigned(fps_ov_h_),unsigned(fps_ov_w_),
             fps_ov_dst_x_,fps_ov_dst_y_,unsigned(fps_ov_w_),unsigned(fps_ov_h_),
             fps_ov_version_,false};
        return &out;
    }
    // Composition surface for Vulkan: frame plus GDI overlay text. Original-size
    // frames are doubled (nearest) so the text stays sharp; internal-resolution
    // frames are already large and keep their size.
    HDC compose_dc_=nullptr;HBITMAP compose_bitmap_=nullptr;HGDIOBJ compose_previous_=nullptr;std::uint32_t* compose_bits_=nullptr;int compose_width_=0,compose_height_=0;
    void release_compose(){if(compose_dc_ && compose_previous_)SelectObject(compose_dc_,compose_previous_);if(compose_bitmap_)DeleteObject(compose_bitmap_);if(compose_dc_)DeleteDC(compose_dc_);compose_dc_=nullptr;compose_bitmap_=nullptr;compose_previous_=nullptr;compose_bits_=nullptr;compose_width_=compose_height_=0;}
    bool present_vulkan(){
        if(!vulkan_ || pixels_.empty())return false;
        const int factor=width_<960?2:1,width=int(width_)*factor,height=int(height_)*factor;
        if(width!=compose_width_ || height!=compose_height_){
            release_compose();BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
            compose_dc_=CreateCompatibleDC(nullptr);void* bits=nullptr;compose_bitmap_=CreateDIBSection(compose_dc_,&info,DIB_RGB_COLORS,&bits,nullptr,0);
            if(!compose_dc_ || !compose_bitmap_ || !bits){release_compose();return false;}
            compose_previous_=SelectObject(compose_dc_,compose_bitmap_);compose_bits_=static_cast<std::uint32_t*>(bits);compose_width_=width;compose_height_=height;
        }
        if(factor==1)std::memcpy(compose_bits_,pixels_.data(),std::size_t(width)*height*4u);
        else enlarge_scanout_2x(pixels_.data(),width_,height_,compose_bits_);
        draw_overlay(compose_dc_,width,height,compose_bits_);GdiFlush();
        try{vulkan_->present(compose_bits_,unsigned(width),unsigned(height),true);return true;}
        catch(const std::exception& error){disable_direct_present();vulkan_.reset();std::lock_guard lock(mutex_);presenter_name_=std::string("gdi (vulkan failed: ")+error.what()+")";kon::session_log().write(std::string("warning presenter vulkan_failed reason=")+error.what());return false;}
    }
#endif
    // Overlay boxes copied onto an image. The layout scales with the target:
    // the original fixed 372x248 bitmap left 5 px text at 1088p.
    HDC overlay_dc_=nullptr;HBITMAP overlay_bitmap_=nullptr;HGDIOBJ overlay_previous_=nullptr;std::uint32_t* overlay_bits_=nullptr;
    int overlay_width_=0,overlay_height_=0;
    HFONT fps_font_=nullptr;int fps_font_height_=0;
    bool direct_frame_=false; // the last frame went straight to the Vulkan upload memory
    struct OverlayRects{RECT fps{};RECT help{};};
    static double overlay_scale(int width,int height){return std::max(1.0,std::min(width/480.0,height/272.0));}
    static int fps_font_px(double scale){
        switch(static_cast<FpsSize>(fps_size().load(std::memory_order_relaxed))){
        case FpsSize::Medium: return std::clamp(int(7.0*scale),15,34);
        case FpsSize::Large:  return std::clamp(int(9.5*scale),19,44);
        default:              return std::clamp(int(5.0*scale),12,24);
        }
    }
    HFONT fps_font(int height){
        if(fps_font_ && fps_font_height_==height)return fps_font_;
        if(fps_font_){DeleteObject(fps_font_);fps_font_=nullptr;}
        fps_font_=CreateFontW(-height,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        fps_font_height_=height;return fps_font_;
    }
    static void blend_pill(std::uint32_t* bits,int stride,int width,int height,const RECT& r){
        if(!bits || r.right<=r.left || r.bottom<=r.top)return;
        const int x0=std::max<int>(0,int(r.left)),y0=std::max<int>(0,int(r.top));
        const int x1=std::min<int>(width,int(r.right)),y1=std::min<int>(height,int(r.bottom));
        const int bw=int(r.right-r.left),bh=int(r.bottom-r.top);
        const float rad=std::min(float(bh)*0.45f,std::max(4.0f,float(bh)*0.32f));
        const float cx0=float(r.left)+rad,cx1=float(r.right)-rad;
        const float cy0=float(r.top)+rad,cy1=float(r.bottom)-rad;
        if(bw<=0 || bh<=0)return;
        for(int y=y0;y<y1;++y){
            const float fy=float(y)+0.5f;
            const float dy=fy<cy0?cy0-fy:(fy>cy1?fy-cy1:0.0f);
            auto* row=bits+std::size_t(y)*stride;
            for(int x=x0;x<x1;++x){
                const float fx=float(x)+0.5f;
                const float dx=fx<cx0?cx0-fx:(fx>cx1?fx-cx1:0.0f);
                const float dist=std::sqrt(dx*dx+dy*dy)-rad;
                if(dist>=0.75f)continue;
                const float cov=std::clamp(0.75f-dist,0.0f,1.0f);
                const bool rim=dist>-1.2f;
                const unsigned sr=rim?220u:18u,sg=rim?210u:14u,sb=rim?240u:32u;
                const unsigned alpha=static_cast<unsigned>(cov*(rim?64.0f:158.0f)+0.5f);
                const unsigned inv=255u-alpha;
                const auto d=row[x];
                const unsigned db=d&255u,dg=(d>>8)&255u,dr=(d>>16)&255u;
                const unsigned ob=(sb*alpha+db*inv+127u)/255u;
                const unsigned og=(sg*alpha+dg*inv+127u)/255u;
                const unsigned orr=(sr*alpha+dr*inv+127u)/255u;
                row[x]=ob|(og<<8u)|(orr<<16u)|0xFF000000u;
            }
        }
    }
    OverlayRects overlay_layout(HDC dc,int width,int height){
        const double scale=overlay_scale(width,height);
        const int fps_px=fps_font_px(scale);
        const bool pill=static_cast<FpsStyle>(fps_style().load(std::memory_order_relaxed))==FpsStyle::Pill;
        const int pad_x=pill?std::max(8,fps_px/2):std::max(4,fps_px/4);
        const int pad_y=pill?std::max(4,fps_px/4):std::max(3,fps_px/6);
        RECT fps_calc{0,0,0,0};
        const auto fhandle=fps_font(fps_px);
        const auto prev_f=fhandle?SelectObject(dc,fhandle):nullptr;
        DrawTextW(dc,fps_text_.c_str(),-1,&fps_calc,DT_CALCRECT|DT_NOPREFIX);
        if(prev_f)SelectObject(dc,prev_f);
        const int fps_w=std::min(width-8,std::max<int>(int(fps_calc.right)+2*pad_x+2,fps_px*4));
        const int fps_h=std::min(height-8,std::max<int>(int(fps_calc.bottom)+2*pad_y+2,fps_px+2*pad_y));
        // Keep >=16 px inset at 4x (1088p) so 1080p monitors (4 px crop top/bottom) never clip it.
        const int inset=std::max(8,int(4.0*scale));
        const auto pos=static_cast<FpsPosition>(fps_position().load(std::memory_order_relaxed));
        int fx=inset,fy=inset;
        if(pos==FpsPosition::TopRight || pos==FpsPosition::BottomRight)fx=std::max(4,width-inset-fps_w);
        if(pos==FpsPosition::BottomLeft || pos==FpsPosition::BottomRight)fy=std::max(4,height-inset-fps_h);
        OverlayRects rects;
        rects.fps={fx,fy,std::min(width,fx+fps_w),std::min(height,fy+fps_h)};
        if(menu_.visible())rects.help=menu_.layout(width,height);
        return rects;
    }
    OverlayRects draw_overlay(HDC dc,int width,int height,std::uint32_t* bits=nullptr){
        SetBkMode(dc,TRANSPARENT);
        const double scale=overlay_scale(width,height);
        const auto rects=overlay_layout(dc,width,height);
        if(show_stats()){
            const int fps_px=fps_font_px(scale);
            const bool pill=static_cast<FpsStyle>(fps_style().load(std::memory_order_relaxed))==FpsStyle::Pill;
            if(pill){
                if(bits){GdiFlush();blend_pill(bits,width,width,height,rects.fps);}
                else{
                    HBRUSH bg=CreateSolidBrush(RGB(22,18,36));
                    HPEN rim=CreatePen(PS_SOLID,1,RGB(95,88,120));
                    const auto ob=SelectObject(dc,bg),op=SelectObject(dc,rim);
                    const int rad=std::max(6,int((rects.fps.bottom-rects.fps.top)*2/3));
                    RoundRect(dc,rects.fps.left,rects.fps.top,rects.fps.right,rects.fps.bottom,rad,rad);
                    SelectObject(dc,op);SelectObject(dc,ob);DeleteObject(rim);DeleteObject(bg);
                }
            }
            const auto face=fps_font(fps_px);
            const auto previous=face?SelectObject(dc,face):nullptr;
            RECT text=rects.fps;
            {const int pad_x=pill?std::max(8,fps_px/2):std::max(4,fps_px/4),pad_y=pill?std::max(4,fps_px/4):std::max(3,fps_px/6);InflateRect(&text,-pad_x,-pad_y);}
            const bool right=(fps_position().load(std::memory_order_relaxed)&1)!=0;const UINT align=(right?DT_RIGHT:DT_LEFT)|DT_TOP|DT_NOPREFIX;
            if(!pill){
                SetTextColor(dc,RGB(18,16,28));
                for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x)if(x||y){
                    RECT shadow=text;OffsetRect(&shadow,x,y);
                    DrawTextW(dc,fps_text_.c_str(),-1,&shadow,align);
                }
            }
            SetTextColor(dc,RGB(255,255,255));
            DrawTextW(dc,fps_text_.c_str(),-1,&text,align);
            if(previous)SelectObject(dc,previous);
        }
        if(menu_.visible()){menu_target_={width,height};menu_.draw(dc,width,height);}
        return rects;
    }
    void release_overlay(){
        if(overlay_dc_ && overlay_previous_)SelectObject(overlay_dc_,overlay_previous_);
        if(overlay_bitmap_)DeleteObject(overlay_bitmap_);
        if(overlay_dc_)DeleteDC(overlay_dc_);
        overlay_dc_=nullptr;overlay_bitmap_=nullptr;overlay_previous_=nullptr;overlay_bits_=nullptr;overlay_width_=overlay_height_=0;
        if(fps_font_){DeleteObject(fps_font_);fps_font_=nullptr;fps_font_height_=0;}
    }
    struct CleanBackup {
        std::vector<std::uint32_t> pixels;
        RECT rect{};
        void restore(std::uint32_t* image,unsigned width){
            if(pixels.empty())return;
            const auto n=rect.right-rect.left;
            for(long y=rect.top;y<rect.bottom;++y)
                std::copy_n(pixels.data()+(y-rect.top)*n,n,image+std::size_t(y)*width+rect.left);
            pixels.clear();
        }
        void save_and_seed(const std::uint32_t* image,std::uint32_t* dst,unsigned width,unsigned height,const RECT& wanted){
            RECT screen{0,0,LONG(width),LONG(height)};
            if(!IntersectRect(&rect,&wanted,&screen)){pixels.clear();return;}
            const auto n=rect.right-rect.left;
            pixels.resize(std::size_t(n)*(rect.bottom-rect.top));
            for(long y=rect.top;y<rect.bottom;++y){
                const auto offset=std::size_t(y)*width+rect.left;
                std::copy_n(image+offset,n,pixels.data()+(y-rect.top)*n);
                std::copy_n(image+offset,n,dst+offset);
            }
        }
    };
    CleanBackup clean_fps_,clean_help_;
    void overlay_into(std::uint32_t* image,unsigned width,unsigned height,bool fresh){
        if(fresh || int(width)!=overlay_width_ || int(height)!=overlay_height_){clean_fps_.pixels.clear();clean_help_.pixels.clear();}
        clean_help_.restore(image,width);
        clean_fps_.restore(image,width);
        if(!show_stats() && !menu_.visible())return;
        if(int(width)!=overlay_width_ || int(height)!=overlay_height_){
            release_overlay();
            BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=int(width);info.bmiHeader.biHeight=-int(height);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
            overlay_dc_=CreateCompatibleDC(nullptr);void* bits=nullptr;overlay_bitmap_=CreateDIBSection(overlay_dc_,&info,DIB_RGB_COLORS,&bits,nullptr,0);
            if(!overlay_dc_ || !overlay_bitmap_ || !bits){release_overlay();return;}
            overlay_previous_=SelectObject(overlay_dc_,overlay_bitmap_);overlay_bits_=static_cast<std::uint32_t*>(bits);
            overlay_width_=int(width);overlay_height_=int(height);
        }
        if(!overlay_bits_)return;
        // Seed the transparent text/pill with the current scene. Keep separate
        // clean copies for the statistics and the menu so opposite corners never copy full frames.
        const auto layout=overlay_layout(overlay_dc_,int(width),int(height));
        if(show_stats())clean_fps_.save_and_seed(image,overlay_bits_,width,height,layout.fps);
        if(menu_.visible())clean_help_.save_and_seed(image,overlay_bits_,width,height,layout.help);
        const auto rects=draw_overlay(overlay_dc_,int(width),int(height),overlay_bits_);GdiFlush();
        const auto copy=[&](const RECT& r){
            const int left=std::max<long>(0,r.left),top=std::max<long>(0,r.top);
            const int right=std::min<long>(long(width),r.right),bottom=std::min<long>(long(height),r.bottom);
            for(int y=top;y<bottom;++y)if(right>left)std::memcpy(image+std::size_t(y)*width+left,overlay_bits_+std::size_t(y)*width+left,std::size_t(right-left)*4u);
        };
        if(show_stats())copy(rects.fps);
        if(menu_.visible())copy(rects.help);
    }
    void run(){
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW wc{};wc.lpfnWndProc=procedure;wc.hInstance=instance;wc.lpszClassName=L"KonNativePortWindow";wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1)); // src/app.rc
        wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        HWND created=nullptr;
        // Real pixels: without DPI awareness Windows stretches the whole window
        // (125% scaling blurs every frame). The window keeps its usual size.
        using SetContext=BOOL(WINAPI*)(HANDLE);using GetDpi=UINT(WINAPI*)();
        const auto user32=GetModuleHandleW(L"user32.dll");unsigned dpi=96;
        if(const auto set=reinterpret_cast<SetContext>(GetProcAddress(user32,"SetProcessDpiAwarenessContext"));set && set(reinterpret_cast<HANDLE>(-4))) // per monitor v2
            if(const auto get=reinterpret_cast<GetDpi>(GetProcAddress(user32,"GetDpiForSystem")))dpi=std::max(96u,get());
        if(RegisterClassW(&wc) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS){
            RECT rect{0,0,LONG(960*dpi/96),LONG(544*dpi/96)};AdjustWindowRect(&rect,WS_OVERLAPPEDWINDOW,FALSE);
            const bool off=hidden();
            created=CreateWindowExW(off?WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE:0,wc.lpszClassName,L"K-On! Houkago Live!! Recompiled " KON_VERSION_WIDE,WS_OVERLAPPEDWINDOW,
                off?-32000:CW_USEDEFAULT,off?-32000:CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,this);
        }
        if(created){ShowWindow(created,hidden()?SW_SHOWNOACTIVATE:SW_SHOW);UpdateWindow(created);SetTimer(created,1,1000,nullptr);GamepadHub::instance().register_window(created);}
#ifdef KON_HAS_NATIVE_VULKAN
        if(created && !gdi_only()){
            static const bool separate=[]{
                const char* v=std::getenv("KON_SEPARATE_PRESENT_DEVICE");
                return v && *v && std::strcmp(v,"0")!=0;
            }();
            const auto share=separate?NativeVulkanShare{}:gpu_share();
            if(share){
                try{
                    vulkan_=std::make_unique<NativeVulkanPresenter>(created,share);
                    if(vulkan_->supports_direct() && vulkan_->supports_overlay() && share.raster){
                        direct_source_=share.raster;
                        direct_source_->set_direct_present(true);
                    }
                    std::lock_guard lock(mutex_);
                    presenter_name_="vulkan:"+vulkan_->adapter()+":"+vulkan_->present_mode();
                    kon::session_log().write("presenter_direct="+std::to_string(vulkan_->supports_direct()?1:0)+" overlay="+std::to_string(vulkan_->supports_overlay()?1:0));
                }catch(const std::exception& error){
                    vulkan_.reset();disable_direct_present();
                    kon::session_log().write(std::string("warning presenter shared_vulkan_unavailable reason=")+error.what());
                }
            }
            if(!vulkan_){
                try{vulkan_=std::make_unique<NativeVulkanPresenter>(created,preferred_adapter());std::lock_guard lock(mutex_);presenter_name_="vulkan:"+vulkan_->adapter()+":"+vulkan_->present_mode();}
                catch(const std::exception& error){vulkan_.reset();std::lock_guard lock(mutex_);presenter_name_=std::string("gdi (vulkan unavailable: ")+error.what()+")";kon::session_log().write(std::string("warning presenter vulkan_unavailable reason=")+error.what());}
            }
        }
#endif
        if(created && start_fullscreen())apply_fullscreen(created,true);
        {std::lock_guard lock(mutex_);window_=created;ready_=true;}ready_cv_.notify_all();
        if(!created)return;
        MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        release_paint_buffer();
#ifdef KON_HAS_NATIVE_VULKAN
        disable_direct_present();
        release_compose();
        release_fps_overlay();
        vulkan_.reset(); // destroy on the thread that owns the window
#endif
    }
    void update_fps(HWND hwnd){
        const auto now=std::chrono::steady_clock::now();const auto seconds=std::chrono::duration<double>(now-fps_started_).count();
        const auto frames=frames_submitted_.load(std::memory_order_relaxed);const auto fps=(frames-fps_frames_)/seconds;fps_frames_=frames;fps_started_=now;
        fps_shown_=fps;if(const auto mask=stats_mask().load())stats_.sample(mask,preferred_adapter());
        refresh_stats_text();
        // Rendered resolution: the size of the frames being shown (272p original, 272p x N enlarged).
        wchar_t title[200];std::swprintf(title,200,L"K-On! Houkago Live!! Recompiled " KON_VERSION_WIDE L" | FPS: %.1f | %ux%u (%up)",fps,width_,height_,height_);SetWindowTextW(hwnd,title);
        if(show_stats() && !IsIconic(hwnd)){
            InvalidateRect(hwnd,nullptr,FALSE);
        }
    }
    void release_paint_buffer(){
        if(paint_dc_ && paint_previous_)SelectObject(paint_dc_,paint_previous_);
        if(paint_bitmap_)DeleteObject(paint_bitmap_);if(paint_dc_)DeleteDC(paint_dc_);
        paint_dc_=nullptr;paint_bitmap_=nullptr;paint_previous_=nullptr;paint_width_=paint_height_=0;
    }
    HDC prepare_paint_buffer(HDC target,int width,int height){
        if(width<=0 || height<=0)return target;
        if(width!=paint_width_ || height!=paint_height_){
            release_paint_buffer();paint_dc_=CreateCompatibleDC(target);paint_bitmap_=CreateCompatibleBitmap(target,width,height);
            if(!paint_dc_ || !paint_bitmap_){release_paint_buffer();return target;}
            paint_previous_=SelectObject(paint_dc_,paint_bitmap_);paint_width_=width;paint_height_=height;
        }
        return paint_dc_?paint_dc_:target;
    }
    static LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM w,LPARAM l) {
        NativeWindow* self=reinterpret_cast<NativeWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<NativeWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(self && (message==WM_CLOSE || message==WM_APP+1)){self->closed_=true;self->finish_text_input(false);self->close_online();KillTimer(hwnd,1);self->window_=nullptr;DestroyWindow(hwnd);PostQuitMessage(0);return 0;}
        if(self && message==WM_TIMER){if(w==2)self->menu_tick(hwnd);else self->update_fps(hwnd);return 0;}
        // Controllers other than XInput (PlayStation, Nintendo, generic HID), and their arrival/removal.
        if(message==WM_INPUT){GamepadHub::instance().handle_input(reinterpret_cast<HRAWINPUT>(l));return DefWindowProcW(hwnd,message,w,l);}
        if(message==WM_INPUT_DEVICE_CHANGE){GamepadHub::instance().device_changed(w,reinterpret_cast<HANDLE>(l));return 0;}
        if(message==WM_ACTIVATEAPP){kon::session_log().write(w?"window active":"window inactive");return 0;}
        // Full screen: F11 or Alt+Enter at any time, or the Settings Video row.
        if(self && message==WM_APP+2){self->apply_fullscreen(hwnd,w!=0);return 0;}
        if(self && message==WM_APP+3){self->open_text_input(hwnd);return 0;}
        if(self && message==WM_APP+4){self->open_menu(hwnd);return 0;}
        if(self && self->menu_.visible() && (message==WM_LBUTTONDOWN || message==WM_MOUSEMOVE)){const auto p=self->image_point(hwnd,l);self->menu_.pointer(p.x,p.y,message==WM_LBUTTONDOWN,GetTickCount64());return 0;}
        if(self && message==WM_SYSKEYDOWN && w==VK_RETURN && !(l&(1ll<<30))){self->apply_fullscreen(hwnd,!self->fullscreen_.load());return 0;}
        if(self && message==WM_KEYDOWN && w==VK_F11){if(!(l&(1ll<<30)))self->apply_fullscreen(hwnd,!self->fullscreen_.load());return 0;}
#ifdef KON_HAS_NATIVE_VULKAN
        if(self && message==WM_SIZE && self->vulkan_)self->vulkan_->resized();
#endif
        if(self && message==WM_KEYDOWN){
            if(w==VK_F1 && !(l&(1ll<<30))){if(self->menu_.visible()){self->menu_.resume(GetTickCount64());self->sync_direct_present();}else self->open_menu(hwnd);return 0;}
            if(self->menu_.visible() && w!=VK_F3 && w!=VK_F8){ // the menu has the keyboard
                const auto now=GetTickCount64();const bool held=(l&(1ll<<30))!=0;
                switch(w){
                case VK_UP:self->menu_.key(WindowsGameMenu::Up,now);break;case VK_DOWN:self->menu_.key(WindowsGameMenu::Down,now);break;
                case VK_LEFT:if(!held)self->menu_.key(WindowsGameMenu::Left,now);break;case VK_RIGHT:if(!held)self->menu_.key(WindowsGameMenu::Right,now);break;
                case VK_RETURN:case VK_SPACE:if(!held)self->menu_.key(WindowsGameMenu::Accept,now);break;case VK_ESCAPE:case VK_BACK:if(!held)self->menu_.key(WindowsGameMenu::Back,now);break;
                default:break;}
                return 0;
            }
            if(w==VK_F8 && !(l&(1ll<<30))){self->open_online(hwnd);return 0;}
            if(w==VK_F3 && !(l&(1ll<<30))){const bool on=!show_fps().load();show_fps()=on;if(fps_toggled())fps_toggled()(on);self->refresh_stats_text();InvalidateRect(hwnd,nullptr,FALSE);return 0;}
            self->keyboard_.down(static_cast<unsigned>(w),(l&(1ll<<30))!=0);GamepadHub::instance().note_keyboard();
        }
        if(self && message==WM_KILLFOCUS)self->keyboard_.lose_focus();
        if(self && message==WM_PAINT) {
            std::uint64_t input_us=0;
            Compose compose;
            {std::lock_guard lock(self->mutex_);
             if(self->incoming_compose_){compose=std::move(self->incoming_compose_);self->incoming_compose_={};self->width_=self->incoming_width_;self->height_=self->incoming_height_;input_us=self->incoming_input_us_;self->incoming_input_us_=0;}
             else if(!self->incoming_.empty()){self->pixels_.swap(self->incoming_);self->incoming_.resize(0);self->width_=self->incoming_width_;self->height_=self->incoming_height_;input_us=self->incoming_input_us_;self->incoming_input_us_=0;self->direct_frame_=false;}}
            PAINTSTRUCT paint{};const auto target=BeginPaint(hwnd,&paint);RECT client{};GetClientRect(hwnd,&client);
            if(client.right<=0 || client.bottom<=0 || IsIconic(hwnd)){EndPaint(hwnd,&paint);return 0;}
            // Diagnostic (KON_SKIP_WINDOW_PRESENT): compose on the CPU as usual, but show nothing (GPU cost of presenting).
            static const bool skip_present=std::getenv("KON_SKIP_WINDOW_PRESENT")!=nullptr;
            if(skip_present && compose){self->pixels_.resize(std::size_t(self->width_)*self->height_);compose(self->pixels_.data());EndPaint(hwnd,&paint);return 0;}
#ifdef KON_HAS_NATIVE_VULKAN
            // First: check whether the composed frame carries a direct R5G6B5 VkImage.
            bool shown=false,vulkan_retry=false;
            if(self->vulkan_ && self->vulkan_->supports_overlay() && (compose || self->direct_image_))try{
                ScanoutDirect probe{};
                if(compose){
                    ScanoutTarget ask{nullptr,0,false};ask.direct=&probe;
                    compose(ask);
                }else{
                    probe.image=self->direct_image_;
                }
                if(probe.image){
                    OverlaySlice ov{};
                    const OverlaySlice* ov_ptr=self->prepare_fps_overlay(int(client.right),int(client.bottom),ov);
                    shown=self->vulkan_->present_image(probe.image,true,ov_ptr);
                    self->direct_image_=probe.image;
                    self->direct_frame_=false;
                    if(compose){compose={};self->pixels_.clear();}
                    if(!shown && self->vulkan_ && self->vulkan_->supports_direct()){
                        shown=self->vulkan_->present_image(probe.image,true,ov_ptr);
                        vulkan_retry=!shown;
                    }
                }
            }catch(const std::exception& error){
                self->disable_direct_present();
                self->vulkan_.reset();
                std::lock_guard lock(self->mutex_);
                self->presenter_name_=std::string("gdi (vulkan failed: ")+error.what()+")";
                kon::session_log().write(std::string("warning presenter vulkan_failed reason=")+error.what());
            }
            if(vulkan_retry){InvalidateRect(hwnd,nullptr,FALSE);EndPaint(hwnd,&paint);return 0;}
            if(shown){
                if(input_us){const auto now=host_us();if(now>input_us){std::lock_guard lock(self->mutex_);auto& l=self->latency_;++l.frames;l.total_us+=now-input_us;l.max_us=std::max(l.max_us,now-input_us);}}
                EndPaint(hwnd,&paint);return 0;
            }
            if(compose)self->direct_image_={};
            // Large composed frames go straight into the Vulkan upload memory
            // (one copy instead of three); the overlay is drawn on top.
            // A repaint without a new frame shows the direct frame again (its
            // upload memory keeps it), with the overlay refreshed.
            if((compose || self->direct_frame_) && self->vulkan_)try{
                if(auto* image=self->vulkan_->begin_frame(self->width_,self->height_)){
                    const bool fresh=bool(compose);
                    if(compose){compose(image);compose={};self->direct_frame_=true;self->pixels_.clear();}
                    self->overlay_into(image,self->width_,self->height_,fresh);
                    shown=self->vulkan_->end_frame(true);
                    if(!shown && self->vulkan_){
                        // Swapchain recreated mid-resize/fullscreen: present once more cleanly without GDI black flash.
                        if(self->vulkan_->begin_frame(self->width_,self->height_))shown=self->vulkan_->end_frame(true);
                        vulkan_retry=!shown;
                    }
                }
            }catch(const std::exception& error){self->disable_direct_present();self->vulkan_.reset();std::lock_guard lock(self->mutex_);self->presenter_name_=std::string("gdi (vulkan failed: ")+error.what()+")";kon::session_log().write(std::string("warning presenter vulkan_failed reason=")+error.what());}
            if(vulkan_retry){InvalidateRect(hwnd,nullptr,FALSE);EndPaint(hwnd,&paint);return 0;}
#endif
            if(compose){self->pixels_.resize(std::size_t(self->width_)*self->height_);compose(self->pixels_.data());}
#ifdef KON_HAS_NATIVE_VULKAN
            if(shown || self->present_vulkan()){
                if(input_us){const auto now=host_us();if(now>input_us){std::lock_guard lock(self->mutex_);auto& l=self->latency_;++l.frames;l.total_us+=now-input_us;l.max_us=std::max(l.max_us,now-input_us);}}
                EndPaint(hwnd,&paint);return 0;}
#endif
            const auto dc=self->prepare_paint_buffer(target,client.right,client.bottom);
            FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            if(!self->pixels_.empty()) {
                BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=self->width_;
                info.bmiHeader.biHeight=-static_cast<LONG>(self->height_);info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
                const auto scale=std::min(static_cast<double>(client.right)/self->width_,static_cast<double>(client.bottom)/self->height_);
                const auto width=static_cast<int>(scale*self->width_),height=static_cast<int>(scale*self->height_);
                SetStretchBltMode(dc,COLORONCOLOR);
                StretchDIBits(dc,(client.right-width)/2,(client.bottom-height)/2,width,height,0,0,self->width_,self->height_,self->pixels_.data(),&info,DIB_RGB_COLORS,SRCCOPY);
            }
            self->draw_overlay(dc,client.right,client.bottom);
            if(dc!=target)BitBlt(target,0,0,client.right,client.bottom,dc,0,0,SRCCOPY);
            EndPaint(hwnd,&paint);return 0;
        }
        return DefWindowProcW(hwnd,message,w,l);
    }
};
#endif
class NativeDisplay {
public:
    struct Buffer {std::uint32_t address=0,stride=512,format=3;std::uint64_t input_us=0;};
    // Host time of the controller read the game used for the frame being drawn.
    void set_input_time(std::uint64_t us){input_us_=us;}
    NativeWindow::Latency take_latency(){return window_?window_->take_latency():NativeWindow::Latency{};}
    explicit NativeDisplay(psprecomp::GuestMemory& memory,bool show_window=false):memory_(memory),show_window_(show_window){}
    std::uint32_t set_mode(std::uint32_t mode,unsigned width,unsigned height) {
        if(mode!=0 || width!=480 || height!=272)return 0x80000107u;
        width_=width;height_=height;mode_=mode;
        if(show_window_ && !window_){window_=std::make_unique<NativeWindow>();if(online_handler_)window_->set_online_handler(online_handler_);}return 0;
    }
    std::uint32_t set_buffer(std::uint32_t address,unsigned stride,unsigned format,unsigned sync) {
        if(sync>1 || format>3)return 0x80000107u;
        if(address && ((address&15u) || stride<width_ || (stride&(stride-1u)) || stride>1024))return 0x800001FEu;
        if(address && !memory_.contains(address,static_cast<std::size_t>(stride)*height_*(format==3?4u:2u)))return 0x80000103u;
        // PC frame-rate modes: an immediate (sync 0) change also waits for the
        // frame end, and a frame still pending is shown before it is replaced.
        if(pc_presentation_ && pending_update_)latch_now();
        const Buffer next{address,stride,format,input_us_};pending_=next;
        if(sync==0 && !pc_presentation_){current_=next;pending_update_=false;present(address!=0);}else pending_update_=true;
        return 0;
    }
    Buffer buffer(unsigned sync) const{return sync?pending_:current_;}
    // Vblank timeline: the PSP refreshes at 60000/1001 Hz. The PC frame-rate
    // modes raise the refresh to `hz` (same 1000/1001 factor); a change starts
    // a new epoch at `now` so frame numbers stay monotonic.
    std::uint64_t frame_count(std::uint64_t microseconds) const{
        if(microseconds<epoch_us_)return epoch_frame_;
        return epoch_frame_+(microseconds-epoch_us_)*refresh_hz_/1001000u;
    }
    void set_refresh_hz(unsigned hz,std::uint64_t now){
        if(!hz || hz==refresh_hz_)return;
        epoch_frame_=frame_count(now);epoch_us_=now;refresh_hz_=hz;
    }
    unsigned refresh_hz()const{return refresh_hz_;}
    std::uint64_t vblank_time(std::uint64_t frame) const{
        return epoch_us_+((frame-epoch_frame_)*1001000u+refresh_hz_-1u)/refresh_hz_;
    }
    std::uint32_t until_next_vblank(std::uint64_t microseconds) const {
        return static_cast<std::uint32_t>(vblank_time(frame_count(microseconds)+1u)-microseconds);
    }
    std::uint64_t until_vblank(std::uint64_t microseconds,std::uint32_t cycles) const {
        if(!cycles || cycles>0x7FFFFFFFu)throw std::invalid_argument("Vblank count must be positive");
        return vblank_time(frame_count(microseconds)+cycles)-microseconds;
    }
    // PC frame-rate modes: show the pending buffer now instead of at the next
    // 60 Hz vblank, so every logic frame is presented as soon as it is done.
    void latch_now(){
        pending_ticks_=0;
        if(!pending_update_)return;
        const bool new_frame=pending_.address!=0;current_=pending_;pending_update_=false;present(new_frame);
    }
    void set_pc_presentation(bool enabled){if(!enabled && pending_update_ && pc_presentation_)latch_now();pc_presentation_=enabled;}
    void update(std::uint64_t microseconds) {
        const auto frame=frame_count(microseconds);
        if(frame>last_frame_ && pc_presentation_){
            // PC modes present at frame ends; a buffer left pending for three
            // 60 Hz ticks (the game stopped ending frames) is still shown, and
            // the unchanged scanout is not re-read (it may be mid-render).
            last_frame_=frame;
            if(pending_update_ && ++pending_ticks_>=3){pending_ticks_=0;latch_now();}else if(window_)window_->pump();
        }
        else if(frame>last_frame_) {
            last_frame_=frame;const bool new_frame=pending_update_ && pending_.address;
            if(pending_update_){current_=pending_;pending_update_=false;}
            present(new_frame);
        }
        if(microseconds>=fps_sample_us_+1000000ull){fps_=double(submitted_frames_-fps_sample_frames_)*1000000.0/double(microseconds-fps_sample_us_);fps_sample_us_=microseconds;fps_sample_frames_=submitted_frames_;fps_available_=true;
#ifdef __ANDROID__
            NativeWindow::fps_value().store(fps_); // presenter overlay (no GDI text on Android)
#endif
        }
        if(window_)window_->pump();
    }
    double measured_fps()const{return fps_;}
    std::uint64_t present_us()const{return present_us_;}
    std::string presenter()const{return window_?window_->presenter_name():"none";}
    bool fps_available()const{return fps_available_;}
    bool has_window() const {return window_!=nullptr;}
    bool closed() const{return window_ && window_->closed();}
    bool minimized() const{return window_ && window_->minimized();}
    std::uint64_t window_frames() const{return window_?window_->window_frames():0;}
    std::uint64_t submitted_frames() const{return submitted_frames_;}
    bool focused() const{return window_ && window_->focused();}
    bool fullscreen() const{return window_ && window_->fullscreen();}
    void set_fullscreen(bool on){NativeWindow::start_fullscreen()=on;if(window_)window_->set_fullscreen(on);}
    std::uint32_t consume_key_presses(){return window_?window_->consume_key_presses():0;}
    std::uint32_t peek_key_presses(){return window_?window_->peek_key_presses():0;}
    void acknowledge_key_presses(std::uint32_t delivered){if(window_)window_->acknowledge_key_presses(delivered);}
    void request_menu(){if(window_)window_->request_menu();}
    // On-screen keyboard; without a window the original text is kept at once.
    void begin_text_input(std::wstring description,std::wstring initial,unsigned limit){
        if(window_)window_->begin_text_input(std::move(description),std::move(initial),limit);else no_window_text_=NativeWindow::TextInput{std::move(initial),false};}
    // Kept until the window exists (it opens when the game sets its display mode).
    void set_online_handler(NativeWindow::OnlineHandler handler){online_handler_=std::move(handler);if(window_)window_->set_online_handler(online_handler_);}
    NativeWindow::OnlineHandler online_handler_;
    std::optional<NativeWindow::TextInput> text_input_result(){
        if(window_)return window_->text_input_result();auto result=std::move(no_window_text_);no_window_text_.reset();return result;}
    // Asynchronous rendering: presentations go to the render thread, which
    // shows the buffer once its draws are done (present_buffer).
    void set_present_hook(std::function<void(const Buffer&,bool)> hook){present_hook_=std::move(hook);}
    void present_buffer(const Buffer& buffer,bool new_frame){
#ifdef __ANDROID__
        static std::atomic<unsigned> log_count{0};const auto n=++log_count;
        if(n<=3 || n%300==0)std::cout<<"android_vk_present_buffer n="<<n<<" address="<<buffer.address<<" stride="<<buffer.stride<<" format="<<buffer.format<<" window="<<bool(window_)<<" new="<<new_frame<<std::endl;
#endif
        if(!window_)return;
        const auto start=std::chrono::steady_clock::now();
        static const char* capture_dir=std::getenv("KON_PRESENT_CAPTURE_DIR"); // diagnostic: presented image once per second
        const bool capture=capture_dir && start>=next_present_capture_;
        unsigned scale=1;NativeWindow::Compose compose;
        if(hires_source_)if(const auto view=hires_source_(buffer.address,buffer.stride))if((compose=hires_compose(buffer,view)))scale=view.scale;
        StatsValues::instance().width.store(width_*scale,std::memory_order_relaxed);StatsValues::instance().height.store(height_*scale,std::memory_order_relaxed);
        if(scale>1){
            ++hires_presents_;
            // The window thread copies the enlarged image when it paints: the
            // backend fills its other image meanwhile, so batches do not wait.
            if(capture){present_pixels_.resize(std::size_t(width_*scale)*height_*scale);compose(present_pixels_.data());last_capture_=present_pixels_;compose={};
                window_->present_swap(present_pixels_,width_*scale,height_*scale,new_frame,new_frame?buffer.input_us:0);}
            else window_->present_compose(std::move(compose),width_*scale,height_*scale,new_frame,new_frame?buffer.input_us:0);
        }else{pixels_into(buffer,present_pixels_);if(capture)write_present_capture(start,1);window_->present_swap(present_pixels_,width_,height_,new_frame,new_frame?buffer.input_us:0);}
        if(capture && scale>1)write_present_capture(start,scale,true);
        present_us_+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
    }
    void write_present_capture(std::chrono::steady_clock::time_point now,unsigned scale,bool swapped=false){
        static const auto every=std::chrono::milliseconds([]{const char* v=std::getenv("KON_PRESENT_CAPTURE_MS");return v?std::max(10,std::atoi(v)):1000;}());next_present_capture_=now+every; // KON_PRESENT_CAPTURE_MS: interval (default 1 s)
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now-capture_origin_).count();
        static const long long begin=[]{const char* v=std::getenv("KON_PRESENT_CAPTURE_BEGIN_MS");return v?std::atoll(v):0ll;}(); // diagnostic window start
        if(ms<begin)return;
        // After present_swap the composed image is the window's; capture the copy kept before.
        if(swapped)write_bitmap(std::filesystem::path(std::getenv("KON_PRESENT_CAPTURE_DIR"))/("present_"+std::to_string(ms)+"ms.bmp"),last_capture_,width_*scale,height_*scale);
        else write_bitmap(std::filesystem::path(std::getenv("KON_PRESENT_CAPTURE_DIR"))/("present_"+std::to_string(ms)+"ms.bmp"),present_pixels_,width_*scale,height_*scale);
    }
    std::vector<std::uint32_t> last_capture_;
    // Internal resolution: the render thread's source of enlarged buffers.
    void set_hires_source(std::function<NativeHiresView(std::uint32_t,unsigned)> source){hires_source_=std::move(source);}
    std::uint64_t hires_presents()const{return hires_presents_;}
    std::uint64_t hires_fallback_tiles()const{return hires_fallback_tiles_;}
    std::uint64_t hires_bad_presents()const{return hires_bad_presents_;}
    // An enlarged buffer, 16x16 original pixels at a time: where the guest's
    // buffer still equals the snapshot its last batch left, the enlarged
    // samples (already BGRA); elsewhere (written since by the guest or the CPU
    // renderer) the original pixel, repeated. The comparison runs here; the
    // returned function copies the samples while the view's plane stays
    // reserved. Empty when the view does not cover the screen. An unchanged
    // frame that is also a GPU image is offered to targets that can sample it.
    NativeWindow::Compose hires_compose(const Buffer& buffer,const NativeHiresView& view)const{
        const unsigned n=view.scale,bytes=buffer.format==3?4u:2u;
        if(!view || buffer.format>3 || n<2 || n>4 || view.stride!=buffer.stride || view.stride<width_ || view.width<width_ || view.rows<height_ || view.snapshot.size()<std::size_t(height_-1)*view.stride+width_)return {};
        NativeMemoryView scanout(memory_,buffer.address,(static_cast<std::size_t>(height_-1)*buffer.stride+width_)*bytes);
        if(!scanout.direct())return {};
        const auto* in=scanout.data();
        const unsigned columns=(width_+15)/16,rows=(height_+15)/16;
        std::shared_ptr<std::uint32_t[]> changed;
        std::vector<std::uint8_t> same;unsigned changed_tiles=0;
        // Keeps the original pixels of a tile.
        const auto freeze=[&](unsigned tx,unsigned ty){
            ++changed_tiles;same[std::size_t(ty/16)*columns+tx/16]=0;
            const auto* table=bytes==4?nullptr:bgra_tables()[buffer.format].data();
            for(unsigned yy=ty;yy<std::min(height_,ty+16);++yy)for(unsigned x=tx;x<std::min(width_,tx+16);++x){
                std::uint32_t v=0;std::memcpy(&v,in+(std::size_t(yy)*buffer.stride+x)*bytes,bytes);
                changed[std::size_t(yy)*width_+x]=table?table[v]:(ScanoutTarget::swap_rb(v)|0xFF000000u);
            }
        };
        // Most frames have no guest writes after the GPU commit. Compare
        // whole visible rows, ignoring pitch padding. Inspect individual
        // tiles only on mismatched rows and freeze each changed tile once.
        for(unsigned y=0;y<height_;++y){
            const auto* snap=view.snapshot.data()+std::size_t(y)*view.stride;
            const auto* row=in+std::size_t(y)*buffer.stride*bytes;
            const auto matches=[&](unsigned left,unsigned right){
                if(bytes==4)return bytes_equal(row+left*4u,snap+left,std::size_t(right-left)*4u);
                static_assert(std::endian::native==std::endian::little);
                unsigned x=left;
#if defined(__aarch64__)
                uint16x8_t acc=vdupq_n_u16(0);
                for(;x+8u<=right;x+=8u){
                    uint16x8_t v;std::memcpy(&v,row+std::size_t(x)*2u,16);
                    uint32x4_t s0,s1;std::memcpy(&s0,snap+x,16);std::memcpy(&s1,snap+x+4u,16);
                    const uint16x8_t s=vuzp1q_u16(vreinterpretq_u16_u32(s0),vreinterpretq_u16_u32(s1));
                    acc=vorrq_u16(acc,veorq_u16(v,s));
                }
                if(vmaxvq_u32(vreinterpretq_u32_u16(acc))!=0u)return false;
#elif defined(__SSE2__)
                __m128i acc=_mm_setzero_si128();
                for(;x+8u<=right;x+=8u){
                    const __m128i v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(row+std::size_t(x)*2u));
                    const __m128i s0=_mm_loadu_si128(reinterpret_cast<const __m128i*>(snap+x));
                    const __m128i s1=_mm_loadu_si128(reinterpret_cast<const __m128i*>(snap+x+4u));
                    const __m128i s=_mm_packs_epi32(_mm_srai_epi32(_mm_slli_epi32(s0,16),16),_mm_srai_epi32(_mm_slli_epi32(s1,16),16));
                    acc=_mm_or_si128(acc,_mm_xor_si128(v,s));
                }
                if(_mm_movemask_epi8(_mm_cmpeq_epi8(acc,_mm_setzero_si128()))!=0xFFFF)return false;
#endif
                for(;x<right;++x){
                    std::uint16_t v;std::memcpy(&v,row+std::size_t(x)*2u,2);
                    if(v!=std::uint16_t(snap[x]))return false;
                }
                return true;
            };
            if(matches(0,width_))continue;
            if(!changed){
                same.assign(std::size_t(columns)*rows,1);
                // Only tiles marked dirty are ever read from this array.
                changed.reset(new std::uint32_t[std::size_t(width_)*height_]);
            }
            const auto ty=y&~15u;
            for(unsigned tx=0;tx<width_;tx+=16){
                if(same[std::size_t(ty/16)*columns+tx/16] && !matches(tx,std::min(width_,tx+16)))freeze(tx,ty);
            }
        }
        // Mixing tiles takes the samples, which a direct frame did not make;
        // if they cannot be had, the whole frame is the original one.
        const auto* samples=view.pixels;
        if(changed && view.read_samples)samples=view.read_samples();
        if(changed && !samples)for(unsigned ty=0;ty<height_;ty+=16)for(unsigned tx=0;tx<width_;tx+=16)if(same[std::size_t(ty/16)*columns+tx/16])freeze(tx,ty);
        const NativePresentImage image=changed?NativePresentImage{}:view.present_image;
        // Diagnostic: original tiles shown instead of enlarged ones.
        hires_fallback_tiles_+=changed_tiles;if(changed_tiles*4>columns*rows)++hires_bad_presents_;
        if(view.readers)view.readers->fetch_add(1);
        // Releases the plane when the image is built or replaced unbuilt.
        auto reserved=std::shared_ptr<void>(nullptr,[readers=view.readers](void*){if(readers)readers->fetch_sub(1);});
        const unsigned width=width_,height=height_,source=view.stride*n;const bool view_rgba=view.rgba;
        return [=,same=std::move(same)](ScanoutTarget target){
            const unsigned wide=width*n,pitch=target.stride?target.stride:wide;
            if(!changed && target.direct && (image || (samples && target.rgba==view_rgba))){
                *target.direct={target.rgba==view_rgba?samples:nullptr,source,image};return;
            }
            if(!target.pixels || pitch<wide)return;
            // Enlarged samples are BGRA on Windows and already RGBA on Android.
            const ScanoutTarget clean{target.pixels,pitch,target.rgba!=view_rgba};
            if(!changed){
                // Only an image: a target must ask through `direct` first.
                if(!samples){for(unsigned y=0;y<height*n;++y)std::fill_n(target.pixels+std::size_t(y)*pitch,wide,0xFF000000u);return;}
                for(unsigned y=0;y<height*n;++y)
                    clean.copy_row(clean.pixels+std::size_t(y)*pitch,samples+std::size_t(y)*source,wide);
                return;
            }
            for(unsigned ty=0;ty<height;ty+=16)for(unsigned tx=0;tx<width;){
                // Copy adjacent clean tiles as one run, also on mixed frames.
                const auto* band=same.data()+std::size_t(ty/16)*columns;
                const auto equal=band[tx/16];
                unsigned x1=tx+16;
                while(x1<width && band[x1/16]==equal)x1+=16;
                x1=std::min(width,x1);
                const unsigned y1=std::min(height,ty+16);
                for(unsigned y=ty;y<y1;++y)for(unsigned dy=0;dy<n;++dy){
                    auto* out=target.pixels+(std::size_t(y)*n+dy)*pitch;
                    if(equal)clean.copy_row(out+tx*n,samples+(std::size_t(y)*n+dy)*source+tx*n,(x1-tx)*n);
                    else for(unsigned x=tx;x<x1;++x){
                        const auto c=changed[std::size_t(y)*width+x];
                        std::fill_n(out+x*n,n,target.rgba?ScanoutTarget::swap_rb(c):c);
                    }
                }
                tx=x1;
            }
            (void)reserved;
        };
    }
    std::vector<std::uint32_t> present_pixels_; // render thread only
    std::function<NativeHiresView(std::uint32_t,unsigned)> hires_source_;std::uint64_t hires_presents_=0;mutable std::uint64_t hires_fallback_tiles_=0,hires_bad_presents_=0;
    std::chrono::steady_clock::time_point next_present_capture_{},capture_origin_=std::chrono::steady_clock::now();
    static void bmp_u16(std::ofstream& out,unsigned value){const char bytes[2]={char(value&0xFFu),char((value>>8)&0xFFu)};out.write(bytes,2);}
    static void bmp_u32(std::ofstream& out,std::uint32_t value){const char bytes[4]={char(value&0xFFu),char((value>>8)&0xFFu),char((value>>16)&0xFFu),char((value>>24)&0xFFu)};out.write(bytes,4);}
    static void write_bitmap(const std::filesystem::path& path,const std::vector<std::uint32_t>& data,unsigned width,unsigned height){
        const auto bytes=static_cast<std::uint32_t>(data.size()*4u);
        std::ofstream out(path,std::ios::binary);
        // 14-byte BMP file header + 40-byte BITMAPINFOHEADER, top-down 32-bit BGRA.
        out.put('B');out.put('M');bmp_u32(out,14u+40u+bytes);bmp_u16(out,0);bmp_u16(out,0);bmp_u32(out,14u+40u);
        bmp_u32(out,40u);bmp_u32(out,width);bmp_u32(out,0u-static_cast<std::uint32_t>(height));bmp_u16(out,1);bmp_u16(out,32);
        bmp_u32(out,0);bmp_u32(out,bytes);bmp_u32(out,2835);bmp_u32(out,2835);bmp_u32(out,0);bmp_u32(out,0);
        out.write(reinterpret_cast<const char*>(data.data()),bytes);
        if(!out)throw std::runtime_error("Cannot write bitmap");
    }
    // 16-bit guest pixel to BGRA, per format; built once, thread-safely (the
    // render thread and captures both convert).
    static const std::array<std::vector<std::uint32_t>,3>& bgra_tables(){
        static const auto tables=[]{std::array<std::vector<std::uint32_t>,3> t;for(unsigned f=0;f<3;++f){t[f].resize(65536);for(std::uint32_t v=0;v<65536;++v)t[f][v]=psp_pixel_bgra(v,f)|0xFF000000u;}return t;}();
        return tables;
    }
    std::vector<std::uint32_t> pixels() const {return pixels(current_);}
    std::vector<std::uint32_t> pixels(const Buffer& buffer) const {std::vector<std::uint32_t> result;pixels_into(buffer,result);return result;}
    void pixels_into(const Buffer& current_,std::vector<std::uint32_t>& pixels) const {
        const auto count=static_cast<std::size_t>(width_)*height_;
        if(!current_.address){pixels.assign(count,0xFF000000u);return;}
        pixels.resize(count);
        const unsigned bytes=current_.format==3?4u:2u;
        NativeMemoryView scanout(memory_,current_.address,(static_cast<std::size_t>(height_-1)*current_.stride+width_)*bytes);
        if(scanout.direct() && bytes==4){
            // 8888 scanout: swap R/B and force alpha, one row at a time.
            for(unsigned y=0;y<height_;y++){
                const auto* row=scanout.data()+std::size_t(y)*current_.stride*4u;
                auto* out=pixels.data()+std::size_t(y)*width_;
                for(unsigned x=0;x<width_;++x){
                    std::uint32_t v;std::memcpy(&v,row+x*4u,4);out[x]=ScanoutTarget::swap_rb(v)|0xFF000000u;
                }
            }
            return;
        }
        if(scanout.direct()){
            // 16-bit scanout: bulk read, then one table lookup per pixel (presented every frame).
            // Built once, thread-safely: the render thread and captures both convert.
            const auto& table=bgra_tables()[current_.format];
            const auto* in=scanout.data();
            for(unsigned y=0;y<height_;y++){const auto* row=in+std::size_t(y)*current_.stride*2u;auto* out=&pixels[std::size_t(y)*width_];
                for(unsigned x=0;x<width_;x++){std::uint16_t v;std::memcpy(&v,row+x*2u,2);out[x]=table[v];}}
            return;
        }
        for(unsigned y=0;y<height_;y++)for(unsigned x=0;x<width_;x++) {
            const auto offset=(y*current_.stride+x)*bytes;
            const auto raw=bytes==4?scanout.load32(offset):scanout.load16(offset);
            pixels[static_cast<std::size_t>(y)*width_+x]=psp_pixel_bgra(raw,current_.format)|0xFF000000u;
        }
        return;
    }
    void save_bitmap(const std::filesystem::path& path,bool fps_overlay=false) const {
        auto data=pixels();
#ifdef _WIN32
        if(fps_overlay){
            const auto bytes=static_cast<std::uint32_t>(data.size()*4u);
            BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=width_;info.biHeight=-static_cast<LONG>(height_);info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;info.biSizeImage=bytes;
            BITMAPINFO dib{};dib.bmiHeader=info;HDC dc=CreateCompatibleDC(nullptr);void* pixels=nullptr;HBITMAP bitmap=CreateDIBSection(dc,&dib,DIB_RGB_COLORS,&pixels,nullptr,0);
            if(!dc || !bitmap || !pixels){if(bitmap)DeleteObject(bitmap);if(dc)DeleteDC(dc);throw std::runtime_error("Cannot create FPS capture overlay");}
            const auto old=SelectObject(dc,bitmap);std::memcpy(pixels,data.data(),bytes);
            SetBkMode(dc,TRANSPARENT);
            wchar_t label[64];if(fps_available_)std::swprintf(label,64,L"%.1f FPS",fps_);else std::swprintf(label,64,L"-- FPS");
            const auto font=CreateFontW(-11,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");const auto oldfont=SelectObject(dc,font);
            SetTextColor(dc,RGB(20,18,28));TextOutW(dc,5,6,label,std::wcslen(label));
            SetTextColor(dc,RGB(255,255,255));TextOutW(dc,5,5,label,std::wcslen(label));
            GdiFlush();std::memcpy(data.data(),pixels,bytes);SelectObject(dc,oldfont);if(font)DeleteObject(font);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
        }
#else
        (void)fps_overlay;
#endif
        write_bitmap(path,data,width_,height_);
    }
private:
    psprecomp::GuestMemory& memory_;bool show_window_=false;
    std::unique_ptr<NativeWindow> window_;
    unsigned mode_=0,width_=480,height_=272;Buffer current_,pending_;bool pending_update_=false,pc_presentation_=false;std::uint64_t input_us_=0;unsigned pending_ticks_=0;
    std::uint64_t last_frame_=0,epoch_us_=0,epoch_frame_=0;unsigned refresh_hz_=60;
    std::uint64_t submitted_frames_=0,fps_sample_us_=0,fps_sample_frames_=0;
    double fps_=0;bool fps_available_=false;std::atomic<std::uint64_t> present_us_{0};
    std::function<void(const Buffer&,bool)> present_hook_;
    // Count buffer submissions actually presented, never repeated scanout or WM_PAINT.
    // Convert and repaint only new frames; an unchanged scanout is refreshed at
    // 15 Hz (covers guests that draw into the displayed buffer directly).
    void present(bool new_frame){
        if(new_frame)++submitted_frames_;if(!window_)return;
        if(!new_frame && (++stale_presents_&3u)){window_->pump();return;}
        if(present_hook_){present_hook_(current_,new_frame);return;}
        const auto start=std::chrono::steady_clock::now();window_->present(pixels(),width_,height_,new_frame,new_frame?current_.input_us:0);
        present_us_+=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
    }
    unsigned stale_presents_=0;std::optional<NativeWindow::TextInput> no_window_text_;
};
}
