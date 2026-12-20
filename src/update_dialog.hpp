#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native_port_settings.hpp"
#include "native_update.hpp"
#include "release_notes.hpp"
#include "ui_text.hpp"
#include "version_info.hpp"
#include "win_dialog_util.hpp"
#include <commctrl.h>
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
// Visible update screen for the Windows launcher (no console). For an
// available newer version it shows the installed and new version, a brief
// summary, the download size and the complete scrollable release notes, plus
// the buttons Actualizar, Más tarde and Omitir esta versión and the
// "Avisar al abrir" checkbox (the existing config/settings.ini updates key:
// 0 disables the background check on launcher start). Downloads and
// installation run in a worker thread, so the window stays responsive and can
// show progress. The update is installed only from the launcher, never from
// the game. userdata/ and config/ are never touched by install_update():
// saves and settings survive every update; config/actualizacion_omitida.txt is
// written by the launcher for Omitir esta versión.
namespace kon {
struct UpdateDialogResult {
    enum class Action {Later,Skipped,Installed};
    Action action=Action::Later;
    std::string tag;
};

namespace update_dialog_detail {
constexpr int kSearchButton=1001;
constexpr int kInstallButton=1002;
constexpr int kLaterButton=1003;
constexpr int kSkipButton=1004;
constexpr int kNotifyCheck=1005;
constexpr UINT kSearchMessage=WM_APP+71;
constexpr UINT kInstallProgress=WM_APP+72;
constexpr UINT kInstallResult=WM_APP+73;
inline constexpr const wchar_t* kSettingsFile=L"config/settings.ini";
inline constexpr const char* kUpdatesKey="updates";

struct SharedState {
    std::mutex mutex;
    bool alive=true;
};

struct SearchOutcome {
    std::optional<ReleaseInfo> release;
    std::wstring error;
};

struct ProgressMessage {
    InstallPhase phase=InstallPhase::Downloading;
    std::uint64_t done=0,total=0;
};

struct InstallOutcome {
    bool ok=false;
    bool partial=false;
    std::wstring error;
};

inline bool post(HWND window,const std::shared_ptr<SharedState>& shared,UINT message,WPARAM wparam,LPARAM lparam){
    std::lock_guard<std::mutex> lock(shared->mutex);
    if(!shared->alive || !window || !IsWindow(window))return false;
    return PostMessageW(window,message,wparam,lparam)!=0;
}
inline void post_search(HWND window,const std::shared_ptr<SharedState>& shared,SearchOutcome* outcome){
    if(!post(window,shared,kSearchMessage,0,reinterpret_cast<LPARAM>(outcome)))delete outcome;
}
inline void post_progress(HWND window,const std::shared_ptr<SharedState>& shared,InstallPhase phase,std::uint64_t done,std::uint64_t total){
    auto* message=new ProgressMessage{phase,done,total};
    if(!post(window,shared,kInstallProgress,0,reinterpret_cast<LPARAM>(message)))delete message;
}
inline void post_install(HWND window,const std::shared_ptr<SharedState>& shared,InstallOutcome* outcome){
    if(!post(window,shared,kInstallResult,0,reinterpret_cast<LPARAM>(outcome)))delete outcome;
}

inline void search_worker(HWND window,const std::shared_ptr<SharedState>& shared){
    auto* outcome=new SearchOutcome;
    try{
        std::wstring error;
        outcome->release=latest_release(10000,&error);
        outcome->error=std::move(error);
    }catch(const std::exception& e){outcome->error=win_ui::utf8_to_wide(e.what());}
    catch(...){outcome->error=kon::tr(L"No se pudo comprobar la actualización.",L"Could not check for updates.");}
    post_search(window,shared,outcome);
}
inline void install_worker(std::filesystem::path root,ReleaseInfo info,HWND window,const std::shared_ptr<SharedState>& shared){
    auto* outcome=new InstallOutcome;
    try{
        install_update(root,info,[&](InstallPhase phase,std::uint64_t done,std::uint64_t total){
            post_progress(window,shared,phase,done,total);
        });
        outcome->ok=true;
    }catch(const UpdatePartialError& e){outcome->partial=true;outcome->error=win_ui::utf8_to_wide(e.what());}
    catch(const std::exception& e){outcome->error=win_ui::utf8_to_wide(e.what());}
    catch(...){outcome->error=kon::tr(L"Error desconocido al instalar la actualización.",L"Unknown error while installing the update.");}
    post_install(window,shared,outcome);
}
inline std::wstring format_size(std::uint64_t bytes){
    if(!bytes)return {};
    wchar_t buffer[48]{};
    if(bytes>=(1u<<20))std::swprintf(buffer,48,L"%.1f MB",double(bytes)/double(1u<<20));
    else std::swprintf(buffer,48,L"%llu KB",static_cast<unsigned long long>((bytes+1023u)/1024u));
    return buffer;
}
inline std::wstring download_size_text(const ReleaseInfo& release){
    const auto update=format_size(release.update_size);
    const auto full=format_size(release.full_size);
    if(!update.empty() && !full.empty())
        return std::wstring(kon::tr(L"Descarga: ",L"Download: "))+update+kon::tr(L" (actualización) · ",L" (update) · ")+full+kon::tr(L" (paquete completo)",L" (full package)");
    if(!update.empty())return std::wstring(kon::tr(L"Descarga: ",L"Download: "))+update+kon::tr(L" (actualización)",L" (update)");
    if(!full.empty())return std::wstring(kon::tr(L"Descarga: ",L"Download: "))+full+kon::tr(L" (paquete completo)",L" (full package)");
    return kon::tr(L"Descarga: tamaño no disponible.",L"Download: size not available.");
}
inline std::wstring windows_lines(const std::wstring& text){return win_ui::windows_lines(text);}
}  // namespace update_dialog_detail

class UpdateDialog {
public:
    UpdateDialog(std::filesystem::path root,std::optional<ReleaseInfo> initial,bool auto_install,HWND owner=nullptr)
        : root_(std::move(root)),initial_(std::move(initial)),auto_install_(auto_install),owner_(owner),
          shared_(std::make_shared<update_dialog_detail::SharedState>()){
        dpi_=win_ui::screen_dpi();
    }
    ~UpdateDialog(){
        {
            std::lock_guard<std::mutex> lock(shared_->mutex);
            shared_->alive=false;
        }
        if(hwnd_ && IsWindow(hwnd_))DestroyWindow(hwnd_);
        if(search_thread_.joinable())search_thread_.detach();  // only posts to SharedState after this
        if(install_thread_.joinable())install_thread_.join();
        if(font_)DeleteObject(font_);
        if(bold_)DeleteObject(bold_);
        if(small_)DeleteObject(small_);
    }
    UpdateDialog(const UpdateDialog&)=delete;
    UpdateDialog& operator=(const UpdateDialog&)=delete;

    std::optional<UpdateDialogResult> run();

private:
    int scale(int value)const{return MulDiv(value,dpi_,96);}
    HFONT make_font(int points,int weight)const{return win_ui::make_font(dpi_,points,weight);}
    bool create_controls();
    void layout_controls();
    void layout_buttons();
    void set_status(const std::wstring& text);
    void set_notes(const std::wstring& text);
    void set_marquee(bool on);
    void set_progress(std::uint64_t done,std::uint64_t total);
    void update_version_label();
    void update_controls();
    void start_search();
    void start_install();
    void apply_release(const ReleaseInfo& release);
    void maybe_auto_install();
    void on_search_result(update_dialog_detail::SearchOutcome& outcome);
    void on_progress(const update_dialog_detail::ProgressMessage& progress);
    void on_install_result(update_dialog_detail::InstallOutcome& outcome);
    void close_later();
    void drain_messages();
    void set_window_title(bool new_version);

    static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam);

    std::filesystem::path root_;
    std::optional<ReleaseInfo> initial_;
    std::optional<ReleaseInfo> release_;
    bool auto_install_=false,auto_install_done_=false;
    bool update_available_=false,busy_=false,installing_=false,finished_=false,closed_=false;
    bool show_summary_=false,show_size_=false;
    int summary_height_px_=0;
    std::optional<UpdateDialogResult> result_;
    int dpi_=96;
    HWND owner_=nullptr;
    HWND hwnd_=nullptr,version_=nullptr,status_=nullptr,summary_label_=nullptr,summary_=nullptr,size_=nullptr;
    HWND notes_=nullptr,footer_=nullptr,footnote_=nullptr,progress_=nullptr,notify_=nullptr;
    HWND search_=nullptr,install_=nullptr,later_=nullptr,skip_=nullptr;
    HFONT font_=nullptr,bold_=nullptr,small_=nullptr;
    std::shared_ptr<update_dialog_detail::SharedState> shared_;
    std::thread search_thread_,install_thread_;
    std::uint64_t last_download_chunk_=~std::uint64_t(0);
};

inline LRESULT CALLBACK UpdateDialog::window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam){
    auto* self=reinterpret_cast<UpdateDialog*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    switch(message){
        case WM_NCCREATE:{
            auto* create=reinterpret_cast<CREATESTRUCTW*>(lparam);
            self=static_cast<UpdateDialog*>(create->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
            if(self)self->hwnd_=hwnd;
            return TRUE;
        }
        case WM_CREATE:
            if(!self || !self->create_controls())return -1;
            return 0;
        case WM_COMMAND:
            if(!self)break;
            switch(LOWORD(wparam)){
                case IDCANCEL:self->close_later();return 0;
                case update_dialog_detail::kSearchButton:self->start_search();return 0;
                case update_dialog_detail::kInstallButton:self->start_install();return 0;
                case update_dialog_detail::kLaterButton:self->close_later();return 0;
                case update_dialog_detail::kSkipButton:
                    if(self->update_available_ && !self->busy_ && !self->installing_ && self->release_){
                        self->result_=UpdateDialogResult{UpdateDialogResult::Action::Skipped,self->release_->tag};
                        DestroyWindow(hwnd);
                    }
                    return 0;
                case update_dialog_detail::kNotifyCheck:
                    if(HIWORD(wparam)==BN_CLICKED){
                        const bool on=SendMessageW(self->notify_,BM_GETCHECK,0,0)==BST_CHECKED;
                        if(!write_port_setting(self->root_/L"config"/L"settings.ini",update_dialog_detail::kUpdatesKey,on?"1":"0")){
                            SendMessageW(self->notify_,BM_SETCHECK,on?BST_UNCHECKED:BST_CHECKED,0);
                            MessageBoxW(hwnd,kon::tr(L"No se pudo guardar config\\settings.ini. Comprueba los permisos y el espacio disponible.",
                                                     L"Could not save config\\settings.ini. Check permissions and free space."),
                                kon::tr(L"Ajustes sin guardar",L"Settings not saved"),MB_OK|MB_ICONERROR);
                        }
                    }
                    return 0;
            }
            break;
        case WM_CLOSE:
            if(self)self->close_later();
            return 0;
        case WM_KEYDOWN:
            if(self && wparam==VK_ESCAPE){self->close_later();return 0;}
            break;
        case WM_TIMER:
            if(self && wparam==1){KillTimer(hwnd,1);DestroyWindow(hwnd);return 0;}
            break;
        case update_dialog_detail::kSearchMessage:
            if(self){
                std::unique_ptr<update_dialog_detail::SearchOutcome> outcome(
                    reinterpret_cast<update_dialog_detail::SearchOutcome*>(lparam));
                self->on_search_result(*outcome);
            }
            return 0;
        case update_dialog_detail::kInstallProgress:
            if(self){
                std::unique_ptr<update_dialog_detail::ProgressMessage> progress(
                    reinterpret_cast<update_dialog_detail::ProgressMessage*>(lparam));
                self->on_progress(*progress);
            }
            return 0;
        case update_dialog_detail::kInstallResult:
            if(self){
                std::unique_ptr<update_dialog_detail::InstallOutcome> outcome(
                    reinterpret_cast<update_dialog_detail::InstallOutcome*>(lparam));
                self->on_install_result(*outcome);
            }
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if(self){
                auto* hdc=reinterpret_cast<HDC>(wparam);
                SetBkMode(hdc,TRANSPARENT);
                const auto control=reinterpret_cast<HWND>(lparam);
                if(control==self->footnote_ || control==self->size_)SetTextColor(hdc,GetSysColor(COLOR_GRAYTEXT));
                else SetTextColor(hdc,RGB(43,43,43));
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
            }
            break;
        case WM_CTLCOLOREDIT:
            if(self){
                auto* hdc=reinterpret_cast<HDC>(wparam);
                SetBkColor(hdc,RGB(255,255,255));SetTextColor(hdc,RGB(43,43,43));
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
            }
            break;
        case WM_DESTROY:
            if(self){
                {
                    std::lock_guard<std::mutex> lock(self->shared_->mutex);
                    self->shared_->alive=false;
                }
                self->drain_messages();
                self->finished_=true;
                self->closed_=true;
            }
            if(!self || !self->owner_)PostQuitMessage(0);
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            if(self)self->hwnd_=nullptr;
            break;
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

inline bool UpdateDialog::create_controls(){
    font_=make_font(11,FW_NORMAL);bold_=make_font(14,FW_BOLD);small_=make_font(9,FW_NORMAL);
    const auto instance=GetModuleHandleW(nullptr);
    const auto make_static=[&](const wchar_t* text,DWORD style=SS_LEFT|SS_NOPREFIX){
        return CreateWindowExW(0,L"STATIC",text,WS_CHILD|WS_VISIBLE|style,0,0,0,0,hwnd_,nullptr,instance,nullptr);
    };
    version_=make_static(L"");
    status_=make_static(kon::tr(L"Preparando…",L"Preparing…"));
    summary_label_=make_static(kon::tr(L"Resumen",L"Summary"));
    summary_=make_static(L"");
    size_=make_static(L"");
    notes_=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
        WS_CHILD|WS_VISIBLE|WS_VSCROLL|WS_TABSTOP|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,
        0,0,0,0,hwnd_,nullptr,instance,nullptr);
    footer_=make_static(kon::tr(L"Tus partidas y ajustes se conservan.",L"Your saves and settings are kept."));
    footnote_=make_static(kon::tr(
            L"La actualización se instala desde el lanzador, no desde el juego. Tus partidas y ajustes se conservan.",
            L"The update is installed from the launcher, not from the game. Your saves and settings are kept."));
    progress_=CreateWindowExW(0,PROGRESS_CLASSW,nullptr,WS_CHILD|PBS_SMOOTH,0,0,0,0,hwnd_,nullptr,instance,nullptr);
    const auto make_button=[&](const wchar_t* text,int id){
        return CreateWindowExW(0,L"BUTTON",text,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,
            0,0,0,0,hwnd_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
    };
    search_=make_button(kon::tr(L"Buscar actualizaciones",L"Check for updates"),update_dialog_detail::kSearchButton);
    install_=make_button(kon::tr(L"Actualizar",L"Update"),update_dialog_detail::kInstallButton);
    later_=make_button(kon::tr(L"Más tarde",L"Later"),update_dialog_detail::kLaterButton);
    skip_=make_button(kon::tr(L"Omitir esta versión",L"Skip this version"),update_dialog_detail::kSkipButton);
    notify_=CreateWindowExW(0,L"BUTTON",kon::tr(L"Avisar al abrir",L"Notify on open"),
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,0,0,0,0,hwnd_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(update_dialog_detail::kNotifyCheck)),instance,nullptr);
    if(!version_||!status_||!summary_label_||!summary_||!size_||!notes_||!footer_||!footnote_||!progress_
       ||!search_||!install_||!later_||!skip_||!notify_)return false;
    SendMessageW(version_,WM_SETFONT,reinterpret_cast<WPARAM>(bold_),TRUE);
    SendMessageW(status_,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    SendMessageW(summary_label_,WM_SETFONT,reinterpret_cast<WPARAM>(small_),TRUE);
    SendMessageW(summary_,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    SendMessageW(size_,WM_SETFONT,reinterpret_cast<WPARAM>(small_),TRUE);
    SendMessageW(notes_,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    SendMessageW(footer_,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    SendMessageW(footnote_,WM_SETFONT,reinterpret_cast<WPARAM>(small_),TRUE);
    SendMessageW(notify_,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    for(HWND button:{search_,install_,later_,skip_})SendMessageW(button,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    SendMessageW(notes_,EM_SETLIMITTEXT,0,0);
    SendMessageW(notes_,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(scale(6),scale(6)));
    SendMessageW(progress_,PBM_SETRANGE32,0,1000);
    const auto updates=read_port_setting(root_/L"config"/L"settings.ini",update_dialog_detail::kUpdatesKey);
    SendMessageW(notify_,BM_SETCHECK,(updates.value_or("1")!="0")?BST_CHECKED:BST_UNCHECKED,0);
    update_version_label();
    layout_controls();
    update_controls();
    return true;
}

inline void UpdateDialog::layout_controls(){
    const int margin=scale(16),inner=scale(660)-2*margin;
    int y=scale(12);
    MoveWindow(version_,margin,y,inner,scale(26),TRUE);y+=scale(28);
    MoveWindow(status_,margin,y,inner,scale(44),TRUE);y+=scale(48);
    const int progress_y=scale(560)-scale(134);
    const int content_bottom=progress_y-scale(10);
    ShowWindow(summary_label_,show_summary_?SW_SHOW:SW_HIDE);
    ShowWindow(summary_,show_summary_?SW_SHOW:SW_HIDE);
    ShowWindow(size_,show_size_?SW_SHOW:SW_HIDE);
    if(show_summary_){
        MoveWindow(summary_label_,margin,y,inner,scale(18),TRUE);y+=scale(20);
        const int summary_h=std::clamp(summary_height_px_+scale(4),scale(32),scale(180));
        MoveWindow(summary_,margin,y,inner,summary_h,TRUE);y+=summary_h+scale(10);
    }
    if(show_size_){MoveWindow(size_,margin,y,inner,scale(20),TRUE);y+=scale(24);}
    MoveWindow(notes_,margin,y,inner,std::max(scale(70),content_bottom-y),TRUE);
    const int footnote_y=scale(560)-scale(118);
    MoveWindow(footnote_,margin,footnote_y,inner,scale(32),TRUE);
    const int progress=scale(560)-scale(134);
    MoveWindow(progress_,margin,progress,inner,scale(8),TRUE);
    const int notify_y=scale(560)-scale(80);
    MoveWindow(notify_,margin,notify_y,scale(260),scale(24),TRUE);
    layout_buttons();
}

inline void UpdateDialog::layout_buttons(){
    const int margin=scale(16);
    const int y=scale(560)-scale(44);
    const bool show_search=!update_available_ && !installing_ && !finished_;
    const bool show_update=update_available_;
    ShowWindow(search_,show_search?SW_SHOW:SW_HIDE);
    ShowWindow(install_,show_update?SW_SHOW:SW_HIDE);
    ShowWindow(skip_,show_update?SW_SHOW:SW_HIDE);
    int x=margin;
    auto place=[&](HWND button,int width){
        MoveWindow(button,x,y,scale(width),scale(34),TRUE);
        x+=scale(width)+scale(8);
    };
    if(show_search)place(search_,190);
    if(show_update){place(install_,130);place(skip_,170);}
    MoveWindow(later_,scale(660)-margin-scale(116),y,scale(116),scale(34),TRUE);
}

inline void UpdateDialog::set_status(const std::wstring& text){
    if(status_)SetWindowTextW(status_,update_dialog_detail::windows_lines(text).c_str());
}
inline void UpdateDialog::set_notes(const std::wstring& text){
    if(notes_)SetWindowTextW(notes_,update_dialog_detail::windows_lines(text).c_str());
    if(notes_)SendMessageW(notes_,EM_SETSEL,0,0);
}
inline void UpdateDialog::set_marquee(bool on){
    if(!progress_)return;
    LONG_PTR style=GetWindowLongPtrW(progress_,GWL_STYLE);
    if(on)style|=PBS_MARQUEE;
    else style&=~LONG_PTR(PBS_MARQUEE);
    SetWindowLongPtrW(progress_,GWL_STYLE,style);
    ShowWindow(progress_,SW_SHOW);
    SendMessageW(progress_,PBM_SETMARQUEE,on?TRUE:FALSE,on?24:0);
}
inline void UpdateDialog::set_progress(std::uint64_t done,std::uint64_t total){
    if(!progress_)return;
    if(!total){set_marquee(true);return;}
    LONG_PTR style=GetWindowLongPtrW(progress_,GWL_STYLE);
    if(style&PBS_MARQUEE){
        SendMessageW(progress_,PBM_SETMARQUEE,FALSE,0);
        SetWindowLongPtrW(progress_,GWL_STYLE,style&~LONG_PTR(PBS_MARQUEE));
    }
    ShowWindow(progress_,SW_SHOW);
    const int position=total?int((done*1000)/total):0;
    SendMessageW(progress_,PBM_SETPOS,position,0);
}
inline void UpdateDialog::update_version_label(){
    if(!version_)return;
    std::wstring text=std::wstring(kon::tr(L"Versión instalada: ",L"Installed version: "))+KON_VERSION_WIDE;
    if(update_available_ && release_ && !release_->tag.empty())
        text+=std::wstring(kon::tr(L"   ·   Nueva versión: ",L"   ·   New version: "))+win_ui::utf8_to_wide(release_->tag);
    SetWindowTextW(version_,text.c_str());
}
inline void UpdateDialog::set_window_title(bool new_version){
    if(!hwnd_)return;
    const std::wstring title=new_version
        ? std::wstring(kon::tr(L"Nueva versión - K-On! Houkago Live!! Recompiled",L"New version - K-On! Houkago Live!! Recompiled"))
        : std::wstring(kon::tr(L"Actualizaciones - K-On! Houkago Live!! Recompiled",L"Updates - K-On! Houkago Live!! Recompiled"));
    SetWindowTextW(hwnd_,title.c_str());
}
inline void UpdateDialog::update_controls(){
    const bool can_act=!busy_&&!finished_;
    EnableWindow(search_,can_act&&!update_available_);
    EnableWindow(install_,can_act&&update_available_&&release_.has_value());
    EnableWindow(skip_,can_act&&update_available_&&release_.has_value()&&!installing_);
    EnableWindow(later_,!installing_&&!finished_);
    EnableWindow(notify_,!installing_&&!finished_);
    layout_buttons();
}

inline void UpdateDialog::start_search(){
    if(busy_||installing_)return;
    if(search_thread_.joinable())search_thread_.join();
    if(install_thread_.joinable())install_thread_.join();
    busy_=true;update_available_=false;release_.reset();last_download_chunk_=~std::uint64_t(0);
    show_summary_=false;show_size_=false;summary_height_px_=0;
    update_version_label();
    set_window_title(false);
    set_status(kon::tr(L"Buscando actualizaciones…",L"Checking for updates…"));
    set_notes(kon::tr(L"Comprobando si hay una versión nueva en GitHub. Si no hay conexión, el juego se abre igualmente.",
                      L"Checking GitHub for a new version. Without a connection, the game still opens."));
    set_marquee(true);
    layout_controls();
    update_controls();
    search_thread_=std::thread([window=hwnd_,shared=shared_]{update_dialog_detail::search_worker(window,shared);});
}

inline void UpdateDialog::start_install(){
    if(busy_||!release_||!update_available_||finished_)return;
    if(install_thread_.joinable())install_thread_.join();
    auto info=*release_;
    busy_=true;installing_=true;auto_install_done_=true;last_download_chunk_=~std::uint64_t(0);
    set_status(std::wstring(kon::tr(L"Descargando ",L"Downloading "))+win_ui::utf8_to_wide(info.tag)+L"…");
    set_marquee(true);
    update_controls();
    install_thread_=std::thread([root=root_,info=std::move(info),window=hwnd_,shared=shared_]{
        update_dialog_detail::install_worker(root,std::move(info),window,shared);
    });
}

inline void UpdateDialog::maybe_auto_install(){
    if(auto_install_ && !auto_install_done_ && update_available_ && release_ && !busy_){
        auto_install_done_=true;
        start_install();
    }
}

inline void UpdateDialog::apply_release(const ReleaseInfo& release){
    release_=release;
    const auto latest=Version::parse(release.tag),current=Version::parse(KON_VERSION_STRING);
    if(latest && current && *current<*latest){
        update_available_=true;
        set_window_title(true);
        const auto notes=release_notes::parse(release.notes,ui_language());
        const std::wstring summary=win_ui::display_text(win_ui::utf8_to_wide(notes.summary),2000);
        const std::wstring detail=win_ui::display_text(notes.detail.empty()
            ? std::wstring(kon::tr(L"Esta versión no incluye notas.",L"This release has no notes."))
            : win_ui::utf8_to_wide(notes.detail),2000000);
        if(!summary.empty()){
            SetWindowTextW(summary_,summary.c_str());show_summary_=true;
            int measured=0;
            if(HDC dc=GetDC(hwnd_)){
                const HGDIOBJ old=SelectObject(dc,font_);
                RECT rect{0,0,scale(660)-2*scale(16),0};
                DrawTextW(dc,summary.c_str(),-1,&rect,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
                measured=rect.bottom-rect.top;
                SelectObject(dc,old);ReleaseDC(hwnd_,dc);
            }
            summary_height_px_=measured;
        }
        else{SetWindowTextW(summary_,L"");show_summary_=false;summary_height_px_=0;}
        const auto size_text=update_dialog_detail::download_size_text(release);
        SetWindowTextW(size_,size_text.c_str());
        show_size_=!size_text.empty();
        set_status(kon::tr(L"Hay una versión nueva disponible.",L"A new version is available."));
        set_notes(detail);
        update_version_label();
        if(progress_)ShowWindow(progress_,SW_HIDE);
    }else{
        update_available_=false;
        show_summary_=false;show_size_=false;summary_height_px_=0;
        set_window_title(false);
        if(!latest)set_status(std::wstring(kon::tr(L"No se pudo leer la versión publicada (",L"Could not read the published version ("))+win_ui::utf8_to_wide(release.tag)+L").");
        else if(current && *latest<*current)set_status(std::wstring(kon::tr(L"Tu versión (",L"Your version ("))+KON_VERSION_WIDE+kon::tr(L") es más reciente que la publicada (",L") is newer than the published one (")+win_ui::utf8_to_wide(release.tag)+L").");
        else set_status(std::wstring(kon::tr(L"Tienes la última versión (",L"You have the latest version ("))+win_ui::utf8_to_wide(release.tag)+L").");
        set_notes(kon::tr(L"No hay novedades que instalar.\n\nTus partidas y ajustes se conservan.",
                          L"No updates to install.\n\nYour saves and settings are kept."));
        if(progress_)ShowWindow(progress_,SW_HIDE);
        update_version_label();
    }
    layout_controls();
    update_controls();
    maybe_auto_install();
}

inline void UpdateDialog::on_search_result(update_dialog_detail::SearchOutcome& outcome){
    busy_=false;
    set_marquee(false);
    if(outcome.release){
        apply_release(*outcome.release);
        return;
    }
    update_available_=false;
    show_summary_=false;show_size_=false;summary_height_px_=0;
    set_window_title(false);
    if(!outcome.error.empty())set_status(std::wstring(kon::tr(L"Error al buscar actualizaciones:\n",L"Error checking for updates:\n"))+outcome.error);
    else set_status(kon::tr(L"No se pudo comprobar si hay actualizaciones.",L"Could not check for updates."));
    set_notes(kon::tr(L"Puedes seguir jugando con la versión instalada. Vuelve a intentarlo cuando tengas conexión.\n\nTus partidas y ajustes se conservan.",
                      L"You can keep playing with the installed version. Try again when you have a connection.\n\nYour saves and settings are kept."));
    if(progress_)ShowWindow(progress_,SW_HIDE);
    layout_controls();
    update_controls();
}

inline void UpdateDialog::on_progress(const update_dialog_detail::ProgressMessage& progress){
    if(!installing_)return;
    switch(progress.phase){
        case InstallPhase::Downloading:{
            const auto chunk=progress.done>>10;
            if(chunk!=last_download_chunk_){
                last_download_chunk_=chunk;
                const auto size_text=[](std::uint64_t bytes){
                    if(bytes>=(1u<<20))return std::to_wstring(bytes>>20)+L" MB";
                    return std::to_wstring((bytes+1023)>>10)+L" KB";
                };
                std::wstring text=std::wstring(kon::tr(L"Descargando ",L"Downloading "))+win_ui::utf8_to_wide(release_?release_->tag:std::string())+L"…";
                if(progress.total)text+=L"  "+size_text(progress.done)+kon::tr(L" de ",L" of ")+size_text(progress.total);
                else if(progress.done)text+=L"  "+size_text(progress.done);
                set_status(text);
            }
            set_progress(progress.done,progress.total);
            break;
        }
        case InstallPhase::Extracting:
            set_status(kon::tr(L"Descomprimiendo la actualización…",L"Extracting the update…"));
            set_marquee(true);
            break;
        case InstallPhase::Installing:
            set_status(std::wstring(kon::tr(L"Instalando ",L"Installing "))+win_ui::utf8_to_wide(release_?release_->tag:std::string())+L"…");
            if(progress.total)set_progress(progress.done,progress.total);
            else set_marquee(true);
            break;
        case InstallPhase::Done:
            set_progress(1,1);
            break;
    }
}

inline void UpdateDialog::on_install_result(update_dialog_detail::InstallOutcome& outcome){
    busy_=false;installing_=false;
    set_marquee(false);
    show_summary_=false;show_size_=false;
    if(outcome.ok){
        set_status(kon::tr(L"Actualización instalada. Reiniciando el lanzador…",L"Update installed. Restarting the launcher…"));
        set_notes(kon::tr(L"La nueva versión se abrirá ahora.\n\nTus partidas y ajustes se conservan.",
                          L"The new version will open now.\n\nYour saves and settings are kept."));
        result_=UpdateDialogResult{UpdateDialogResult::Action::Installed,release_?release_->tag:std::string()};
        finished_=true;
        set_progress(1,1);
        layout_controls();
        update_controls();
        SetTimer(hwnd_,1,1200,nullptr);
    }else{
        set_status(std::wstring(kon::tr(L"Error al instalar la actualización:\n",L"Error installing the update:\n"))
            +(outcome.error.empty()?std::wstring(kon::tr(L"No se pudo completar.",L"Could not complete.")):outcome.error));
        const bool partial=outcome.partial;
        if(partial)set_notes(kon::tr(L"La actualización no terminó y pueden haberse modificado archivos. Conserva recomp_cache/actualizacion/previous y vuelve a intentarlo.\n\nTus partidas y ajustes se conservan.",
                                     L"The update did not finish and files may have changed. Keep recomp_cache/actualizacion/previous and try again.\n\nYour saves and settings are kept."));
        else set_notes(kon::tr(L"No se ha cambiado nada. Comprueba la conexión y el espacio libre en el disco, y vuelve a intentarlo.\n\nTus partidas y ajustes se conservan.",
                               L"Nothing was changed. Check your connection and free disk space, then try again.\n\nYour saves and settings are kept."));
        if(progress_)ShowWindow(progress_,SW_HIDE);
        layout_controls();
        update_controls();
    }
}

inline void UpdateDialog::close_later(){
    if(installing_){
        set_status(kon::tr(L"Instalando la actualización. Espera a que termine…",L"Installing the update. Wait for it to finish…"));
        return;
    }
    if(!result_)result_=UpdateDialogResult{UpdateDialogResult::Action::Later,release_?release_->tag:std::string()};
    DestroyWindow(hwnd_);
}

inline void UpdateDialog::drain_messages(){
    MSG message{};
    while(PeekMessageW(&message,hwnd_,update_dialog_detail::kSearchMessage,update_dialog_detail::kInstallResult,PM_REMOVE)){
        if(message.message==update_dialog_detail::kInstallProgress)delete reinterpret_cast<update_dialog_detail::ProgressMessage*>(message.lParam);
        else if(message.message==update_dialog_detail::kSearchMessage)delete reinterpret_cast<update_dialog_detail::SearchOutcome*>(message.lParam);
        else if(message.message==update_dialog_detail::kInstallResult)delete reinterpret_cast<update_dialog_detail::InstallOutcome*>(message.lParam);
    }
}

inline std::optional<UpdateDialogResult> UpdateDialog::run(){
    INITCOMMONCONTROLSEX common{sizeof common,ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&common);
    WNDCLASSEXW window_class{sizeof window_class};
    window_class.style=CS_HREDRAW|CS_VREDRAW;
    window_class.lpfnWndProc=&UpdateDialog::window_proc;
    window_class.hInstance=GetModuleHandleW(nullptr);
    window_class.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    window_class.hIcon=LoadIconW(window_class.hInstance,MAKEINTRESOURCEW(1));
    if(!window_class.hIcon)window_class.hIcon=LoadIconW(nullptr,MAKEINTRESOURCEW(32512));
    window_class.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
    window_class.lpszClassName=L"KOnUpdateDialog";
    RegisterClassExW(&window_class);
    const DWORD ex_style=WS_EX_CONTROLPARENT|(owner_?0u:WS_EX_APPWINDOW);
    RECT rect{0,0,scale(660),scale(560)};
    AdjustWindowRectEx(&rect,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,FALSE,ex_style);
    const int width=rect.right-rect.left,height=rect.bottom-rect.top;
    const int x=std::max(0,(GetSystemMetrics(SM_CXSCREEN)-width)/2);
    const int y=std::max(0,(GetSystemMetrics(SM_CYSCREEN)-height)/2);
    hwnd_=CreateWindowExW(ex_style,L"KOnUpdateDialog",
        kon::tr(L"Actualizaciones - K-On! Houkago Live!! Recompiled",L"Updates - K-On! Houkago Live!! Recompiled"),
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,x,y,width,height,
        owner_,nullptr,window_class.hInstance,this);
    if(!hwnd_)return std::nullopt;
    win_ui::OwnerGuard owner_guard(owner_);
    ShowWindow(hwnd_,SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    UpdateWindow(hwnd_);
    if(initial_)apply_release(*initial_);
    else start_search();
    MSG message{};
    while(!closed_){
        const BOOL gm=GetMessageW(&message,nullptr,0,0);
        if(gm<=0){
            if(hwnd_ && IsWindow(hwnd_))DestroyWindow(hwnd_);
            if(gm==0)PostQuitMessage(int(message.wParam));
            break;
        }
        if(!hwnd_ || !IsDialogMessageW(hwnd_,&message)){
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return result_;
}

inline std::optional<UpdateDialogResult> run_update_dialog(const std::filesystem::path& root,
        std::optional<ReleaseInfo> initial,bool auto_install,HWND owner=nullptr){
    UpdateDialog dialog(root,std::move(initial),auto_install,owner);
    return dialog.run();
}
}  // namespace kon
