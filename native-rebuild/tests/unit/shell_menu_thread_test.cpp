// Checks the shell-menu thread: tasks run on exactly one other thread, one at
// a time, in the order they were posted, inside an OLE single-threaded
// apartment. Shell extensions rely on all four.
#include "platform/windows/widget_ui/ShellMenuThread.h"

#include <windows.h>
#include <objbase.h>

#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
constexpr int kTaskCount = 24;
}

int main()
{
	using sillune::platform::windows::ShellMenuThread;
	const DWORD uiThread = GetCurrentThreadId();
	std::atomic<int> active{ 0 };
	std::atomic<int> highestActive{ 0 };
	std::atomic<int> finished{ 0 };
	std::atomic<bool> apartmentReady{ true };
	std::atomic<bool> stayedOffUiThread{ true };
	std::mutex orderLock;
	std::vector<int> order;

	for (int task = 0; task < kTaskCount; ++task)
	{
		const bool posted = ShellMenuThread::Post([&, task] {
			const int running = ++active;
			int highest = highestActive.load();
			while (running > highest && !highestActive.compare_exchange_weak(highest, running)) {}
			if (GetCurrentThreadId() == uiThread) stayedOffUiThread = false;
			// CO_E_NOTINITIALIZED here means the apartment was never entered.
			APTTYPE type{};
			APTTYPEQUALIFIER qualifier{};
			// The first single-threaded apartment in a process is reported as
			// the main STA; both kinds are single-threaded.
			if (CoGetApartmentType(&type, &qualifier) != S_OK ||
				(type != APTTYPE_STA && type != APTTYPE_MAINSTA)) apartmentReady = false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			{
				std::lock_guard lock(orderLock);
				order.push_back(task);
			}
			--active;
			++finished;
		});
		if (!posted)
		{
			std::cerr << "FAIL task " << task << " was not accepted\n";
			return 1;
		}
	}

	const ULONGLONG deadline = GetTickCount64() + 5000;
	while (finished.load() < kTaskCount && GetTickCount64() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(2));

	int failures = 0;
	if (finished.load() != kTaskCount)
	{
		std::cerr << "FAIL only " << finished.load() << " of " << kTaskCount << " tasks ran\n";
		++failures;
	}
	if (!apartmentReady)
	{
		std::cerr << "FAIL tasks did not run inside an OLE STA\n";
		++failures;
	}
	if (!stayedOffUiThread)
	{
		std::cerr << "FAIL a task ran on the posting thread\n";
		++failures;
	}
	if (highestActive.load() != 1)
	{
		std::cerr << "FAIL tasks overlapped (" << highestActive.load() << " at once)\n";
		++failures;
	}
	if (order.size() == kTaskCount)
	{
		for (int index = 0; index < kTaskCount; ++index)
		{
			if (order[index] == index) continue;
			std::cerr << "FAIL task " << index << " ran at position " << order[index] << '\n';
			++failures;
			break;
		}
	}
	if (failures) return 1;
	std::cout << "PASS shell menu thread: serial, ordered, one STA\n";
	return 0;
}
