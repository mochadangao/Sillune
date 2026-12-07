#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
namespace sillune::platform::windows {
// Per-owner icon working-set budget, shared as an implementation by the Dock,
// launchpad and organizer. Large organizers request a viewport-sized subset;
// this is a bitmap/queue budget, never a collection item limit.
inline constexpr std::size_t MaxIconPaths = 256;
unsigned OrganizerIconPixelsForDpi(unsigned dpi);
std::shared_ptr<const WidgetBitmap> ReadOrganizerIcon(const std::wstring&,const std::atomic_bool& cancelled,
    unsigned pixelSize=64,std::uint32_t options=0);
// Independent feature resource. Paint only reads immutable pixels; Shell
// extraction runs serially in a disposable process, never the material layer.
// The worker exits after each finite batch; cached pixels need no idle thread.
class OrganizerIconCache final {
public:
    using Loader=std::function<std::shared_ptr<const WidgetBitmap>(const std::wstring&,const std::atomic_bool&,unsigned pixelSize)>;
    using Notify=std::function<void()>;
    // Recent mode retains other tabs' completed icons in a bounded LRU cache.
    // Default mode keeps only wanted paths, as used by the Dock.
    explicit OrganizerIconCache(Loader={},bool keepRecent=false,std::uint32_t options=0);
    ~OrganizerIconCache();
    OrganizerIconCache(const OrganizerIconCache&)=delete;
    OrganizerIconCache& operator=(const OrganizerIconCache&)=delete;
    // UI-owner calls are serialized. Notify runs on the worker and may only
    // post a notification; it must not call SetPaths/Stop.
    // A size change refreshes each path once while retaining its old visible
    // bitmap. Completed paths keep only one bitmap, not one per historical DPI.
    // Input order is load priority. Recent mode retains at most MaxIconPaths
    // completed paths; current paths are protected from eviction.
    bool SetPaths(const std::vector<std::wstring>&,Notify,unsigned pixelSize=64);
    // Explicit owner polling: two delayed recovery batches, then stop until
    // the wanted paths/DPI change. Successful icons are never re-extracted.
    bool RetryMissing();
    std::shared_ptr<const WidgetBitmap> Find(const std::wstring&)const;
    std::size_t CachedPaths()const;
    // Stop pending extraction and callbacks while keeping the bounded completed
    // bitmap cache for a quick feature off/on cycle. Stop still releases it all.
    void Suspend();
    void Stop();
    static unsigned ActiveWorkers();
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
