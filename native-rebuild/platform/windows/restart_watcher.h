#pragma once

#include <windows.h>

namespace sillune::platform::windows {

// Starts a detached watcher that waits for this shell process to exit, then
// launches a fresh interactive shell. False means the watcher could not be
// created; the caller must keep running instead of exiting.
bool StartRestartWatcher();

// Watcher-process entry point: waits for pid, then launches the shell without
// the watcher switch. Returns the watcher's exit code.
int WaitThenRestartShell(DWORD pid);

}  // namespace sillune::platform::windows
