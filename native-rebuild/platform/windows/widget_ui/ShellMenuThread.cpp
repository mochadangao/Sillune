#include "StdAfx.h"
#include "platform/windows/widget_ui/ShellMenuThread.h"

#include <ole2.h>

#include <deque>
#include <mutex>

namespace sillune::platform::windows
{
namespace
{
// Deliberately never destroyed: the thread runs until the process exits, and a
// static destructor must not race with it. The leak is one object per process.
struct ShellThreadState
{
	std::mutex lock;
	std::deque<std::function<void()>> tasks;
	HANDLE queueEvent = nullptr;
	HANDLE started = nullptr;
	bool failed = false;
};

ShellThreadState& State()
{
	static ShellThreadState* state = new ShellThreadState();
	return *state;
}

// Runs queued tasks one at a time, pumping the apartment's messages between
// them. Errors stay inside the tasks: an exception must not end the thread.
void RunTasks()
{
	ShellThreadState& state = State();
	std::deque<std::function<void()>> batch;
	{
		std::lock_guard lock(state.lock);
		batch.swap(state.tasks);
		// Reset under the lock after the swap: a task posted from now on sets
		// the event again, so no wake-up is lost.
		if (state.tasks.empty()) ResetEvent(state.queueEvent);
	}
	for (const auto& task : batch) task();
}

DWORD WINAPI ThreadProc(void*)
{
	ShellThreadState& state = State();
	// Shell extensions were written for an OLE single-threaded apartment and
	// expect clipboard and drag-drop support; OleInitialize provides both.
	if (FAILED(OleInitialize(nullptr)))
	{
		state.failed = true;
		SetEvent(state.started);
		return 1;
	}
	// The process is per-monitor DPI aware; extension windows created here
	// must use the same context to size themselves like the desktop's menu.
	SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	SetEvent(state.started);

	for (;;)
	{
		// Deliver to the apartment before waiting again: a task may post a COM
		// callback that only runs while messages are pumped.
		MSG message{};
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
		{
			if (message.message == WM_QUIT) return 0;
			TranslateMessage(&message);
			DispatchMessageW(&message);
		}
		const DWORD waited = MsgWaitForMultipleObjectsEx(1, &state.queueEvent, INFINITE,
			QS_ALLINPUT, MWMO_INPUTAVAILABLE);
		if (waited == WAIT_FAILED) return 1;
		// WAIT_OBJECT_0 is the queue; WAIT_OBJECT_0 + 1 means only messages
		// arrived. Running the drain either way is harmless and avoids a
		// stranded task between the two.
		RunTasks();
	}
}
}

bool ShellMenuThread::Post(std::function<void()> task)
{
	if (!task) return false;
	ShellThreadState& state = State();
	static std::once_flag startOnce;
	std::call_once(startOnce, [] {
		ShellThreadState& shared = State();
		shared.queueEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		shared.started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		if (!shared.queueEvent || !shared.started ||
			!CreateThread(nullptr, 0, ThreadProc, nullptr, 0, nullptr))
		{
			shared.failed = true;
			return;
		}
		// Wait until the apartment exists, so the first task cannot run
		// without OLE and the caller learns about a failed start.
		WaitForSingleObject(shared.started, 10000);
	});
	if (state.failed) return false;
	{
		std::lock_guard lock(state.lock);
		state.tasks.push_back(std::move(task));
	}
	SetEvent(state.queueEvent);
	return true;
}
}
