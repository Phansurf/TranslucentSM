#pragma once
#include <windows.h>
#include <cstdio>

#include <olectl.h>

namespace tsm
{
	inline constexpr GUID TapClsid =
		{ 0x36162bd3, 0x3531, 0x4131, { 0x9b, 0x8b, 0x7f, 0xb1, 0xa9, 0x91, 0xef, 0x51 } };

	// Keep the registration result alive in Explorer. The monitor can time out,
	// exit or be relaunched while the original watcher is still starting.
	struct ExplorerSignals
	{
		HANDLE ready = nullptr, failed = nullptr;
		static HANDLE Signal(DWORD pid, bool success, bool create)
		{
			wchar_t name[80]{};
			swprintf_s(name, L"Local\\TranslucentSM.Explorer.%lu.%s", pid, success ? L"Ready" : L"Failed");
			return create ? CreateEventW(nullptr, TRUE, FALSE, name) : OpenEventW(SYNCHRONIZE, FALSE, name);
		}
		explicit ExplorerSignals(DWORD pid) : ready(Signal(pid, true, true)), failed(Signal(pid, false, true)) {}
		ExplorerSignals(ExplorerSignals const&) = delete;
		ExplorerSignals& operator=(ExplorerSignals const&) = delete;
		~ExplorerSignals()
		{
			if (ready) CloseHandle(ready);
			if (failed) CloseHandle(failed);
		}
		void Complete(HRESULT hr) const
		{
			if (!ready || !failed) return;
			ResetEvent(SUCCEEDED(hr) ? failed : ready);
			SetEvent(SUCCEEDED(hr) ? ready : failed);
		}

		enum class Status { Legacy, Pending, Ready };
		static Status Check(DWORD pid)
		{
			HANDLE signal = Signal(pid, true, false);
			if (!signal) return GetLastError() == ERROR_FILE_NOT_FOUND ? Status::Legacy : Status::Pending;
			const bool done = WaitForSingleObject(signal, 0) == WAIT_OBJECT_0;
			CloseHandle(signal);
			return done ? Status::Ready : Status::Pending;
		}
	};

	inline bool RetryableXamlError(HRESULT hr)
	{
		return hr == E_UNEXPECTED || hr == E_PENDING || hr == RPC_E_CALL_REJECTED ||
			hr == RPC_E_SERVERCALL_RETRYLATER || hr == HRESULT_FROM_WIN32(ERROR_NOT_READY) ||
			hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_RETRY);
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

	using InitializeDiagnostics = HRESULT(*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, CLSID, LPCWSTR);
}
