#include "apps/shell/wallpaper_session.h"
#include "platform/windows/wallpaper/asset_proxy.h"
#include "apps/shell/wallpaper_resource_monitor.h"
#include "platform/windows/text_util.h"
#include "platform/windows/shell_surface.h"
#include "core/wallpaper/library.h"
#include "core/wallpaper/web_url_policy.h"
#include "core/wallpaper/playback_preferences.h"
#include "platform/windows/local_settings_file_store.h"
#include "platform/windows/mpv_process_controller.h"
#include "platform/windows/folia_runtime_download.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include "platform/windows/wallpaper/download.h"
#include "platform/windows/wallpaper/media_server.h"
#include "platform/windows/wallpaper/static_image.h"
#include "platform/windows/wallpaper/system_wallpaper.h"
#include "platform/windows/wallpaper/web_wallpaper_controller.h"
#include "vendor/nlohmann/json.hpp"
#include <shobjidl.h>
#include <wtsapi32.h>
#include <dwmapi.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string_view>
#include <thread>
namespace sillune::shell {
bool detail::WallpaperDisplayCovered(const RECT& display,const std::vector<WallpaperCoverageWindow>& windows,
                                     bool desktopForeground) {
    if(desktopForeground)return false;
    for(const auto& window:windows) {
        if(window.shellOverlay)continue;
        const auto& bounds=window.bounds;
        if(bounds.left>display.left+2||bounds.top>display.top+2||
            bounds.right<display.right-2||bounds.bottom<display.bottom-2)continue;
        // A game may remain visible and unminimized behind Show Desktop. Once
        // the desktop above it is reached in Z order it cannot cover this screen.
        return !window.desktop;
    }
    return false;
}
namespace {
using Json=nlohmann::json;
using namespace platform::windows;
namespace net=platform::windows::wallpaper;
namespace fs=std::filesystem;
using Action=ui::WallpaperAction;
constexpr UINT NotifyMessage=WM_APP+111;
constexpr std::size_t MaxImportFiles=32;
struct ImportPathLess {
    bool operator()(const std::wstring& left,const std::wstring& right)const {
        return CompareStringOrdinal(left.data(),static_cast<int>(left.size()),
            right.data(),static_cast<int>(right.size()),TRUE)==CSTR_LESS_THAN;
    }
};
using sillune::text::Wide;
using sillune::text::Utf8;
std::string Kind(sillune::wallpaper::MediaKind value) {
    return value==sillune::wallpaper::MediaKind::Video?"video":
        value==sillune::wallpaper::MediaKind::Web?"web":"image";
}
std::string ChooseMedia(HWND owner) {
    IFileOpenDialog* dialog=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    const COMDLG_FILTERSPEC filters[]={
        {L"壁纸视频和图片",L"*.mp4;*.webm;*.mkv;*.mov;*.avi;*.jpg;*.jpeg;*.png;*.webp;*.bmp"}
    };
    dialog->SetOptions(FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT);
    dialog->SetFileTypes(1,filters);dialog->SetTitle(L"导入本地壁纸");
    std::string result;
    if(SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item=nullptr;
        if(SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=Utf8(path);CoTaskMemFree(path);}
            item->Release();
        }
    }
    dialog->Release();return result;
}
// A web wallpaper is imported as a folder, not as a single file. The folder
// must already contain index.html; Library::ImportWeb revalidates that.
std::string ChooseWebFolder(HWND owner) {
    IFileOpenDialog* dialog=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
    dialog->SetOptions(FOS_PICKFOLDERS|FOS_PATHMUSTEXIST|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT);
    dialog->SetTitle(L"导入网页壁纸文件夹（需包含 index.html）");
    std::string result;
    if(SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item=nullptr;
        if(SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=Utf8(path);CoTaskMemFree(path);}
            item->Release();
        }
    }
    dialog->Release();return result;
}
}
bool detail::WallpaperDisplayCoveredNative(const RECT& display) {
    const auto shell=GetShellWindow();
    DWORD shellPid=0;if(shell)GetWindowThreadProcessId(shell,&shellPid);
    struct Context {DWORD shellPid;RECT display;std::vector<detail::WallpaperCoverageWindow> windows;};
    Context context{shellPid,display,{}};
    EnumWindows([](HWND window,LPARAM data)->BOOL {
        auto& context=*reinterpret_cast<Context*>(data);
        if(!IsWindowVisible(window)||IsIconic(window))return TRUE;
        DWORD pid=0;GetWindowThreadProcessId(window,&pid);
        if(pid==GetCurrentProcessId())return TRUE;
        wchar_t name[128]{};GetClassNameW(window,name,128);
        const bool desktop=pid==context.shellPid&&(wcscmp(name,L"Progman")==0||wcscmp(name,L"WorkerW")==0);
        if(wcscmp(name,L"Shell_TrayWnd")==0||wcscmp(name,L"Shell_SecondaryTrayWnd")==0)return TRUE;
        const auto style=GetWindowLongPtrW(window,GWL_EXSTYLE);
        if(!desktop&&((style&(WS_EX_TOOLWINDOW|WS_EX_TRANSPARENT))||
            (GetWindow(window,GW_OWNER)&&!(style&WS_EX_APPWINDOW))))return TRUE;
        DWORD cloaked=0;DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));if(cloaked)return TRUE;
        RECT bounds{};if(!GetWindowRect(window,&bounds))return TRUE;
        // Query process identity only for windows that can cover this display.
        // Taskbar thumbnails, Start and search are transparent shell surfaces,
        // so they must not pause/recreate a video playing behind them.
        const auto& screen=context.display;
        const bool covers=bounds.left<=screen.left+2&&bounds.top<=screen.top+2&&
            bounds.right>=screen.right-2&&bounds.bottom>=screen.bottom-2;
        const bool overlay=!desktop&&covers&&platform::windows::shell_surface::ShellSurface(window);
        context.windows.push_back({bounds,desktop,overlay});
        return TRUE;
    },reinterpret_cast<LPARAM>(&context));
    // The Explorer desktop in front means the user has explicitly returned to
    // it, even when a borderless game leaves its WS_VISIBLE flag set behind it.
    bool desktopForeground=false;
    const auto foreground=GetAncestor(GetForegroundWindow(),GA_ROOT);
    if(foreground) {
        DWORD pid=0;GetWindowThreadProcessId(foreground,&pid);
        wchar_t name[128]{};GetClassNameW(foreground,name,128);
        RECT bounds{};
        desktopForeground=pid==shellPid&&(wcscmp(name,L"Progman")==0||wcscmp(name,L"WorkerW")==0)&&
            GetWindowRect(foreground,&bounds)&&bounds.left<=display.left+2&&bounds.top<=display.top+2&&
            bounds.right>=display.right-2&&bounds.bottom>=display.bottom-2;
    }
    return WallpaperDisplayCovered(display,context.windows,desktopForeground);
}
struct WallpaperSession::Impl {
    HINSTANCE instance;WallpaperSessionOptions options;Notify notify;
    HWND window=nullptr;HANDLE wake=nullptr,actorFinished=nullptr;HPOWERNOTIFY power=nullptr;
    std::thread actor,network;
    std::atomic<bool> stopping{false},cancel{false},work{false},locked{false},suspended{false},displayOff{false},rejected{false};
    std::atomic<std::uint64_t> resumeGeneration{0};
    std::atomic<std::uint64_t> gpuRefreshGeneration{0};
    std::atomic<bool> initializing{false};
    std::atomic<unsigned> pendingCommands{0};
    std::atomic<std::uint64_t> importCancellation{0};
    mutable std::mutex queueMutex,snapshotMutex;
    struct Job {std::uint64_t sequence;std::function<void()> run;};
    std::deque<Job> jobs,completions;
    struct BalancedRequest {
        std::mutex mutex;
        std::condition_variable ready;
        enum class Status {Queued,Running,Done};
        Status status=Status::Queued;
        bool result=false;
        const bool enabled;
        const std::chrono::steady_clock::time_point deadline=
            std::chrono::steady_clock::now()+std::chrono::seconds(2);
        explicit BalancedRequest(bool enabled):enabled(enabled){}
        void CancelPending() {
            std::lock_guard<std::mutex> lock(mutex);
            if(status==Status::Queued){status=Status::Done;ready.notify_all();}
        }
    };
    std::vector<std::shared_ptr<BalancedRequest>> balancedRequests;
    bool acceptingBalanced=false,balancedMode=false,balancedConfirmed=false;
    std::uint64_t nextJob=0,downloadGeneration=0;
    Json snapshot=Json::object(),pendingSnapshot=Json::object();
    Json latestProgress;
    bool notifyPending=false,fullNotification=false;
    std::unique_ptr<MpvProcessController> controller;
    std::unique_ptr<WebWallpaperController> webController;
    WallpaperMediaServer media;
    LocalSettingsFileStore files;
    sillune::wallpaper::PlaybackPreferencesStore preferencesStore{files};
    sillune::wallpaper::PlaybackPreferences preferences;
    sillune::wallpaper::Library library;
    sillune::wallpaper::CatalogCache catalogCache;
    std::vector<sillune::wallpaper::CatalogItem> catalog;
    std::vector<MpvDisplay> displays;
    std::map<std::uint64_t,std::string> errors;
    std::map<std::uint64_t,unsigned> retries;
    std::map<std::uint64_t,ULONGLONG> retryAfter;
    std::map<std::uint64_t,ULONGLONG> healthySince;
    std::map<std::uint64_t,ULONGLONG> systemPausedSince;
    std::map<std::uint64_t,ULONGLONG> lastPlayerRebuildAt;
    std::map<std::uint64_t,std::uint64_t> lastPlayerGpuGeneration;
    std::set<std::uint64_t> pendingGpuRefresh;
    std::set<std::uint64_t> parked;
    std::uint64_t observedResumeGeneration=0;
    // Right after sign-in Sillune can start before Explorer has a desktop to
    // attach to. Until this tick that case is retried every DesktopRetryMs and
    // does not count as one of the three retries for a failing player.
    ULONGLONG desktopWaitUntil=0;
    static constexpr ULONGLONG DesktopRetryMs=500,DesktopWaitMs=60000;
    static constexpr ULONGLONG RecoveryRetryMs=5000,RecoveryCooldownMs=30000,RecoveryHealthyMs=60000,ParkAfterMs=30000,
        ResumeCoalesceMs=3000;
    static constexpr std::uint64_t MpvSoftMemoryLimit=1024ull<<20,MpvHardMemoryLimit=2048ull<<20;
    static constexpr ULONGLONG HeartbeatMs=10*60*1000;
    ULONGLONG lastHeartbeat=0;
    std::unique_ptr<WallpaperResourceMonitor> resourceMonitor;
    Json frames;
    bool framesLoaded=false;
    std::map<std::uint64_t,std::uint64_t> lastPrivate;
    // Foreground observations renew this lease. A missed exit or a stalled
    // shell UI cannot leave playback parked indefinitely. The wallpaper actor
    // independently continues its normal per-display coverage checks.
    static constexpr ULONGLONG GameLeaseMs=8000;
    std::atomic<ULONGLONG> gameIdleUntil{0};
    bool GameIdle() const {return GetTickCount64()<gameIdleUntil.load();}

    bool Inactive()const{return locked.load()||suspended.load()||displayOff.load();}
    // The saved preference decides which controller owns a display: videos and
    // images use mpv (images are drawn in-process by the same controller), web
    // wallpapers use the shared WebView2 environment.
    bool IsWebWallpaper(std::uint64_t display)const{
        const auto pref=std::find_if(preferences.displays.begin(),preferences.displays.end(),
            [&](const auto& value){return value.display==display;});
        if(pref==preferences.displays.end())return false;
        const auto entry=library.Find(pref->wallpaperId);
        return entry&&entry->item.kind==sillune::wallpaper::MediaKind::Web;
    }
    bool DisplayActive(std::uint64_t display)const{
        if(webController&&webController->IsActive(display))return true;
        return controller&&controller->IsRunning(display);
    }
    void StopDisplay(std::uint64_t display) {
        if(webController)webController->Stop(display);
        if(controller)controller->Stop(display);
    }
    std::vector<std::uint64_t> ActiveDisplays()const{
        std::vector<std::uint64_t> result;
        if(controller)result=controller->ActiveDisplays();
        if(webController)for(const auto id:webController->ActiveDisplays())
            if(std::find(result.begin(),result.end(),id)==result.end())result.push_back(id);
        return result;
    }
    ULONGLONG Interval(ULONGLONG normal)const{
        if(options.verification&&options.verificationParent&&options.verificationRecoveryMilliseconds)
            return std::max<ULONGLONG>(1,normal*std::max(100u,options.verificationRecoveryMilliseconds)/RecoveryCooldownMs);
        return normal;
    }
    bool Covered(const MpvDisplay& display)const{
        if(options.verification)return options.verificationParent&&options.verificationFullscreen?
            options.verificationFullscreen(display.id):false;
        return detail::WallpaperDisplayCoveredNative(display.bounds);
    }
    void ResetRecovery(std::uint64_t id,ULONGLONG now){
        retries[id]=0;retryAfter[id]=now;healthySince.erase(id);
    }
    void RecoveryAttempt(std::uint64_t id,ULONGLONG now){
        auto& count=retries[id];if(count<3)++count;
        retryAfter[id]=now+Interval(count>=3?RecoveryCooldownMs:RecoveryRetryMs);
        healthySince.erase(id);
    }
    bool WaitingForDesktop()const{
        if(GetTickCount64()>=desktopWaitUntil)return false;
        for(const auto& [id,failure]:errors)
            if(failure=="MPV_DESKTOP_NOT_READY"||failure=="WEB_DESKTOP_NOT_READY")return true;
        return false;
    }
    std::set<std::uint64_t> automaticPause;
    std::map<std::string,std::string> mediaUrls;
    std::vector<std::uint64_t> pendingApplyTargets;
    std::string previewId,loadStatus="fresh",error,catalogStatus="idle",catalogError;
    Json download={{"id",""},{"status","idle"},{"received",0},{"total",0},{"error",""}};
    bool writable=true,networkBusy=false,playerAvailable=false,catalogDirty=true,libraryDirty=true;
    // On-demand wallpaper player (see RequestPlayerRuntime).
    std::thread playerRuntime;
    bool playerRuntimeBusy=false,playerRuntimeRequested=false,playerRuntimeFailed=false;
    ULONGLONG playerRuntimeRetryAt=0;
    std::string playerRuntimePhase,playerRuntimeError;
    std::uint64_t playerRuntimeReceived=0,playerRuntimeTotal=0;
    bool imageCatalogKnown=false,videoCatalogKnown=false;
    std::uint64_t revision=0;
    // Display-only relay for a configured repository. Native downloads keep
    // using the intranet origin; the page gets trusted loopback URLs.
    std::unique_ptr<platform::windows::WallpaperAssetProxy> assetProxy;
    Impl(HINSTANCE instance,WallpaperSessionOptions options,Notify notify)
        :instance(instance),options(std::move(options)),notify(std::move(notify)),
        library(this->options.root),catalogCache(this->options.root,this->options.catalogSource) {
        if(!this->options.catalogSource.empty()) {
            auto proxy=std::make_unique<platform::windows::WallpaperAssetProxy>(this->options.catalogSource);
            if(proxy->Start())assetProxy=std::move(proxy);
        }
    }
    std::string DisplayUrl(const std::string& remote)const {
        return assetProxy?assetProxy->Map(remote):remote;
    }
    std::string SettingsPath()const{return (fs::u8path(options.root)/"preferences.json").u8string();}
    static LRESULT CALLBACK WindowProc(HWND window,UINT message,WPARAM w,LPARAM l) {
        auto self=reinterpret_cast<Impl*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE) {
            self=static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(!self)return DefWindowProcW(window,message,w,l);
        if(message==NotifyMessage) {
            std::wstring update;
            {
                std::lock_guard<std::mutex> lock(self->snapshotMutex);
                update=self->fullNotification?Wide(self->pendingSnapshot.dump()):Wide(Json{{"version",1},{"type","wallpaper-progress"},
                    {"download",self->latestProgress}}.dump());
                self->pendingSnapshot=Json::object();
                self->notifyPending=false;self->fullNotification=false;
            }
            if(!self->stopping&&self->notify)self->notify(update);
            return 0;
        }
        if(message==WM_WTSSESSION_CHANGE) {
            if(w==WTS_SESSION_LOCK)self->locked=true;
            if(w==WTS_SESSION_UNLOCK){
                const bool wasInactive=self->Inactive();
                self->locked=false;self->suspended=false;self->displayOff=false;
                if(wasInactive)++self->gpuRefreshGeneration;
                ++self->resumeGeneration;
            }
            SetEvent(self->wake);return 0;
        }
        if(message==WM_POWERBROADCAST) {
            if(w==PBT_APMSUSPEND)self->suspended=true;
            if(w==PBT_APMRESUMEAUTOMATIC||w==PBT_APMRESUMESUSPEND){
                const bool wasSuspended=self->suspended.exchange(false);
                const bool wasDisplayOff=w==PBT_APMRESUMESUSPEND&&self->displayOff.exchange(false);
                if(wasSuspended||wasDisplayOff)++self->gpuRefreshGeneration;
                ++self->resumeGeneration;
            }
            if(w==PBT_POWERSETTINGCHANGE&&l) {
                const auto setting=reinterpret_cast<POWERBROADCAST_SETTING*>(l);
                if(setting->DataLength==sizeof(DWORD)&&IsEqualGUID(setting->PowerSetting,GUID_CONSOLE_DISPLAY_STATE)){
                    const bool off=*reinterpret_cast<const DWORD*>(setting->Data)==0;
                    if(self->displayOff.exchange(off)&&!off){++self->gpuRefreshGeneration;++self->resumeGeneration;}
                }
            }
            SetEvent(self->wake);return TRUE;
        }
        if(message==WM_DISPLAYCHANGE){++self->gpuRefreshGeneration;++self->resumeGeneration;SetEvent(self->wake);return 0;}
        return DefWindowProcW(window,message,w,l);
    }
    bool Enqueue(std::function<void()> job) {
        std::lock_guard<std::mutex> lock(queueMutex);
        if(stopping||!wake)return false;
        if(jobs.size()>=64){rejected=true;SetEvent(wake);return false;}
        jobs.push_back({++nextJob,std::move(job)});++pendingCommands;SetEvent(wake);return true;
    }
    void CancelBalancedRequests() {
        // queueMutex also serializes admission with Restore/Shutdown.
        acceptingBalanced=false;
        for(const auto& request:balancedRequests)request->CancelPending();
    }
    void ConfirmUnchangedBalancedRequests() {
        // queueMutex is held. Only the actor confirms a policy; startup file
        // I/O and first frames need not finish to acknowledge that same policy.
        if(stopping||!balancedConfirmed)return;
        for(const auto& request:balancedRequests) {
            std::lock_guard<std::mutex> lock(request->mutex);
            if(request->status==BalancedRequest::Status::Done)continue;
            if(request->status!=BalancedRequest::Status::Queued)break;
            if(std::chrono::steady_clock::now()<request->deadline) {
                // A later no-op cannot overtake an earlier actual mode change.
                if(request->enabled!=balancedMode)break;
                request->result=true;
            }
            request->status=BalancedRequest::Status::Done;
            request->ready.notify_all();
        }
    }
    bool SetBalancedMode(bool enabled) {
        auto request=std::make_shared<BalancedRequest>(enabled);
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            if(stopping||!acceptingBalanced)return false;
            if(balancedConfirmed&&balancedMode==enabled&&
                std::all_of(balancedRequests.begin(),balancedRequests.end(),[](const auto& pending) {
                    std::lock_guard<std::mutex> lock(pending->mutex);
                    return pending->status==BalancedRequest::Status::Done;
                }))return true;
            if(jobs.size()>=64)return false;
            jobs.push_back({++nextJob,[this,request,enabled] {
                {
                    std::lock_guard<std::mutex> lock(request->mutex);
                    if(request->status!=BalancedRequest::Status::Queued)return;
                    if(stopping||std::chrono::steady_clock::now()>=request->deadline) {
                        request->status=BalancedRequest::Status::Done;request->ready.notify_all();return;
                    }
                    request->status=BalancedRequest::Status::Running;
                    request->ready.notify_all();
                }
                bool applied=false;
                try {applied=controller->SetBalancedMode(enabled);}catch(...){}
                {
                    std::lock_guard<std::mutex> queueLock(queueMutex);
                    if(applied){balancedMode=enabled;balancedConfirmed=true;}
                    {
                        std::lock_guard<std::mutex> lock(request->mutex);
                        request->result=applied;request->status=BalancedRequest::Status::Done;
                    }
                    if(applied)ConfirmUnchangedBalancedRequests();
                }
                request->ready.notify_all();
            }});
            balancedRequests.push_back(request);
            ++pendingCommands;SetEvent(wake);
        }
        bool result=false;
        {
            std::unique_lock<std::mutex> lock(request->mutex);
            request->ready.wait_until(lock,request->deadline,[&]{
                return request->status!=BalancedRequest::Status::Queued;
            });
            if(request->status==BalancedRequest::Status::Queued)
                request->status=BalancedRequest::Status::Done;
            // Once claimed by the actor, only its bounded transaction may
            // decide the result. A caller timeout cannot race a late commit.
            request->ready.wait(lock,[&]{return request->status==BalancedRequest::Status::Done;});
            result=request->result;
        }
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            balancedRequests.erase(std::remove(balancedRequests.begin(),balancedRequests.end(),request),
                balancedRequests.end());
        }
        return result;
    }
    void Complete(std::function<void()> job) {
        std::lock_guard<std::mutex> lock(queueMutex);
        if(stopping||!wake)return;
        // Only one network operation exists; terminal callbacks never share
        // the bounded, user-controlled page-command queue.
        completions.push_back({++nextJob,std::move(job)});++pendingCommands;SetEvent(wake);
    }
    std::wstring Snapshot()const {
        std::lock_guard<std::mutex> lock(snapshotMutex);
        return snapshot.empty()?std::wstring{}:Wide(snapshot.dump());
    }
    bool NotificationPending()const {
        std::lock_guard<std::mutex> lock(snapshotMutex);
        return notifyPending;
    }
    void PublishProgress() {
        bool post=false;
        {
            std::lock_guard<std::mutex> lock(snapshotMutex);
            latestProgress=download;
            snapshot["download"]=download;
            if(fullNotification)pendingSnapshot["download"]=download;
            if(!notifyPending){notifyPending=true;post=true;}
        }
        if(post&&window&&!stopping)PostMessageW(window,NotifyMessage,0,0);
    }
    bool EntryAvailable(const sillune::wallpaper::LibraryEntry& entry)const {
        // Remote web wallpapers own no local file; a valid address is enough.
        if(entry.item.kind==sillune::wallpaper::MediaKind::Web&&!entry.webUrl.empty())
            return sillune::wallpaper::IsValidWebWallpaperUrl(entry.webUrl);
        std::error_code ec;
        return fs::is_regular_file(fs::u8path(entry.localPath),ec);
    }
    bool IsRemoteWeb(const std::string& id)const {
        const auto entry=library.Find(id);
        return entry&&entry->item.kind==sillune::wallpaper::MediaKind::Web&&!entry->webUrl.empty();
    }
    std::string Url(const sillune::wallpaper::LibraryEntry& entry)const {
        // A web wallpaper is a folder, not one media file; the manager page
        // has no thumbnail URL for it and must use its placeholder.
        if(entry.item.kind==sillune::wallpaper::MediaKind::Web)return {};
        const auto found=mediaUrls.find(entry.item.id);
        if(found!=mediaUrls.end())return found->second;
        if(!entry.protectedMedia)return "https://sillune-wallpaper.localhost/"+fs::u8path(entry.localPath).filename().u8string();
        return {};
    }
    sillune::wallpaper::LibraryResult ResolveProtected(const sillune::wallpaper::LibraryEntry& entry) {
        if(const auto it=mediaUrls.find(entry.item.id);it!=mediaUrls.end())return {true,entry.item.id,it->second,{}};
        std::string failure;
        auto reader=net::EncryptedMediaReader::Open(options.root,entry.localPath,failure);
        if(!reader)return {false,entry.item.id,{},failure};
        WallpaperMediaSource source;source.bytes=reader->Size();
        source.extension=sillune::wallpaper::MediaExtension(entry.item);
        if(!source.extension.empty()&&source.extension.front()=='.')source.extension.erase(0,1);
        if(source.extension=="jpg"||source.extension=="jpeg")source.contentType="image/jpeg";
        else if(source.extension=="png")source.contentType="image/png";
        else if(source.extension=="webp")source.contentType="image/webp";
        else if(source.extension=="bmp")source.contentType="image/bmp";
        else if(source.extension=="webm")source.contentType="video/webm";
        else if(source.extension=="mkv")source.contentType="video/x-matroska";
        else source.contentType="video/mp4";
        source.read=[reader](std::uint64_t offset,char* buffer,std::size_t capacity,std::size_t& read){
            return reader->Read(offset,buffer,capacity,read);
        };
        net::StaticImageSource staticSource{source.bytes,source.read};
        auto url=media.Register(entry.item.id,std::move(source));
        if(url.empty())return {false,entry.item.id,{},"WALLPAPER_MEDIA_SERVER"};
        if(entry.item.kind==sillune::wallpaper::MediaKind::Image) {
            const auto slash=url.rfind('/');
            const auto prefix=slash==std::string::npos?std::string{}:url.substr(0,slash+1);
            if(!controller->AllowMediaUrlPrefix(prefix)||
                !controller->AllowStaticImageSource(url,std::move(staticSource))) {
                controller->RevokeMediaUrlPrefix(prefix);media.Remove(entry.item.id);
                return {false,entry.item.id,{},"WALLPAPER_MEDIA_CAPABILITY"};
            }
        }
        mediaUrls[entry.item.id]=url;catalogDirty=true;libraryDirty=true;
        return {true,entry.item.id,url,{}};
    }
    void ReleaseMedia() {
        std::set<std::string> retained;
        if(!previewId.empty())retained.insert(previewId);
        for(const auto& pref:preferences.displays)if(controller->IsRunning(pref.display))retained.insert(pref.wallpaperId);
        for(auto it=mediaUrls.begin();it!=mediaUrls.end();) {
            if(!retained.count(it->first)){
                const auto slash=it->second.rfind('/');
                if(slash!=std::string::npos)controller->RevokeMediaUrlPrefix(it->second.substr(0,slash+1));
                media.Remove(it->first);it=mediaUrls.erase(it);catalogDirty=true;libraryDirty=true;
            }
            else ++it;
        }
    }
    void Publish(bool complete=false) {
        UpdateResourceMonitor();
        if(complete){catalogDirty=true;libraryDirty=true;}
        Json items=Json::array(),local=Json::array(),screens=Json::array();
        std::map<std::string,const sillune::wallpaper::LibraryEntry*> storedById;
        if(catalogDirty)for(const auto& entry:library.Items())storedById.emplace(entry.item.id,&entry);
        if(catalogDirty)for(const auto& item:catalog) {
            const auto found=storedById.find(item.id);
            const auto* stored=found==storedById.end()?nullptr:found->second;
            // A video not downloaded yet previews from its short clip when the
            // catalog has one; the page only shows this URL, never downloads it.
            const auto& remote=item.previewUrl.empty()?item.mediaUrl:item.previewUrl;
            Json record={{"id",item.id},{"title",item.title},{"kind",Kind(item.kind)},{"thumbnail",DisplayUrl(item.thumbnailUrl)},
                {"url",stored?Url(*stored):DisplayUrl(remote)},{"width",item.width},{"height",item.height},{"bytes",item.sizeBytes},
                {"libraryId",stored?item.id:""}};
            if(!item.heroThumbnailUrl.empty())record["heroThumbnail"]=DisplayUrl(item.heroThumbnailUrl);
            if(item.homeOrder)record["homeOrder"]=*item.homeOrder;
            items.push_back(std::move(record));
        }
        if(libraryDirty)for(const auto& entry:library.Items()) {
            Json record={{"id",entry.item.id},{"title",entry.item.title},{"kind",Kind(entry.item.kind)},
                {"thumbnail",DisplayUrl(entry.item.thumbnailUrl)},{"url",Url(entry)},{"bytes",entry.item.sizeBytes},
                {"official",!entry.imported},{"width",entry.item.width},{"height",entry.item.height},
                {"missing",!EntryAvailable(entry)}};
            if(entry.item.kind==sillune::wallpaper::MediaKind::Web&&!entry.webUrl.empty())
                record["webUrl"]=entry.webUrl;
            if(!entry.item.heroThumbnailUrl.empty())record["heroThumbnail"]=DisplayUrl(entry.item.heroThumbnailUrl);
            if(entry.item.homeOrder)record["homeOrder"]=*entry.item.homeOrder;
            local.push_back(std::move(record));
        }
        for(const auto& display:displays) {
            const auto pref=std::find_if(preferences.displays.begin(),preferences.displays.end(),[&](const auto& p){return p.display==display.id;});
            const bool has=pref!=preferences.displays.end(),running=parked.count(display.id)||DisplayActive(display.id);
            const bool paused=has&&(pref->paused||automaticPause.count(display.id));
            // A saved video whose on-demand player is still downloading is
            // starting, not failed: it begins by itself when the runtime lands.
            const bool starting=has&&errors[display.id]=="WALLPAPER_PLAYER_MISSING";
            screens.push_back({{"id",std::to_string(display.id)},{"name",Utf8(display.name)},
                {"width",display.bounds.right-display.bounds.left},{"height",display.bounds.bottom-display.bounds.top},
                {"primary",display.primary},{"wallpaperId",has?pref->wallpaperId:""},
                {"state",starting?"starting":!errors[display.id].empty()?"failed":
                    running?(paused?"paused":"playing"):"stopped"},
                {"autoPaused",automaticPause.count(display.id)!=0},{"fit",!has||pref->cover?"cover":"contain"},
                {"volume",has?pref->volume:0},{"error",errors[display.id]}});
        }
        // A parked, temporarily disconnected or cooling-down display still
        // needs the actor to resume it later, even when no player process exists.
        const bool recoveryPending=!preferences.displays.empty();
        work=networkBusy||recoveryPending||!ActiveDisplays().empty();
        Json update={{"version",1},{"type","wallpaper-state"},{"revision",++revision},
            {"status",networkBusy?"busy":"idle"},{"error",error},{"loadStatus",loadStatus},
            {"playerAvailable",playerAvailable},{"catalogStatus",catalogStatus},{"catalogError",catalogError},
            {"player",{{"status",playerRuntimeBusy?"downloading":playerRuntimeFailed?"failed":"idle"},
                {"phase",playerRuntimePhase},{"error",playerRuntimeError},
                {"received",playerRuntimeReceived},{"total",playerRuntimeTotal}}},
            {"displays",std::move(screens)},{"download",download},
            {"pauseFullscreen",preferences.pauseFullscreen}};
        if(catalogDirty){update["catalog"]=std::move(items);catalogDirty=false;}
        if(libraryDirty){update["library"]=std::move(local);libraryDirty=false;}
        bool post=false;
        {
            std::lock_guard<std::mutex> lock(snapshotMutex);
            // Keep a complete snapshot for reopening the page, but only send
            // changed collections across WebView's JSON boundary.
            snapshot.update(update);
            if(notifyPending&&fullNotification)pendingSnapshot.update(update);
            else pendingSnapshot=update;
            latestProgress=download;
            fullNotification=true;if(!notifyPending){notifyPending=true;post=true;}
        }
        if(post&&window&&!stopping)PostMessageW(window,NotifyMessage,0,0);
    }
    // The installer no longer ships the wallpaper player by default. The first
    // video wallpaper starts one verified download; playback retries once it
    // lands. A failed download may be retried after a minute.
    void RequestPlayerRuntime() {
        if(playerAvailable||playerRuntimeBusy||stopping.load()||options.runtimeCacheRoot.empty())return;
        if(playerRuntimeRequested&&(!playerRuntimeFailed||GetTickCount64()<playerRuntimeRetryAt))return;
        playerRuntimeRequested=true;playerRuntimeBusy=true;playerRuntimeFailed=false;
        playerRuntimePhase="downloading";playerRuntimeError.clear();
        playerRuntimeReceived=0;playerRuntimeTotal=0;Publish();
        const fs::path executable(options.executable);
        // The descriptor sits next to the shell executable, not inside the
        // player folder that holds mpv.exe.
        const fs::path descriptorRoot=options.runtimeDescriptorRoot.empty()
            ?executable.parent_path():fs::path(options.runtimeDescriptorRoot);
        const fs::path cacheRoot=fs::u8path(options.runtimeCacheRoot);
        if(playerRuntime.joinable())playerRuntime.join();
        playerRuntime=std::thread([this,descriptorRoot,cacheRoot] {
            fs::path runtime;std::string failure;
            // Republish only when the whole percentage changes; the transport
            // reports many chunks and each publish crosses the UI thread.
            std::atomic<unsigned> lastPercent{101};
            try {
                runtime=EnsureWallpaperRuntime(descriptorRoot,cacheRoot,
                    [this]{return stopping.load()||cancel.load();},
                    [this](std::string_view phase) {
                        Enqueue([this,text=std::string(phase)] {playerRuntimePhase=text;Publish();});
                    },options.catalogSource,
                    [this,&lastPercent](std::uint64_t received,std::uint64_t total) {
                        if(!total)return;
                        const auto percent=static_cast<unsigned>(
                            std::min<std::uint64_t>(100,received*100/total));
                        if(percent==lastPercent.exchange(percent))return;
                        Enqueue([this,received,total] {
                            playerRuntimeReceived=received;playerRuntimeTotal=total;Publish();
                        });
                    });
            }catch(const std::exception& error){failure=error.what();}
            catch(...){failure="storage";}
            Complete([this,runtime,failure=std::move(failure)]() mutable {
                if(playerRuntime.joinable())playerRuntime.join();
                playerRuntimeBusy=false;playerRuntimeReceived=0;playerRuntimeTotal=0;
                if(runtime.empty()) {
                    playerRuntimeFailed=true;playerRuntimeError=failure.empty()?"unavailable":failure;
                    playerRuntimeRetryAt=GetTickCount64()+60000;
                    diag::Log("wallpaper","player runtime download failed: "+playerRuntimeError);
                    Publish();return;
                }
                playerRuntimePhase="ready";
                options.executable=(runtime/L"mpv.exe").wstring();
                // The controller owns the executable path, so replacing it is
                // the only way to adopt the downloaded player. Restart every
                // saved display afterwards; cached media URLs belonged to the
                // old controller (and its allow-list) and must be reissued.
                for(auto id:ActiveDisplays())StopDisplay(id);
                mediaUrls.clear();
                playerAvailable=true;
                try {
                    controller=std::make_unique<MpvProcessController>(options.executable,options.verificationParent);
                    controller->SetCancellation(&stopping);
                    controller->SetBalancedMode(balancedMode);
                }catch(...) {
                    playerAvailable=false;playerRuntimeFailed=true;playerRuntimeError="storage";
                    playerRuntimeRetryAt=GetTickCount64()+60000;Publish();return;
                }
                for(const auto& pref:preferences.displays)StartPlayback(pref);
                Publish();
            });
        });
    }
    bool StartPlayback(const sillune::wallpaper::PlaybackPreference& pref) {
        const bool started=StartPlaybackOnce(pref);
        if(started)ApplySignInStill(pref);
        diag::Log("wallpaper",started?"display "+std::to_string(pref.display)+" playing "+pref.wallpaperId:
            "display "+std::to_string(pref.display)+" failed to play "+pref.wallpaperId+": "+errors[pref.display]);
        return started;
    }
    bool StartWebPlayback(const sillune::wallpaper::PlaybackPreference& pref,const std::string& path,
                          bool autoPause) {
        if(!webController){errors[pref.display]="WALLPAPER_RUNTIME_FAILED";return false;}
        // WebView2 views share one browser process. Refuse a new web display
        // once the cap is reached, but let a display that already runs web
        // switch pages without consuming a second slot. A restored preference
        // keeps retrying through Poll, so it starts once another slot frees;
        // a fresh Apply reports WALLPAPER_WEB_LIMIT and changes nothing.
        if(!sillune::wallpaper::CanActivateWebDisplay(webController->ActiveDisplays(),pref.display)) {
            errors[pref.display]="WALLPAPER_WEB_LIMIT";return false;
        }
        if(!webController->Start(pref.display,path)) {
            errors[pref.display]=webController->LastError();return false;
        }
        // Startup policy is applied exactly like mpv: a manually paused or
        // currently covered wallpaper begins hidden, muted and paused.
        if(!webController->Command(pref.display,(pref.paused||autoPause)?
            sillune::wallpaper::MpvCommand::Pause:sillune::wallpaper::MpvCommand::Resume)) {
            errors[pref.display]=webController->LastError();
            webController->Stop(pref.display);return false;
        }
        // One display owns one wallpaper: release the previous mpv player
        // after the page is ready so a failed web start keeps the old video.
        if(controller)controller->Stop(pref.display);
        errors[pref.display].clear();
        parked.erase(pref.display);
        // WebView2 owns no decoder to rebuild after a display return; Recover
        // reattaches the existing page instead.
        pendingGpuRefresh.erase(pref.display);
        if(autoPause&&!pref.paused)automaticPause.insert(pref.display);else automaticPause.erase(pref.display);
        return true;
    }
    bool StartPlaybackOnce(const sillune::wallpaper::PlaybackPreference& pref) {
        const auto entry=library.Find(pref.wallpaperId);
        if(!entry){errors[pref.display]="WALLPAPER_LIBRARY_NOT_FOUND";return false;}
        if(!playerAvailable&&entry->item.kind==sillune::wallpaper::MediaKind::Video) {
            errors[pref.display]="WALLPAPER_PLAYER_MISSING";RequestPlayerRuntime();return false;
        }
        if(options.verification&&!options.verificationParent){errors[pref.display]="WALLPAPER_SYSTEM_EFFECTS_DISABLED";return false;}
        auto resolved=library.ResolvePlayablePath(pref.wallpaperId);
        if(!resolved.ok){errors[pref.display]=resolved.error;return false;}
        if(entry->item.kind!=sillune::wallpaper::MediaKind::Web&&resolved.path.find("http://127.0.0.1:")==0) {
            const auto slash=resolved.path.rfind('/');
            if(slash==std::string::npos||!controller->AllowMediaUrlPrefix(resolved.path.substr(0,slash+1))) {
                errors[pref.display]="WALLPAPER_MEDIA_CAPABILITY";return false;
            }
        }
        const auto monitor=std::find_if(displays.begin(),displays.end(),[&](const auto& d){return d.id==pref.display;});
        const bool autoPause=GameIdle()||Inactive()||((balancedMode||preferences.pauseFullscreen)&&
            monitor!=displays.end()&&Covered(*monitor));
        if(entry->item.kind==sillune::wallpaper::MediaKind::Web)
            return StartWebPlayback(pref,resolved.path,autoPause);
        const auto previousPlayer=controller->PlayerIdentity(pref.display);
        const auto refreshGeneration=gpuRefreshGeneration.load();
        if(!controller->Start(pref.display,resolved.path)) {
            // Start either restores the previous media or stops its owned player.
            errors[pref.display]=controller->LastError();return false;
        }
        if(!controller->SetFit(pref.display,pref.cover)||
            !controller->SetVolume(pref.display,pref.volume)||
            !controller->Command(pref.display,(pref.paused||autoPause)?
                sillune::wallpaper::MpvCommand::Pause:sillune::wallpaper::MpvCommand::Resume)) {
            errors[pref.display]=controller->LastError();controller->Stop(pref.display);return false;
        }
        // One display owns one wallpaper: release the previous web view after
        // the player is ready so a failed switch keeps the old page running.
        if(webController)webController->Stop(pref.display);
        errors[pref.display].clear();
        parked.erase(pref.display);
        const auto currentPlayer=controller->PlayerIdentity(pref.display);
        // Switching media may reuse the same mpv process. Only a newly created
        // player establishes that its GPU resources belong to this return.
        if(currentPlayer&&(!previousPlayer||currentPlayer->pid!=previousPlayer->pid||
            currentPlayer->createdFileTime!=previousPlayer->createdFileTime)){
            lastPlayerRebuildAt[pref.display]=GetTickCount64();
            lastPlayerGpuGeneration[pref.display]=refreshGeneration;
            pendingGpuRefresh.erase(pref.display);
        }else if(entry->item.kind!=sillune::wallpaper::MediaKind::Video)pendingGpuRefresh.erase(pref.display);
        if(autoPause&&!pref.paused)automaticPause.insert(pref.display);else automaticPause.erase(pref.display);
        return true;
    }
    bool Save(const sillune::wallpaper::PlaybackPreferences& next) {
        if(!writable||!preferencesStore.Save(SettingsPath(),next)){error="WALLPAPER_SAVE_FAILED";return false;}
        preferences=next;loadStatus="loaded";error.clear();return true;
    }
    void Control(const ui::WallpaperPageCommand& command) {
        error.clear();
        if(command.action==Action::PauseFullscreen) {
            auto next=preferences;next.pauseFullscreen=command.flag;Save(next);Poll();return;
        }
        if(command.action==Action::StopAll) {
            pendingApplyTargets.clear();
            auto next=preferences;next.displays.clear();
            if(Save(next)){for(auto id:ActiveDisplays())StopDisplay(id);errors.clear();automaticPause.clear();parked.clear();healthySince.clear();ReleaseMedia();RestoreSystemWallpaper();}
            Publish();return;
        }
        const auto display=std::find_if(displays.begin(),displays.end(),[&](const auto& d){return d.id==command.display;});
        if(display==displays.end()){error="WALLPAPER_DISPLAY_MISSING";Publish();return;}
        if(command.action==Action::Stop) {
            pendingApplyTargets.erase(std::remove(pendingApplyTargets.begin(),pendingApplyTargets.end(),
                command.display),pendingApplyTargets.end());
        }
        auto next=preferences;
        auto pref=std::find_if(next.displays.begin(),next.displays.end(),[&](const auto& p){return p.display==command.display;});
        if(command.action==Action::Apply) {
            if(!library.Find(command.id)){error="WALLPAPER_LIBRARY_NOT_FOUND";Publish();return;}
            const bool hadPrevious=pref!=next.displays.end();
            const auto previousFailure=errors[command.display];
            if(pref==next.displays.end()){next.displays.push_back({command.display,command.id,false,0,true});pref=next.displays.end()-1;}
            else {pref->wallpaperId=command.id;pref->paused=false;}
            if(!StartPlayback(*pref)){
                const std::string failure=errors[command.display];
                // A video wallpaper may be applied before its on-demand player
                // has been downloaded. Keep the preference (and the display
                // error) so the completed runtime starts it without a second
                // click; the page-level error stays clear while it downloads.
                if(failure=="WALLPAPER_PLAYER_MISSING") {
                    if(!Save(next)){ReleaseMedia();Publish();return;}
                    error.clear();ReleaseMedia();Publish();return;
                }
                error=failure;
                // A rejected candidate can leave the previous media restored
                // and verified by Start. Report that application failure at
                // page level without labelling the retained wallpaper failed.
                if(hadPrevious&&DisplayActive(command.display))errors[command.display]=previousFailure;
                ReleaseMedia();Publish();return;
            }
            if(!Save(next)) {
                StopDisplay(command.display);
                for(const auto& previous:preferences.displays)if(previous.display==command.display)StartPlayback(previous);
            }
        } else if(pref==next.displays.end()){error="WALLPAPER_NOT_PLAYING";}
        else if(command.action==Action::Stop) {
            next.displays.erase(pref);
            if(Save(next)){StopDisplay(command.display);errors.erase(command.display);automaticPause.erase(command.display);parked.erase(command.display);healthySince.erase(command.display);RestoreSystemWallpaper(command.display);}
        } else {
            const auto original=*pref;bool applied=false;
            const bool idle=parked.count(command.display)!=0;
            const bool web=IsWebWallpaper(command.display);
            if(command.action==Action::Pause){pref->paused=true;applied=idle||(web?
                webController&&webController->Command(command.display,sillune::wallpaper::MpvCommand::Pause):
                controller->Command(command.display,sillune::wallpaper::MpvCommand::Pause));}
            else if(command.action==Action::Resume){pref->paused=false;applied=idle||(web?
                webController&&webController->Command(command.display,sillune::wallpaper::MpvCommand::Resume):
                controller->Command(command.display,sillune::wallpaper::MpvCommand::Resume));}
            else if(command.action==Action::Fit){pref->cover=command.flag;applied=idle||web||controller->SetFit(command.display,command.flag);}
            else if(command.action==Action::Volume){pref->volume=command.volume;applied=idle||web||controller->SetVolume(command.display,command.volume);}
            if(!applied)error=web?(webController?webController->LastError():std::string("WALLPAPER_RUNTIME_FAILED")):
                controller->LastError();
            else if(!Save(next)) {
                controller->SetFit(original.display,original.cover);controller->SetVolume(original.display,original.volume);
                if(web) {
                    if(webController)webController->Command(original.display,
                        (original.paused||automaticPause.count(original.display))?
                        sillune::wallpaper::MpvCommand::Pause:sillune::wallpaper::MpvCommand::Resume);
                } else controller->Command(original.display,(original.paused||automaticPause.count(original.display))?
                    sillune::wallpaper::MpvCommand::Pause:sillune::wallpaper::MpvCommand::Resume);
            }else if(command.action==Action::Pause||command.action==Action::Resume)automaticPause.erase(command.display);
            else if(command.action==Action::Fit&&!idle)ApplySignInStill(*pref);
        }
        ResetRecovery(command.display,GetTickCount64());
        ReleaseMedia();Publish();
    }
    void ApplyOnDisplays(const std::string& id,const std::vector<std::uint64_t>& targets,bool cancelDownload=false) {
        std::string failure;
        for(const auto display:targets) {
            if(stopping||(cancelDownload&&cancel))break;
            ui::WallpaperPageCommand command;command.action=Action::Apply;command.id=id;command.display=display;
            Control(command);
            if(!error.empty()&&failure.empty())failure=error;
        }
        if(!failure.empty()){error=failure;Publish();}
    }
    void RequestApply(const ui::WallpaperPageCommand& command) {
        if(!writable){error="WALLPAPER_SAVE_FAILED";Publish();return;}
        std::vector<std::uint64_t> targets;
        for(const auto& display:displays) {
            if(command.action==Action::ApplyAll||display.id==command.display)targets.push_back(display.id);
        }
        if(targets.empty()){error="WALLPAPER_DISPLAY_MISSING";Publish();return;}
        const auto stored=library.Find(command.id);
        if(stored&&EntryAvailable(*stored)) {
            for(const auto display:targets)pendingApplyTargets.erase(std::remove(
                pendingApplyTargets.begin(),pendingApplyTargets.end(),display),pendingApplyTargets.end());
            ApplyOnDisplays(command.id,targets);
        }else {
            diag::Log("wallpaper","download-and-apply "+command.id+" displays="+std::to_string(targets.size()));
            Download(command.id,std::move(targets));
        }
    }
    // The wallpaper 下一张 advances from: the primary display's, or the first
    // display that plays one.
    std::string CurrentWallpaperId()const {
        const auto primary=std::find_if(displays.begin(),displays.end(),[](const auto& display){return display.primary;});
        if(primary!=displays.end())
            for(const auto& pref:preferences.displays)if(pref.display==primary->id)return pref.wallpaperId;
        return preferences.displays.empty()?std::string{}:preferences.displays.front().wallpaperId;
    }
    // 下一张/随机壁纸: the whole desktop moves to one library wallpaper, chosen
    // after the current one. Only stored media is used; catalog items would
    // have to download first.
    void Cycle(bool random) {
        error.clear();
        if(networkBusy){error="WALLPAPER_BUSY";Publish();return;}
        std::vector<std::string> candidates;
        for(const auto& entry:library.Items())
            if(EntryAvailable(entry))candidates.push_back(entry.item.id);
        if(candidates.empty()){error="WALLPAPER_LIBRARY_NOT_FOUND";Publish();return;}
        const auto at=std::find(candidates.begin(),candidates.end(),CurrentWallpaperId());
        const bool known=at!=candidates.end();
        const auto index=known?static_cast<std::size_t>(at-candidates.begin()):std::size_t{0};
        std::size_t next=0;
        if(!random){if(known)next=(index+1)%candidates.size();}
        else if(candidates.size()>1) {
            std::mt19937 generator(static_cast<std::uint32_t>(GetTickCount64()));
            // Never the wallpaper already showing.
            const auto offset=std::uniform_int_distribution<std::size_t>(known?1:0,candidates.size()-1)(generator);
            next=(index+offset)%candidates.size();
        }
        std::vector<std::uint64_t> targets;
        for(const auto& pref:preferences.displays)
            if(std::any_of(displays.begin(),displays.end(),[&](const auto& display){return display.id==pref.display;}))
                targets.push_back(pref.display);
        if(targets.empty())for(const auto& display:displays)targets.push_back(display.id);
        if(targets.empty()){error="WALLPAPER_DISPLAY_MISSING";Publish();return;}
        ApplyOnDisplays(candidates[next],targets);
    }
    void AcceptCatalog(sillune::wallpaper::CatalogResult result,bool loading=false) {
        catalogError=result.error;
        if(result.imageCatalogLoaded||result.videoCatalogLoaded) {
            auto merged=std::move(result.items);
            for(const auto& previous:catalog) {
                const bool replaced=previous.kind==sillune::wallpaper::MediaKind::Image?
                    result.imageCatalogLoaded:result.videoCatalogLoaded;
                if(!replaced)merged.push_back(previous);
            }
            std::set<std::string> names;
            bool valid=merged.size()<=sillune::wallpaper::kMaxLibraryItems;
            for(const auto& item:merged) {
                auto id=item.id;
                std::transform(id.begin(),id.end(),id.begin(),[](unsigned char c){
                    return static_cast<char>(std::tolower(c));
                });
                if(!names.insert(id).second){valid=false;break;}
            }
            if(!valid) {
                catalogError="WALLPAPER_CATALOG_CONFLICT";
                catalogStatus=loading?"loading":(imageCatalogKnown||videoCatalogKnown)?"ready":"failed";Publish();return;
            }
            catalog=std::move(merged);
            imageCatalogKnown=imageCatalogKnown||result.imageCatalogLoaded;
            videoCatalogKnown=videoCatalogKnown||result.videoCatalogLoaded;
            // Persist the latest complete in-memory collections. A failed
            // collection or disk write must not roll back the other collection.
            sillune::wallpaper::CatalogResult cacheValue{catalog,{},imageCatalogKnown,videoCatalogKnown};
            const auto saved=catalogCache.Save(cacheValue);
            if(!saved.ok)catalogError="WALLPAPER_CATALOG_CACHE_SAVE:"+saved.error;
            catalogDirty=true;catalogStatus=loading?"loading":"ready";
        }else {
            catalogStatus=(imageCatalogKnown||videoCatalogKnown)?"ready":"failed";
            if(imageCatalogKnown||videoCatalogKnown)catalogError="WALLPAPER_CATALOG_OFFLINE:"+result.error;
        }
        Publish();
    }
    void Refresh(bool videoOnly=false) {
        if(networkBusy){error="WALLPAPER_BUSY";Publish();return;}
        if(network.joinable())network.join();
        // A previous first-run image fetch may have been interrupted. Preserve
        // the lightweight path only when that collection is already complete.
        videoOnly=videoOnly&&imageCatalogKnown;
        networkBusy=true;cancel=false;catalogStatus="loading";catalogError.clear();Publish();
        network=std::thread([this,videoOnly] {
            net::CatalogFetchOptions fetchOptions;
            fetchOptions.videoOnly=videoOnly;
            fetchOptions.sourceBase=options.catalogSource;
            if(!options.catalogSource.empty()) {
                fetchOptions.videoUrl=options.catalogSource+"/official/manifest.local.json";
                fetchOptions.imageUrl=options.catalogSource+"/static/manifest.local.json";
            }
            auto result=net::FetchCatalog(cancel,fetchOptions,[this](const auto& videos) {
                // New installs can preview videos while image metadata is
                // still loading. Do not join the network worker at this point.
                Complete([this,videos]{AcceptCatalog(videos,true);});
            });
            Complete([this,result=std::move(result)]()mutable {
                if(network.joinable())network.join();
                networkBusy=false;AcceptCatalog(std::move(result));
            });
        });
    }
    void Download(const std::string& id,std::vector<std::uint64_t> applyTargets={}) {
        if(networkBusy){error="WALLPAPER_BUSY";Publish();return;}
        const auto selected=std::find_if(catalog.begin(),catalog.end(),[&](const auto& i){return i.id==id;});
        if(selected==catalog.end()){error="WALLPAPER_CATALOG_NOT_FOUND";Publish();return;}
        std::error_code fileError;
        const auto stored=library.Find(id);
        if(stored&&fs::is_regular_file(fs::u8path(stored->localPath),fileError)){Publish();return;}
        const auto item=*selected;
        if(network.joinable())network.join();
        networkBusy=true;cancel=false;pendingApplyTargets=std::move(applyTargets);
        const auto generation=++downloadGeneration;
        download={{"id",id},{"status","running"},{"received",0},{"total",item.sizeBytes},{"error",""}};Publish();
        StartDownload(item,generation);
    }
    void StartDownload(sillune::wallpaper::CatalogItem item,std::uint64_t generation) {
        network=std::thread([this,item,generation] {
            net::DownloadOptions setup;setup.protectedWriter=net::MakeProtectedWriterFactory(options.root);
            setup.sourceBase=options.catalogSource;
            ULONGLONG last=0;
            const auto destination=(fs::u8path(options.root)/"media"/(item.id+".apk")).u8string();
            auto result=net::Download(item,destination,cancel,[this,&last,generation](const net::DownloadProgress& progress){
                const auto now=GetTickCount64();if(now-last<500&&progress.receivedBytes!=progress.totalBytes)return;last=now;
                Enqueue([this,progress,generation]{
                    if(generation!=downloadGeneration||download["status"]!="running")return;
                    download["received"]=progress.receivedBytes;download["total"]=progress.totalBytes;PublishProgress();
                });
            },setup);
            Complete([this,item,result=std::move(result)] {
                if(network.joinable())network.join();
                networkBusy=false;download["received"]=result.receivedBytes;
                const auto applyTargets=std::move(pendingApplyTargets);pendingApplyTargets.clear();
                download["status"]=result.ok?"complete":result.cancelled?"cancelled":"failed";download["error"]=result.error;
                if(result.ok) {
                    const auto registered=library.RegisterDownload(item,result.path,options.catalogSource);
                    if(!registered.ok){download["status"]="failed";download["error"]=registered.error;}
                    else {
                        catalogDirty=true;libraryDirty=true;
                        if(!cancel&&!applyTargets.empty())ApplyOnDisplays(item.id,applyTargets,true);
                    }
                }
                // The page only shows this download in the Apply button's
                // progress; its failure and the follow-up apply verdicts belong
                // in the support log so "downloaded but not applied" is
                // diagnosable after the fact.
                diag::Log("wallpaper","download "+item.id+" "+download["status"].get<std::string>()+
                    (download["error"].get<std::string>().empty()?std::string{}:
                        " error="+download["error"].get<std::string>()));
                Publish();
            });
        });
    }
    void ImportFiles(std::vector<std::string> imported,std::uint64_t requestCancellation) {
        if (imported.empty()) return;
        if (networkBusy) { error="WALLPAPER_BUSY"; Publish(); return; }
        if (network.joinable()) network.join();
        networkBusy=true; cancel=false; error.clear(); Publish();
        network=std::thread([this,imported=std::move(imported),requestCancellation] {
            sillune::wallpaper::Library isolated(options.root);
            std::string failure;
            const auto remember=[&](const std::string& value){if(failure.empty())failure=value;};
            const auto cancelled=[&]{
                if(stopping||cancel||requestCancellation!=importCancellation) {
                    cancel=true;remember("WALLPAPER_CANCELLED");return true;
                }
                return false;
            };
            if (!cancelled()) {
                const auto loaded=isolated.Load();
                if (!loaded.ok) remember(loaded.error);
                std::set<std::wstring,ImportPathLess> seen;
                std::size_t importedCount=0;
                for (const auto& path:imported) {
                    if (!loaded.ok||cancelled()) break;
                    try {
                        if(path.empty()||path.find('\0')!=std::string::npos) {
                            remember("WALLPAPER_IMPORT_PATH");continue;
                        }
                        const auto source=fs::absolute(fs::u8path(path)).lexically_normal().make_preferred();
                        if(source.native().size()>32767){remember("WALLPAPER_IMPORT_PATH");continue;}
                        if(!seen.insert(source.native()).second)continue;
                        if(importedCount>=MaxImportFiles){remember("WALLPAPER_IMPORT_LIMIT");break;}
                        if(cancelled())break;
                        // A dropped folder is a web wallpaper; a dropped file
                        // keeps the original image/video import semantics.
                        std::error_code kindError;
                        const bool folder=fs::is_directory(source,kindError)&&!kindError;
                        const auto result=folder?isolated.ImportWeb(source.u8string(),&cancel):
                            isolated.ImportLocal(source.u8string(),&cancel);
                        if(result.ok)++importedCount;
                        else {
                            remember(result.error);
                            if(result.error=="WALLPAPER_CANCELLED")break;
                        }
                    }catch(const std::exception&){remember("WALLPAPER_IMPORT_PATH");}
                }
            }
            Complete([this,failure=std::move(failure)] {
                if (network.joinable()) network.join();
                networkBusy=false;
                const auto refreshed=library.Load();
                error=!failure.empty()?failure:refreshed.ok?std::string{}:refreshed.error;
                if (refreshed.ok) {
                    catalogDirty=true;
                    libraryDirty=true;
                }
                Publish();
            });
        });
    }
    void Command(const ui::WallpaperPageCommand& command,const std::string& imported,
        std::uint64_t requestCancellation) {
        error.clear();
        switch(command.action) {
        case Action::Snapshot:Publish(true);break;
        case Action::Refresh:Refresh();break;
        case Action::RefreshVideos:Refresh(true);break;
        case Action::Download:Download(command.id);break;
        case Action::Apply:case Action::ApplyAll:RequestApply(command);break;
        case Action::Cancel:cancel=true;pendingApplyTargets.clear();Publish();break;
        case Action::Import:case Action::ImportWeb: {
            if(imported.empty()){Publish();break;}
            ImportFiles({imported},requestCancellation);
            break;
        }
        case Action::ImportWebUrl: {
            if(networkBusy){error="WALLPAPER_BUSY";Publish();break;}
            const auto result=library.ImportWebUrl(command.url);
            if(!result.ok)error=result.error;
            else {catalogDirty=true;libraryDirty=true;}
            Publish();break;
        }
        case Action::Preview: {
            previewId=command.id;
            if(const auto entry=library.Find(command.id);entry&&entry->protectedMedia) {
                const auto result=ResolveProtected(*entry);if(!result.ok)error=result.error;
            }
            ReleaseMedia();Publish();break;
        }
        case Action::EndPreview:previewId.clear();ReleaseMedia();Publish();break;
        case Action::Remove: {
            if(networkBusy){error="WALLPAPER_BUSY";Publish();break;}
            const bool active=std::any_of(preferences.displays.begin(),preferences.displays.end(),[&](const auto& p){return p.wallpaperId==command.id;});
            if(active||previewId==command.id){error="WALLPAPER_MEDIA_IN_USE";Publish();break;}
            const auto result=library.Remove(command.id);if(!result.ok)error=result.error;
            else {catalogDirty=true;libraryDirty=true;}
            Publish();break;
        }
        default:Control(command);break;
        }
    }
    void Poll() {
        if(webController)webController->Pump();
        const auto now=GetTickCount64();
        const bool gaming=GameIdle();
        const bool inactive=gaming||Inactive();
        const auto generation=resumeGeneration.load();
        const bool resumed=generation!=observedResumeGeneration;
        observedResumeGeneration=generation;
        auto current=EnumerateMpvDisplays();bool changed=current.size()!=displays.size();
        if(!changed)for(std::size_t i=0;i<current.size();++i)
            if(current[i].id!=displays[i].id||!EqualRect(&current[i].bounds,&displays[i].bounds)){changed=true;break;}
        displays=std::move(current);
        if(changed)++gpuRefreshGeneration;
        if(resumed||changed){
            desktopWaitUntil=now+DesktopWaitMs;
            for(const auto& pref:preferences.displays){ResetRecovery(pref.display,now);pendingGpuRefresh.insert(pref.display);}
        }
        for(const auto id:ActiveDisplays()) {
            if(std::none_of(displays.begin(),displays.end(),[&](const auto& d){return d.id==id;})){
                StopDisplay(id);automaticPause.erase(id);changed=true;
            }
        }
        for(const auto& pref:preferences.displays) {
            const auto display=std::find_if(displays.begin(),displays.end(),[&](const auto& d){return d.id==pref.display;});
            if(display==displays.end())continue;
            const bool shouldPause=inactive||((balancedMode||preferences.pauseFullscreen)&&Covered(*display));
            auto& pausedSince=systemPausedSince[pref.display];
            if(shouldPause){if(!pausedSince)pausedSince=now;}else pausedSince=0;
            const auto entry=library.Find(pref.wallpaperId);
            const bool web=entry&&entry->item.kind==sillune::wallpaper::MediaKind::Web;
            if(shouldPause&&pausedSince&&now-pausedSince>=Interval(gaming ? 2000 : ParkAfterMs)&&entry&&
                (entry->item.kind==sillune::wallpaper::MediaKind::Video||web)){
                // The Windows sign-in still remains in place. Reclaim the GPU,
                // decoder and process during long display-off/locked periods;
                // the saved preference is deliberately left untouched.
                if(parked.insert(pref.display).second){
                    StopDisplay(pref.display);healthySince.erase(pref.display);errors[pref.display].clear();changed=true;
                    diag::Log("wallpaper","display "+std::to_string(pref.display)+" player parked while desktop covered or inactive");
                }
                if(!pref.paused)automaticPause.insert(pref.display);else automaticPause.erase(pref.display);
                continue;
            }
            if(parked.count(pref.display)){
                if(shouldPause)continue;
                parked.erase(pref.display);ResetRecovery(pref.display,now);changed=true;
                RecoveryAttempt(pref.display,now);StartPlayback(pref);continue;
            }
            // A normal fullscreen/desktop transition only changes pause. Keep
            // the healthy player and its last frame attached; rebuilding here
            // exposes the static wallpaper on every return or taskbar switch.
            // Power/display notifications still request fresh GPU resources,
            // and EnsurePlayback below recovers a stalled or failed player.
            // A web view has no decoder to rebuild. After a display return it
            // only needs its host reattached to the current layer and bounds.
            if(pendingGpuRefresh.count(pref.display)&&!shouldPause&&web&&
                webController->IsActive(pref.display)){
                pendingGpuRefresh.erase(pref.display);
                if(!webController->Recover(pref.display))errors[pref.display]=webController->LastError();
                changed=true;
            }
            if(pendingGpuRefresh.count(pref.display)&&!shouldPause&&entry&&
                entry->item.kind==sillune::wallpaper::MediaKind::Video&&controller->IsRunning(pref.display)){
                const auto previous=lastPlayerRebuildAt.find(pref.display);
                const auto builtGeneration=lastPlayerGpuGeneration.find(pref.display);
                if(previous!=lastPlayerRebuildAt.end()&&now-previous->second<ResumeCoalesceMs&&
                    builtGeneration!=lastPlayerGpuGeneration.end()&&builtGeneration->second==gpuRefreshGeneration.load()){
                    // Resume, unlock and display-on normally arrive together.
                    // A recent start from before a new return is not fresh:
                    // coalesce only a player built for this resource generation.
                    pendingGpuRefresh.erase(pref.display);
                }else{
                    RecoveryAttempt(pref.display,now);
                    controller->Stop(pref.display);
                    diag::Log("wallpaper","display "+std::to_string(pref.display)+" rebuilding GPU resources after desktop resume");
                    StartPlayback(pref);changed=true;continue;
                }
            }
            const bool webFailed=web&&webController&&webController->Failed(pref.display);
            if(!DisplayActive(pref.display)||webFailed) {
                const bool firstFailure=errors[pref.display].empty();
                if(firstFailure){
                    errors[pref.display]=webFailed?(IsRemoteWeb(pref.wallpaperId)?
                        "WEBVIEW_URL_LOAD_FAILED":"WEBVIEW_NAVIGATION_FAILED"):
                        web?"WALLPAPER_WEB_EXITED":"WALLPAPER_PLAYER_EXITED";changed=true;
                    if(!web) {
                        const auto code=controller->ExitCode(pref.display);
                        diag::Log("wallpaper","display "+std::to_string(pref.display)+" player exited, code "+
                            (code?diag::ExitCodeText(*code):std::string("unknown"))+", last private "+std::to_string(lastPrivate[pref.display]>>20)+" MB");
                    }
                }
                // Publish a broken page as failed for one recovery interval
                // before reloading it; retrying in the same poll would clear
                // the error before any snapshot reached the manager page.
                if(webFailed&&firstFailure){RecoveryAttempt(pref.display,now);continue;}
                const bool desktop=(errors[pref.display]=="MPV_DESKTOP_NOT_READY"||
                    errors[pref.display]=="WEB_DESKTOP_NOT_READY")&&GetTickCount64()<desktopWaitUntil;
                if(GetTickCount64()>=retryAfter[pref.display]) {
                    if(desktop)retryAfter[pref.display]=GetTickCount64()+DesktopRetryMs;
                    else RecoveryAttempt(pref.display,GetTickCount64());
                    StartPlayback(pref);changed=true;
                }
                continue;
            }
            if(!web&&!controller->EnsurePlayback(pref.display,pref.paused||shouldPause)) {
                errors[pref.display]=controller->LastError();changed=true;
                healthySince.erase(pref.display);
                if(GetTickCount64()>=retryAfter[pref.display]) {
                    RecoveryAttempt(pref.display,GetTickCount64());
                    diag::Log("wallpaper","display "+std::to_string(pref.display)+" playback recovery: "+errors[pref.display]);
                    controller->Stop(pref.display);StartPlayback(pref);
                }
                continue;
            }
            if(!errors[pref.display].empty()){errors[pref.display].clear();changed=true;}
            // Reconcile the actual player on every poll, even if a previous
            // pause write succeeded but its acknowledgement was lost. Intent
            // comes from the current manual/system policy, never an old edge.
            const bool wasAutomatic=automaticPause.count(pref.display)!=0;
            if(!pref.paused&&shouldPause)automaticPause.insert(pref.display);else automaticPause.erase(pref.display);
            changed=changed||(wasAutomatic!=(automaticPause.count(pref.display)!=0));
            auto& healthy=healthySince[pref.display];
            if(!healthy)healthy=now;
            if(retries[pref.display]&&now-healthy>=Interval(RecoveryHealthyMs)){
                retries[pref.display]=0;retryAfter[pref.display]=0;
            }
            // Some GPU drivers make mpv grow without bound over hours of looping
            // (users saw 15 GB overnight). Restart the player once it is clearly
            // past normal use: while hidden past the soft limit, at once past the
            // hard one. Start keeps media, pause, volume and fit.
            // WebView2 shares one browser process across displays, so these
            // per-player limits do not describe it; its memory is sampled by the
            // resource monitor instead and restarts would not release it.
            if(!web) {
                const auto bytes=options.verification&&options.verificationParent&&options.verificationPrivateBytes?
                    options.verificationPrivateBytes(pref.display):controller->PrivateBytes(pref.display);
                if(bytes){
                    lastPrivate[pref.display]=bytes;
                    const bool hidden=inactive||pref.paused||automaticPause.count(pref.display);
                    if(bytes>=(hidden?MpvSoftMemoryLimit:MpvHardMemoryLimit)){
                        diag::Log("wallpaper","display "+std::to_string(pref.display)+" player at "+std::to_string(bytes>>20)+
                            " MB private, restarting ("+(hidden?"hidden":"visible")+")");
                    }
                    if(bytes>=(hidden?MpvSoftMemoryLimit:MpvHardMemoryLimit)&&GetTickCount64()>=retryAfter[pref.display]){
                        RecoveryAttempt(pref.display,GetTickCount64());
                        // Recover preserves the player's pause state. Keep its automatic
                        // ownership too, so the next poll can resume it even when the
                        // covering app, lock or display-off condition ended mid-restart.
                        const auto refreshGeneration=gpuRefreshGeneration.load();
                        if(controller->Recover(pref.display)){
                            lastPlayerRebuildAt[pref.display]=GetTickCount64();
                            lastPlayerGpuGeneration[pref.display]=refreshGeneration;pendingGpuRefresh.erase(pref.display);
                        }else errors[pref.display]=controller->LastError();
                        changed=true;continue;
                    }
                }
            }
            // A web page paints after playback starts; capture its still then.
            // ApplySignInStill returns at once once the current key is stored.
            if(web&&!pref.paused&&!shouldPause)ApplySignInStill(pref);
        }
        UpdateResourceMonitor();
        Heartbeat();
        ReleaseMedia();if(changed)Publish();
    }
    // Windows shows its own desktop wallpaper from sign-in until Sillune starts.
    // Make that a still of the Sillune wallpaper (a video's first frame or a web
    // page's preview), so the desktop looks right at once and the live wallpaper
    // simply takes over. The desktop glass also samples this wallpaper behind
    // the widgets. frames.json keeps which still each display has and the user's
    // own wallpaper, put back when the Sillune wallpaper is removed.
    fs::path FramesDirectory()const{return fs::u8path(options.root)/"frames";}
    Json& Frames(){
        if(!framesLoaded){
            framesLoaded=true;
            std::ifstream in(FramesDirectory()/"frames.json",std::ios::binary);
            frames=in?Json::parse(in,nullptr,false):Json::object();
            if(!frames.is_object())frames=Json::object();
        }
        return frames;
    }
    void SaveFrames(){
        std::error_code fsError;fs::create_directories(FramesDirectory(),fsError);
        const auto file=FramesDirectory()/"frames.json",temp=FramesDirectory()/"frames.json.tmp";
        {std::ofstream out(temp,std::ios::binary|std::ios::trunc);out<<Frames().dump(2);if(!out)return;}
        MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING);
    }
    void ApplySignInStill(const sillune::wallpaper::PlaybackPreference& pref){
        if(options.verification)return;
        const auto stored=library.Find(pref.wallpaperId);
        if(!stored)return;
        // The desktop glass samples the desktop host, which shows the Windows
        // wallpaper rather than Sillune's host window. Keep that wallpaper a
        // still of the current media so the backdrop behind the organizer and
        // widgets follows every kind: mpv saves a frame, WebView2 a preview of
        // the page once it has painted.
        const bool web=stored->item.kind==sillune::wallpaper::MediaKind::Web;
        const auto display=std::find_if(displays.begin(),displays.end(),[&](const auto& d){return d.id==pref.display;});
        if(display==displays.end())return;
        const auto key=pref.wallpaperId+(pref.cover?"|cover":"|fit");
        auto& entry=Frames()[std::to_string(pref.display)];
        if(!entry.is_object())entry=Json::object();
        std::error_code fsError;
        const auto current=fs::u8path(entry.value("image",std::string{}));
        if(entry.value("key",std::string{})==key&&!current.empty()&&fs::is_regular_file(current,fsError))return;
        fs::create_directories(FramesDirectory(),fsError);
        // A new name per still: Windows keeps its cached copy for an unchanged path.
        const auto stamp=std::to_string(GetTickCount64());
        const auto image=FramesDirectory()/("display-"+std::to_string(pref.display)+"-"+stamp+".jpg");
        const bool saved=web?(webController&&webController->SavePreview(pref.display,image.wstring())):
            controller->SaveFrame(pref.display,image.wstring());
        if(!saved||!fs::is_regular_file(image,fsError)){
            // A page usually has not painted on the first attempt; Poll retries
            // quietly, so only a real capture failure is worth a line.
            const std::string reason=web?(webController?webController->LastError():std::string{}):controller->LastError();
            if(!web||!reason.empty())diag::Log("wallpaper","display "+std::to_string(pref.display)+" sign-in still not captured: "+reason);
            return;
        }
        if(!entry.contains("original")){
            const auto original=net::SystemWallpaper(display->bounds);
            const auto path=original?Utf8(*original):std::string{};
            // Never remember one of Sillune's own stills as the user's wallpaper.
            entry["original"]=path.find(FramesDirectory().u8string())==0?std::string{}:path;
        }
        if(!net::SetSystemWallpaper(display->bounds,image.wstring(),pref.cover)){
            fs::remove(image,fsError);
            diag::Log("wallpaper","display "+std::to_string(pref.display)+" sign-in still could not be set as the Windows wallpaper");
            return;
        }
        if(!current.empty()&&current!=image)fs::remove(current,fsError);
        entry["key"]=key;entry["image"]=image.u8string();
        SaveFrames();
        diag::Log("wallpaper","display "+std::to_string(pref.display)+" sign-in still set to "+pref.wallpaperId);
    }
    // Puts the user's own Windows wallpaper back (one display, or all of them).
    void RestoreSystemWallpaper(std::optional<std::uint64_t> only={}){
        if(options.verification)return;
        auto& all=Frames();
        bool changed=false;
        for(auto item=all.begin();item!=all.end();){
            const auto id=std::strtoull(item.key().c_str(),nullptr,10);
            if(only&&*only!=id){++item;continue;}
            const auto display=std::find_if(displays.begin(),displays.end(),[&](const auto& d){return d.id==id;});
            const auto original=item.value().is_object()?item.value().value("original",std::string{}):std::string{};
            const auto image=item.value().is_object()?item.value().value("image",std::string{}):std::string{};
            std::error_code fsError;
            if(display!=displays.end()&&!original.empty()&&fs::is_regular_file(fs::u8path(original),fsError))
                net::SetSystemWallpaper(display->bounds,Wide(original),true);
            if(!image.empty())fs::remove(fs::u8path(image),fsError);
            item=all.erase(item);changed=true;
        }
        if(changed)SaveFrames();
    }
    void UpdateResourceMonitor() {
        if(!resourceMonitor||!controller)return;
        Json context=Json::array();
        for(const auto& pref:preferences.displays){
            const bool web=IsWebWallpaper(pref.display);
            // Web wallpapers report the shared browser process; its identity is
            // what the resource sampler resolves for every display in the view.
            std::optional<MpvPlayerIdentity> identity;
            if(web){
                if(webController) {
                    const auto browser=webController->BrowserIdentity();
                    if(browser)identity=MpvPlayerIdentity{static_cast<DWORD>(browser->first),browser->second};
                }
            }else identity=controller->PlayerIdentity(pref.display);
            const auto pausedAt=systemPausedSince.find(pref.display);
            const bool systemPaused=Inactive()||(pausedAt!=systemPausedSince.end()&&pausedAt->second!=0);
            // A stable opaque grouping key, without local names or media URLs.
            std::uint64_t wallpaperKey=14695981039346656037ull;
            for(const unsigned char byte:pref.wallpaperId){wallpaperKey^=byte;wallpaperKey*=1099511628211ull;}
            const auto failure=errors.find(pref.display);
            const auto code=failure==errors.end()?std::string{}:failure->second;
            const bool running=DisplayActive(pref.display);
            context.push_back({{"displayId",std::to_string(pref.display)},
                {"wallpaperId",std::to_string(wallpaperKey)},
                {"pid",identity?identity->pid:DWORD{0}},
                {"createdFileTime",identity?std::to_string(identity->createdFileTime):"0"},
                {"state",!code.empty()?"failed":parked.count(pref.display)?"parked":running?
                    (pref.paused||systemPaused?"paused":"playing"):"stopped"},
                {"manualPaused",pref.paused},{"systemPaused",systemPaused},
                {"parked",parked.count(pref.display)!=0},{"error",code}});
        }
        resourceMonitor->Update(std::move(context));
    }
    // One line every ten minutes, alongside the separate bounded minute history.
    void Heartbeat() {
        const auto now=GetTickCount64();
        if(lastHeartbeat&&now-lastHeartbeat<HeartbeatMs)return;
        lastHeartbeat=now;
        std::string line;
        for(const auto& pref:preferences.displays){
            std::string status;
            if(parked.count(pref.display))status="parked";
            else if(IsWebWallpaper(pref.display)) {
                status=webController&&webController->IsActive(pref.display)?
                    std::to_string(webController->PrivateBytes(pref.display)>>20)+"MB web":"web stopped";
            } else if(controller->IsRunning(pref.display)) {
                status=std::to_string(controller->PrivateBytes(pref.display)>>20)+"MB "+
                    controller->PlaybackDiagnostics(pref.display);
            } else status="stopped";
            line+=" display "+std::to_string(pref.display)+"="+pref.wallpaperId+" "+status+
                (pref.paused||automaticPause.count(pref.display)?" paused":"");
        }
        if(!line.empty())diag::Log("wallpaper","heartbeat"+line+(locked?" locked":"")+
            (suspended?" suspended":"")+(displayOff?" display-off":""));
    }
    void RunActor() {
        const auto historyDirectory=!options.verification?diag::Directory():
            options.verificationParent?fs::u8path(options.verificationResourceHistoryDirectory):fs::path{};
        if(!historyDirectory.empty())try{resourceMonitor=std::make_unique<WallpaperResourceMonitor>(historyDirectory,
            options.verification?options.verificationResourceHistoryIntervalMilliseconds:60000);}catch(...){}
        controller=std::make_unique<MpvProcessController>(options.executable,options.verificationParent);
        controller->SetCancellation(&stopping);
        webController=std::make_unique<WebWallpaperController>(options.verificationParent);
        if(controller->SetBalancedMode(options.balancedMode)) {
            std::lock_guard<std::mutex> lock(queueMutex);
            balancedMode=options.balancedMode;balancedConfirmed=true;
            ConfirmUnchangedBalancedRequests();
        }
        std::error_code ec;playerAvailable=!options.executable.empty()&&fs::is_regular_file(options.executable,ec);
        library.SetProtectedResolver([this](const auto& entry){return ResolveProtected(entry);});
        const auto loaded=library.Load();
        if(!loaded.ok){error=loaded.error;writable=false;loadStatus="failed";}
        const auto config=preferencesStore.Load(SettingsPath());
        preferences=config.value;writable=writable&&config.writable;
        loadStatus=writable?(library.Recovered()?"recovered":config.status):"failed";
        // Playback first: the saved wallpaper needs only the local library. The
        // online catalog cache (megabytes of JSON) is for the manager page.
        displays=EnumerateMpvDisplays();desktopWaitUntil=GetTickCount64()+DesktopWaitMs;
        for(const auto& pref:preferences.displays) {
            if(stopping)break;
            if(std::any_of(displays.begin(),displays.end(),[&](const auto& d){return d.id==pref.display;})) {
                StartPlayback(pref);
                retryAfter[pref.display]=GetTickCount64()+(errors[pref.display]=="MPV_DESKTOP_NOT_READY"?DesktopRetryMs:5000);
            }
        }
        const auto cached=catalogCache.Load();
        if(cached.ok&&cached.found) {
            catalog=catalogCache.Items();catalogStatus="ready";catalogError="WALLPAPER_CATALOG_CACHED";
            imageCatalogKnown=catalogCache.HasImageCatalog();videoCatalogKnown=catalogCache.HasVideoCatalog();
        }else if(!cached.ok)catalogError=cached.error;
        Publish();
        initializing=false;
        if(!work&&!NotificationPending())Publish();
        while(!stopping) {
            const auto wait=preferences.displays.empty()?INFINITE:WaitingForDesktop()?static_cast<DWORD>(DesktopRetryMs):2000;
            MsgWaitForMultipleObjects(1,&wake,FALSE,wait,QS_ALLINPUT);
            MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}
            std::deque<Job> pending;
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                // Terminal callbacks have reserved capacity, not priority:
                // earlier Stop/Cancel jobs must precede a completed download.
                while(!jobs.empty()||!completions.empty()) {
                    auto& source=jobs.empty()?completions:completions.empty()?jobs:
                        jobs.front().sequence<completions.front().sequence?jobs:completions;
                    pending.push_back(std::move(source.front()));source.pop_front();
                }
            }
            for(auto& job:pending){if(stopping)break;job.run();--pendingCommands;}
            if(rejected.exchange(false)&&!stopping){error="WALLPAPER_BUSY";Publish();}
            if(!stopping)Poll();
            // A page can close while a command is queued. Notify again after
            // the final command finishes so Shell can reevaluate keep-alive.
            if(!stopping&&!pending.empty()&&!pendingCommands&&!work&&!NotificationPending())Publish();
        }
        cancel=true;if(network.joinable())network.join();
        for(auto id:ActiveDisplays())StopDisplay(id);
        UpdateResourceMonitor();resourceMonitor.reset();
        media.Stop();mediaUrls.clear();webController.reset();controller.reset();work=false;pendingCommands=0;initializing=false;
    }
    bool Restore() {
        if(stopping)return false;
        if(actor.joinable())return true;
        if(options.root.empty())return false;
        std::error_code ec;fs::create_directories(fs::u8path(options.root)/"media",ec);if(ec)return false;
        wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!wake)return false;
        actorFinished=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!actorFinished){CloseHandle(wake);wake=nullptr;return false;}
        WNDCLASSEXW klass{};klass.cbSize=sizeof(klass);klass.hInstance=instance;klass.lpfnWndProc=WindowProc;
        klass.lpszClassName=L"SilluneNativeWallpaperSession";
        if(!RegisterClassExW(&klass)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){
            CloseHandle(wake);wake=nullptr;CloseHandle(actorFinished);actorFinished=nullptr;return false;
        }
        window=CreateWindowExW(0,klass.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,this);
        if(!window){
            CloseHandle(wake);wake=nullptr;CloseHandle(actorFinished);actorFinished=nullptr;return false;
        }
        if(!options.verification) {
            WTSRegisterSessionNotification(window,NOTIFY_FOR_THIS_SESSION);
            power=RegisterPowerSettingNotification(window,&GUID_CONSOLE_DISPLAY_STATE,DEVICE_NOTIFY_WINDOW_HANDLE);
        }
        initializing=true;
        try{
            std::lock_guard<std::mutex> lock(queueMutex);
            acceptingBalanced=true;
            actor=std::thread([this] {
            try{RunActor();}catch(...){
                {
                    std::lock_guard<std::mutex> lock(queueMutex);
                    CancelBalancedRequests();
                }
                cancel=true;if(network.joinable())network.join();
                if(playerRuntime.joinable())playerRuntime.join();
                error="WALLPAPER_RUNTIME_FAILED";work=false;pendingCommands=0;initializing=false;
                for(auto id:ActiveDisplays())StopDisplay(id);
                resourceMonitor.reset();
                media.Stop();mediaUrls.clear();
                try{Publish();}catch(...){}
                webController.reset();
                controller.reset();
            }
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                CancelBalancedRequests();
            }
            SetEvent(actorFinished);
        });}catch(...){Shutdown();return false;}
        return true;
    }
    void Shutdown() {
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            stopping=true;cancel=true;CancelBalancedRequests();if(wake)SetEvent(wake);
        }
        if(actor.joinable()) {
            // Destroying an actor-owned child can synchronously notify its
            // UI-thread parent. A plain join would block both threads.
            // Only service sent messages; do not reenter page/timer callbacks
            // or consume WM_QUIT while ownership is being torn down.
            while(MsgWaitForMultipleObjectsEx(1,&actorFinished,INFINITE,QS_SENDMESSAGE,
                MWMO_INPUTAVAILABLE)!=WAIT_OBJECT_0) {
                MSG sent{};PeekMessageW(&sent,nullptr,0,0,PM_NOREMOVE|PM_QS_SENDMESSAGE);
            }
            actor.join();
        }
        if(network.joinable())network.join();
        if(playerRuntime.joinable())playerRuntime.join();
        if(assetProxy){assetProxy->Stop();assetProxy.reset();}
        media.Stop();work=false;pendingCommands=0;initializing=false;
        if(power){UnregisterPowerSettingNotification(power);power=nullptr;}
        if(window){WTSUnRegisterSessionNotification(window);DestroyWindow(window);window=nullptr;}
        if(wake){CloseHandle(wake);wake=nullptr;}
        if(actorFinished){CloseHandle(actorFinished);actorFinished=nullptr;}
        std::lock_guard<std::mutex> lock(queueMutex);jobs.clear();completions.clear();
    }
};
WallpaperSession::WallpaperSession(HINSTANCE instance,WallpaperSessionOptions options,Notify notify)
    :impl_(std::make_unique<Impl>(instance,std::move(options),std::move(notify))){}
WallpaperSession::~WallpaperSession(){Shutdown();}
bool WallpaperSession::Restore(){return impl_->Restore();}
void WallpaperSession::SetGameIdle(bool idle){
    const auto now=GetTickCount64();
    const auto until=impl_->gameIdleUntil.exchange(idle ? now+Impl::GameLeaseMs : 0);
    if ((until>now)!=idle && impl_->wake) SetEvent(impl_->wake);
}
bool WallpaperSession::SetBalancedMode(bool enabled){return impl_->SetBalancedMode(enabled);}
void WallpaperSession::HandlePage(const ui::WallpaperPageCommand& command,HWND owner) {
    if(impl_->stopping)return;
    if(command.action==Action::Cancel){++impl_->importCancellation;impl_->cancel=true;}
    std::string path;
    if(command.action==Action::Import){if(!impl_->options.verification)path=ChooseMedia(owner);}
    else if(command.action==Action::ImportWeb){if(!impl_->options.verification)path=ChooseWebFolder(owner);}
    const auto requestCancellation=impl_->importCancellation.load();
    impl_->Enqueue([self=impl_.get(),command,path=std::move(path),requestCancellation]{
        self->Command(command,path,requestCancellation);
    });
}
bool WallpaperSession::CycleWallpaper(bool random){
    if(impl_->stopping)return false;
    return impl_->Enqueue([self=impl_.get(),random]{self->Cycle(random);});
}
void WallpaperSession::HandleDroppedFiles(std::vector<std::wstring> paths) {
    if(impl_->stopping||paths.empty())return;
    const auto requestCancellation=impl_->importCancellation.load();
    std::vector<std::string> imported;
    imported.reserve(paths.size());
    for(const auto& path:paths) {
        // Keep invalid inputs in order so the worker reports the first error.
        imported.push_back(path.size()>32767?std::string{}:Utf8(path));
    }
    impl_->Enqueue([self=impl_.get(),imported=std::move(imported),requestCancellation]{
        self->ImportFiles(std::move(imported),requestCancellation);
    });
}
std::wstring WallpaperSession::State()const{return impl_->Snapshot();}
std::wstring WallpaperSession::MediaDirectory()const {
    return impl_->options.root.empty()?std::wstring{}:(fs::u8path(impl_->options.root)/"media").wstring();
}
bool WallpaperSession::HasWork()const{return impl_->work||impl_->initializing||impl_->pendingCommands!=0;}
void WallpaperSession::Shutdown(){impl_->Shutdown();}
}
