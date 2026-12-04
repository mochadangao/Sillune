#pragma once
#include <functional>

namespace sillune::platform::windows
{
// One process-lifetime single-threaded apartment for Explorer's context menu.
//
// QueryContextMenu loads third-party shell extensions and takes hundreds of
// milliseconds, and the IContextMenu it returns belongs to the apartment that
// created it. The organizer therefore builds that menu here instead of on the
// UI thread, and invokes the selected command here as well. Tasks run in
// posting order, one at a time.
class ShellMenuThread
{
public:
	// Runs task on the shell thread after every task posted before it.
	// Thread-safe; posts are delivered while a modal menu loop is running.
	// Returns false only when the thread could not be started, in which case
	// the task never runs.
	static bool Post(std::function<void()> task);
};
}
