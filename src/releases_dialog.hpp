#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "native_update.hpp"
#include "release_notes.hpp"
#include "ui_text.hpp"
#include "win_dialog_util.hpp"
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
// "Novedades y versiones": release board of the launcher. Fetches the public
// GitHub releases in a worker thread (newest first, drafts excluded), shows
// each date and its notes in the interface language, marks the installed
// version, and falls back to the local cache under recomp_cache/ when there
// is no connection. Response text is untrusted data shown as plain text in a
// list/edit control: it is never interpreted as code or opened as a link.
namespace kon {
namespace releases_dialog_detail {
constexpr int kRefreshButton=1001;
constexpr int kCloseButton=1002;
constexpr int kListBox=1003;
constexpr UINT kListLoaded=WM_APP+81;
inline constexpr std::size_t kMaxDisplayChars=200000;
inline constexpr std::size_t kMaxListItems=250;
struct SharedState {
    std::mutex mutex;
    bool alive=true;
};
struct Payload {
    ReleaseList list;
};
inline bool post(HWND window,const std::shared_ptr<SharedState>& shared,UINT message,LPARAM lparam){
    std::lock_guard<std::mutex> lock(shared->mutex);
    if(!shared->alive || !window || !IsWindow(window))return false;
    return PostMessageW(window,message,0,lparam)!=0;
}
inline void fetch_worker(std::filesystem::path root,HWND window,const std::shared_ptr<SharedState>& shared){
    auto* payload=new Payload;
    payload->list=fetch_release_list(root,8000);
    if(!post(window,shared,kListLoaded,reinterpret_cast<LPARAM>(payload)))delete payload;
}
inline bool installed_tag(std::string_view tag){
    const auto a=Version::parse(std::string(tag)),b=Version::parse(KON_VERSION_STRING);
    if(a && b)return *a==*b;
    return tag==KON_VERSION_STRING;
}
inline std::wstring release_date(const ReleaseInfo& release){
    const auto& text=release.published_at;
    if(text.size()>=10 && text[4]=='-' && text[7]=='-'){
        bool digits=true;
        for(std::size_t i=0;i<10;++i)if(i!=4 && i!=7 && (text[i]<'0' || text[i]>'9')){digits=false;break;}
        if(digits)return win_ui::utf8_to_wide(text.substr(0,10));
    }
    return win_ui::utf8_to_wide(text.substr(0,std::min<std::size_t>(text.size(),24)));
}
} // namespace releases_dialog_detail

class ReleasesDialog {
public:
    ReleasesDialog(std::filesystem::path root,HWND owner)
        :root_(std::move(root)),owner_(owner),shared_(std::make_shared<releases_dialog_detail::SharedState>()){
        dpi_=win_ui::screen_dpi();
    }
    ~ReleasesDialog(){
        {
            std::lock_guard<std::mutex> lock(shared_->mutex);
            shared_->alive=false;
        }
        if(hwnd_ && IsWindow(hwnd_))DestroyWindow(hwnd_);
        if(worker_.joinable())worker_.detach();
        if(title_font_)DeleteObject(title_font_);
        if(body_font_)DeleteObject(body_font_);
        if(small_font_)DeleteObject(small_font_);
    }
    ReleasesDialog(const ReleasesDialog&)=delete;
    ReleasesDialog& operator=(const ReleasesDialog&)=delete;

    void run();

private:
    int sc(int value)const{return MulDiv(value,dpi_,96);}
    bool create_controls();
    void layout_controls();
    void start_load();
    void on_loaded(releases_dialog_detail::Payload& payload);
    void fill_list();
    void update_detail();
    void update_status(const std::wstring& text);
    void drain_messages();
    static LRESULT CALLBACK window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam);

    std::filesystem::path root_;
    HWND owner_=nullptr;
    HWND hwnd_=nullptr;
    HWND title_=nullptr,installed_=nullptr,status_=nullptr,list_=nullptr,detail_=nullptr,refresh_=nullptr,close_=nullptr;
    HFONT title_font_=nullptr,body_font_=nullptr,small_font_=nullptr;
    int dpi_=96;
    std::vector<ReleaseInfo> releases_;
    bool loading_=false,closed_=false;
    std::shared_ptr<releases_dialog_detail::SharedState> shared_;
    std::thread worker_;
};

inline LRESULT CALLBACK ReleasesDialog::window_proc(HWND hwnd,UINT message,WPARAM wparam,LPARAM lparam){
    auto* self=reinterpret_cast<ReleasesDialog*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    switch(message){
        case WM_NCCREATE:{
            auto* create=reinterpret_cast<CREATESTRUCTW*>(lparam);
            self=static_cast<ReleasesDialog*>(create->lpCreateParams);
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
                case releases_dialog_detail::kRefreshButton:
                    self->start_load();
                    return 0;
                case releases_dialog_detail::kCloseButton:
                case IDCANCEL:
                case IDOK:
                    DestroyWindow(hwnd);
                    return 0;
                case releases_dialog_detail::kListBox:
                    if(HIWORD(wparam)==LBN_SELCHANGE)self->update_detail();
                    return 0;
            }
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_KEYDOWN:
            if(wparam==VK_ESCAPE){DestroyWindow(hwnd);return 0;}
            break;
        case releases_dialog_detail::kListLoaded:
            if(self){
                std::unique_ptr<releases_dialog_detail::Payload> payload(
                    reinterpret_cast<releases_dialog_detail::Payload*>(lparam));
                self->on_loaded(*payload);
            }
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT:{
            if(self){
                auto* dc=reinterpret_cast<HDC>(wparam);
                SetBkMode(dc,TRANSPARENT);
                const auto control=reinterpret_cast<HWND>(lparam);
                if(control==self->status_ || control==self->installed_)SetTextColor(dc,GetSysColor(COLOR_GRAYTEXT));
                else SetTextColor(dc,RGB(43,43,43));
                if(control==self->detail_ || control==self->list_){
                    SetBkColor(dc,RGB(255,255,255));
                    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
                }
                SetBkColor(dc,GetSysColor(COLOR_BTNFACE));
                return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
            }
            break;
        }
        case WM_DESTROY:
            if(self){
                {
                    std::lock_guard<std::mutex> lock(self->shared_->mutex);
                    self->shared_->alive=false;
                }
                self->drain_messages();
                self->closed_=true;
            }
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,0);
            if(self)self->hwnd_=nullptr;
            break;
    }
    return DefWindowProcW(hwnd,message,wparam,lparam);
}

inline bool ReleasesDialog::create_controls(){
    title_font_=win_ui::make_font(dpi_,15,FW_BOLD);
    body_font_=win_ui::make_font(dpi_,10,FW_NORMAL);
    small_font_=win_ui::make_font(dpi_,9,FW_NORMAL);
    const auto instance=GetModuleHandleW(nullptr);
    auto make_static=[&](const wchar_t* text){
        return CreateWindowExW(0,L"STATIC",text,WS_CHILD|WS_VISIBLE|SS_LEFT|SS_NOPREFIX,
            0,0,0,0,hwnd_,nullptr,instance,nullptr);
    };
    title_=make_static(kon::tr(L"Novedades y versiones",L"What's new and releases"));
    installed_=make_static(L"");
    status_=make_static(kon::tr(L"Buscando versiones publicadas en GitHub…",L"Fetching releases from GitHub…"));
    list_=CreateWindowExW(WS_EX_CLIENTEDGE,L"LISTBOX",L"",
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,
        0,0,0,0,hwnd_,reinterpret_cast<HMENU>(static_cast<INT_PTR>(releases_dialog_detail::kListBox)),instance,nullptr);
    detail_=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,
        0,0,0,0,hwnd_,nullptr,instance,nullptr);
    refresh_=CreateWindowExW(0,L"BUTTON",kon::tr(L"Actualizar lista",L"Refresh list"),
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,0,0,0,0,hwnd_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(releases_dialog_detail::kRefreshButton)),instance,nullptr);
    close_=CreateWindowExW(0,L"BUTTON",kon::tr(L"Cerrar",L"Close"),
        WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,0,0,0,0,hwnd_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(releases_dialog_detail::kCloseButton)),instance,nullptr);
    if(!title_||!installed_||!status_||!list_||!detail_||!refresh_||!close_)return false;
    SendMessageW(title_,WM_SETFONT,reinterpret_cast<WPARAM>(title_font_),TRUE);
    SendMessageW(installed_,WM_SETFONT,reinterpret_cast<WPARAM>(small_font_),TRUE);
    SendMessageW(status_,WM_SETFONT,reinterpret_cast<WPARAM>(small_font_),TRUE);
    SendMessageW(list_,WM_SETFONT,reinterpret_cast<WPARAM>(small_font_),TRUE);
    SendMessageW(detail_,WM_SETFONT,reinterpret_cast<WPARAM>(body_font_),TRUE);
    SendMessageW(refresh_,WM_SETFONT,reinterpret_cast<WPARAM>(body_font_),TRUE);
    SendMessageW(close_,WM_SETFONT,reinterpret_cast<WPARAM>(body_font_),TRUE);
    SendMessageW(detail_,EM_SETLIMITTEXT,0,0);
    const std::wstring installed=std::wstring(kon::tr(L"Versión instalada: ",L"Installed version: "))+KON_VERSION_WIDE;
    SetWindowTextW(installed_,installed.c_str());
    layout_controls();
    return true;
}

inline void ReleasesDialog::layout_controls(){
    const int client_w=sc(760),client_h=sc(580),margin=sc(16),inner=client_w-2*margin;
    MoveWindow(title_,margin,sc(12),inner,sc(28),TRUE);
    MoveWindow(installed_,margin,sc(42),inner,sc(20),TRUE);
    MoveWindow(status_,margin,sc(64),inner,sc(34),TRUE);
    const int top=sc(104);
    const int bottom=client_h-sc(62);
    const int list_w=sc(280);
    MoveWindow(list_,margin,top,list_w,bottom-top,TRUE);
    MoveWindow(detail_,margin+list_w+sc(10),top,inner-list_w-sc(10),bottom-top,TRUE);
    const int button_y=client_h-sc(50);
    MoveWindow(refresh_,margin,button_y,sc(160),sc(34),TRUE);
    MoveWindow(close_,client_w-margin-sc(120),button_y,sc(120),sc(34),TRUE);
}

inline void ReleasesDialog::update_status(const std::wstring& text){
    if(status_)SetWindowTextW(status_,text.c_str());
}

inline void ReleasesDialog::start_load(){
    if(loading_||closed_)return;
    loading_=true;
    EnableWindow(refresh_,FALSE);
    bool showing_cache=false;
    if(releases_.empty()){
        auto cached=load_release_cache(root_);
        if(!cached.empty()){
            releases_=std::move(cached);
            if(releases_.size()>releases_dialog_detail::kMaxListItems)releases_.resize(releases_dialog_detail::kMaxListItems);
            fill_list();
            update_detail();
            showing_cache=true;
        }
    }
    update_status(showing_cache
        ? kon::tr(L"Mostrando la copia guardada mientras se buscan versiones en GitHub…",
                  L"Showing the saved copy while checking GitHub for releases…")
        : kon::tr(L"Buscando versiones publicadas en GitHub…",L"Fetching releases from GitHub…"));
    if(worker_.joinable())worker_.detach();
    worker_=std::thread([root=root_,window=hwnd_,shared=shared_]{releases_dialog_detail::fetch_worker(root,window,shared);});
}

inline void ReleasesDialog::on_loaded(releases_dialog_detail::Payload& payload){
    loading_=false;
    EnableWindow(refresh_,TRUE);
    const auto& list=payload.list;
    if(!list.ok){
        releases_.clear();
        SendMessageW(list_,LB_RESETCONTENT,0,0);
        SetWindowTextW(detail_,L"");
        update_status(kon::tr(
            L"No hay conexión y todavía no hay una copia guardada de las versiones. Conéctate a Internet y pulsa «Actualizar lista».",
            L"No connection and no saved copy of the releases yet. Connect to the internet and click \"Refresh list\"."));
        return;
    }
    releases_=list.releases;
    if(releases_.size()>releases_dialog_detail::kMaxListItems)releases_.resize(releases_dialog_detail::kMaxListItems);
    fill_list();
    if(releases_.empty()){
        update_status(kon::tr(L"Todavía no hay versiones publicadas.",L"No published releases yet."));
    }else if(list.from_cache){
        update_status(kon::tr(L"Sin conexión: mostrando la copia guardada en el equipo.",
                              L"Offline: showing the copy saved on this computer."));
    }else{
        update_status(kon::tr(L"Versiones publicadas en GitHub, de la más nueva a la más antigua.",
                              L"Releases published on GitHub, newest first."));
    }
    update_detail();
}

inline void ReleasesDialog::fill_list(){
    SendMessageW(list_,LB_RESETCONTENT,0,0);
    int selected=-1;
    for(std::size_t i=0;i<releases_.size();++i){
        const auto& release=releases_[i];
        const bool installed=releases_dialog_detail::installed_tag(release.tag);
        std::wstring label;
        if(installed)label+=L"\u2713 ";
        label+=win_ui::utf8_to_wide(release.tag);
        const auto date=releases_dialog_detail::release_date(release);
        if(!date.empty())label+=L"  \u00B7  "+date;
        if(installed)label+=L"  \u00B7  "+std::wstring(kon::tr(L"Instalada",L"Installed"));
        const auto item=win_ui::display_text(label,200);
        SendMessageW(list_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.c_str()));
        if(installed && selected<0)selected=int(i);
    }
    if(selected<0 && !releases_.empty())selected=0;
    SendMessageW(list_,LB_SETCURSEL,WPARAM(selected),0);
}

inline void ReleasesDialog::update_detail(){
    if(!detail_)return;
    const auto selected=SendMessageW(list_,LB_GETCURSEL,0,0);
    if(selected==LB_ERR || selected<0 || std::size_t(selected)>=releases_.size()){
        SetWindowTextW(detail_,L"");
        return;
    }
    const auto& release=releases_[std::size_t(selected)];
    std::wstring text=win_ui::utf8_to_wide(release.tag);
    const auto date=releases_dialog_detail::release_date(release);
    if(!date.empty())text+=L"  \u00B7  "+date;
    if(releases_dialog_detail::installed_tag(release.tag))text+=L"  \u00B7  "+std::wstring(kon::tr(L"Instalada",L"Installed"));
    text+=L"\r\n\r\n";
    const auto notes=release_notes::parse(release.notes,ui_language());
    if(notes.detail.empty())text+=kon::tr(L"(Esta versión no incluye notas.)",L"(This release has no notes.)");
    else text+=win_ui::utf8_to_wide(notes.detail);
    text=win_ui::display_text(text,releases_dialog_detail::kMaxDisplayChars);
    SetWindowTextW(detail_,text.c_str());
    SendMessageW(detail_,EM_SETSEL,0,0);
}

inline void ReleasesDialog::drain_messages(){
    MSG message{};
    while(PeekMessageW(&message,hwnd_,releases_dialog_detail::kListLoaded,releases_dialog_detail::kListLoaded,PM_REMOVE))
        delete reinterpret_cast<releases_dialog_detail::Payload*>(message.lParam);
}

inline void ReleasesDialog::run(){
    const int client_w=sc(760),client_h=sc(580);
    WNDCLASSEXW window_class{sizeof window_class};
    window_class.style=CS_HREDRAW|CS_VREDRAW;
    window_class.lpfnWndProc=&ReleasesDialog::window_proc;
    window_class.hInstance=GetModuleHandleW(nullptr);
    window_class.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    window_class.hIcon=LoadIconW(window_class.hInstance,MAKEINTRESOURCEW(1));
    if(!window_class.hIcon)window_class.hIcon=LoadIconW(nullptr,MAKEINTRESOURCEW(32512));
    window_class.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);
    window_class.lpszClassName=L"KOnReleasesDialog";
    RegisterClassExW(&window_class);
    const DWORD ex_style=WS_EX_CONTROLPARENT|(owner_?0u:WS_EX_APPWINDOW);
    RECT rect{0,0,client_w,client_h};
    AdjustWindowRectEx(&rect,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,FALSE,ex_style);
    const int width=rect.right-rect.left,height=rect.bottom-rect.top;
    const int x=std::max(0,(GetSystemMetrics(SM_CXSCREEN)-width)/2);
    const int y=std::max(0,(GetSystemMetrics(SM_CYSCREEN)-height)/2);
    hwnd_=CreateWindowExW(ex_style,L"KOnReleasesDialog",
        kon::tr(L"Novedades y versiones - K-On! Houkago Live!! Recompiled",L"What's new and releases - K-On! Houkago Live!! Recompiled"),
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,x,y,width,height,
        owner_,nullptr,window_class.hInstance,this);
    if(!hwnd_)return;
    win_ui::OwnerGuard guard(owner_);
    ShowWindow(hwnd_,SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    UpdateWindow(hwnd_);
    SetFocus(list_);
    start_load();
    MSG message{};
    while(IsWindow(hwnd_) && !closed_){
        const BOOL got=GetMessageW(&message,nullptr,0,0);
        if(got<=0){
            if(got==0)PostQuitMessage(int(message.wParam));
            break;
        }
        if(message.message==WM_KEYDOWN && message.wParam==VK_ESCAPE && message.hwnd==hwnd_){
            DestroyWindow(hwnd_);
            break;
        }
        if(!IsDialogMessageW(hwnd_,&message)){
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}

inline void run_releases_dialog(const std::filesystem::path& root,HWND owner=nullptr){
    ReleasesDialog dialog(root,owner);
    dialog.run();
}
} // namespace kon
