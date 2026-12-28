#pragma once
#include <windows.h>
#include <cstdio>

#include <olectl.h>

namespace tsm
{
	inline constexpr GUID TapClsid =
		{ 0x36162bd3, 0x3531, 0x4131, { 0x9b, 0x8b, 0x7f, 0xb1, 0xa9, 0x91, 0xef, 0x51 } };

	enum class ExplorerWake { Stop, Refresh, Timeout };

	// Keep the registration result alive in Explorer. The monitor can time out,
	// exit or be relaunched while the original watcher is still starting.
	struct ExplorerSignals
	{
		HANDLE ready = nullptr, failed = nullptr, refresh = nullptr;
		static HANDLE Signal(DWORD pid, bool success, bool create)
		{
			wchar_t name[80]{};
			swprintf_s(name, L"Local\\TranslucentSM.Explorer.%lu.%s", pid, success ? L"Ready" : L"Failed");
			return create ? CreateEventW(nullptr, TRUE, FALSE, name) : OpenEventW(SYNCHRONIZE, FALSE, name);
		}
		// Only the resident worker creates this auto-reset event. A second
		// launch can wake it without loading another copy of the DLL.
		static HANDLE RefreshEvent(DWORD pid, bool create)
		{
			wchar_t name[80]{};
			swprintf_s(name, L"Local\\TranslucentSM.Explorer.%lu.Refresh", pid);
			return create ? CreateEventW(nullptr, FALSE, FALSE, name) : OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
		}
		static bool RequestRefresh(DWORD pid)
		{
			HANDLE signal = RefreshEvent(pid, false);
			if (!signal) return false;
			const bool requested = SetEvent(signal) != FALSE;
			CloseHandle(signal);
			return requested;
		}
		explicit ExplorerSignals(DWORD pid, bool resident = false)
			: ready(Signal(pid, true, true)), failed(Signal(pid, false, true)),
			  refresh(resident ? RefreshEvent(pid, true) : nullptr) {}
		ExplorerSignals(ExplorerSignals const&) = delete;
		ExplorerSignals& operator=(ExplorerSignals const&) = delete;
		~ExplorerSignals()
		{
			if (ready) CloseHandle(ready);
			if (failed) CloseHandle(failed);
			if (refresh) CloseHandle(refresh);
		}
		void Begin() const
		{
			if (ready) ResetEvent(ready);
			if (failed) ResetEvent(failed);
		}
		ExplorerWake Wait(HANDLE stop, DWORD delay) const
		{
			const HANDLE events[] = { stop, refresh };
			const auto reason = WaitForMultipleObjects(ARRAYSIZE(events), events, FALSE, delay);
			if (reason == WAIT_TIMEOUT) return ExplorerWake::Timeout;
			return reason == WAIT_OBJECT_0 + 1 ? ExplorerWake::Refresh : ExplorerWake::Stop;
		}
		void Complete(HRESULT hr) const
		{
			if (!ready || !failed) return;
			ResetEvent(SUCCEEDED(hr) ? failed : ready);
			SetEvent(SUCCEEDED(hr) ? ready : failed);
		}

		enum class Status { Legacy, Pending, Failed, Ready };
		static Status Check(DWORD pid)
		{
			HANDLE signal = Signal(pid, true, false);
			if (!signal) return GetLastError() == ERROR_FILE_NOT_FOUND ? Status::Legacy : Status::Pending;
			const bool done = WaitForSingleObject(signal, 0) == WAIT_OBJECT_0;
			CloseHandle(signal);
			if (done) return Status::Ready;
			signal = Signal(pid, false, false);
			if (!signal) return Status::Pending;
			const bool error = WaitForSingleObject(signal, 0) == WAIT_OBJECT_0;
			CloseHandle(signal);
			return error ? Status::Failed : Status::Pending;
		}
	};

	inline bool RetryableXamlError(HRESULT hr)
	{
		return hr == E_UNEXPECTED || hr == E_PENDING || hr == RPC_E_CALL_REJECTED ||
			hr == RPC_E_SERVERCALL_RETRYLATER || hr == HRESULT_FROM_WIN32(ERROR_NOT_READY) ||
			hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_RETRY);
	}

	inline bool NeedsManualRefresh(HRESULT hr)
	{
		return hr == E_ACCESSDENIED || hr == E_NOINTERFACE ||
			hr == HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME);
	}

	// Shell_TrayWnd exists before Explorer has finished creating its XAML
	// islands. Only delay a young shell, never an established desktop.
	inline DWORD TaskbarStartupDelay(ULONGLONG created, ULONGLONG now)
	{
		if (now < created) return 0;
		const auto age = (now - created) / 10000; // FILETIME ticks to ms
		return age < 4000 ? 4000 - static_cast<DWORD>(age) : 0;
	}

	// Explorer can create the taskbar before its XAML endpoint. Revisit the
	// first endpoint on each pass. Only an explicitly missing endpoint permits
	// trying another XAML instance in the same Explorer process.
	template<class Connect, class Wait>
	HRESULT ConnectTaskbar(Connect connect, Wait wait)
	{
		constexpr DWORD delays[] = { 0, 250, 500, 750, 1000, 1500, 2000 };
		HRESULT hr = HRESULT_FROM_WIN32(ERROR_NOT_READY);
		for (unsigned pass = 0; pass < ARRAYSIZE(delays); ++pass)
		{
			if (delays[pass] && !wait(delays[pass])) return E_ABORT;
			const unsigned count = pass < 2 ? 1 : 4;
			for (unsigned number = 1; number <= count; ++number)
			{
				hr = connect(number);
				if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
			}
			if (!RetryableXamlError(hr)) break;
		}
		return hr;
	}

	// A failed Advise can still leave a live callback after replaying only
	// part of a tree. Check for fresh activity before revoking that callback.
	template<class Subscribe, class Revoke, class Activity, class Wait>
	HRESULT RegisterWatcher(Subscribe subscribe, Revoke revoke, Activity activity, Wait wait)
	{
		// Slow hosts can still be initializing after the launcher's timeout.
		// Keep one subscription worker per site and back off until cancellation.
		constexpr DWORD delays[] = { 250, 750, 1500, 3000, 15000, 60000 };
		unsigned index = 0;
		for (;;)
		{
			const auto start = activity();
			const HRESULT hr = subscribe();
			if (!RetryableXamlError(hr)) return hr;
			const auto before = activity();
			if (!wait(delays[index])) return E_ABORT;
			if (index + 1 < ARRAYSIZE(delays)) ++index;
			if (activity() != before) return S_OK;
			if (before != start)
			{
				const auto result = revoke();
				if (FAILED(result) && result != CONNECT_E_NOCONNECTION &&
					result != HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return hr;
			}
		}
	}

	struct ExplorerActivity { unsigned callbacks, panels; };

	// Explorer can report success before the tray exists, or replay part of
	// the tree and fail. Keep exactly one owner of Advise/Unadvise. A relaunch
	// requests a fresh replay even if the previous call reported success.
	template<class Subscribe, class Revoke, class Activity, class Wait, class Report>
	void WatchExplorer(Subscribe subscribe, Revoke revoke, Activity activity, Wait wait, Report report)
	{
		constexpr DWORD retry[] = { 500, 1000, 2000, 5000, 10000 };
		unsigned failures = 0, emptyReplays = 0;
		bool subscribed = false;
		for (;;)
		{
			if (subscribed)
			{
				const auto hr = revoke();
				if (FAILED(hr) && hr != CONNECT_E_NOCONNECTION && hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
				{
					// Never stack callbacks when revocation is uncertain.
					report(hr);
					if (wait(10000) == ExplorerWake::Stop) return;
					continue;
				}
			}
			const auto start = activity();
			const HRESULT hr = subscribe();
			const auto before = activity();
			subscribed = SUCCEEDED(hr) || before.callbacks != start.callbacks;
			report(hr);

			DWORD delay = INFINITE;
			if (FAILED(hr))
			{
				// Permission and interface failures need an explicit recheck.
				if (!NeedsManualRefresh(hr)) delay = retry[failures];
				if (failures + 1 < ARRAYSIZE(retry)) ++failures;
			}
			else
			{
				failures = 0;
				// Some builds create both panels lazily. Limit automatic
				// replays of a successful but empty subscription.
				if (before.panels == start.panels && emptyReplays < 2)
					delay = ++emptyReplays * 5000;
			}

			auto wake = wait(delay);
			const auto after = activity();
			if (after.callbacks != before.callbacks) subscribed = true;
			if (wake == ExplorerWake::Timeout && after.panels != before.panels)
			{
				// Only new tray or input-switcher activity counts here.
				// Unrelated shell updates cannot rescue a partial replay.
				if (FAILED(hr)) report(S_OK);
				wake = wait(INFINITE);
			}
			if (wake == ExplorerWake::Stop) return;
			if (wake == ExplorerWake::Refresh) failures = emptyReplays = 0;
		}
	}

	using InitializeDiagnostics = HRESULT(*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, CLSID, LPCWSTR);
}
