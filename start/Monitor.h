#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <cwchar>

namespace tsm
{
	enum class StylePresence { Missing, Loaded, Unknown };

	inline bool IsStyleModule(const wchar_t* module, const wchar_t* dll)
	{
		const auto slash = wcsrchr(dll, L'\\');
		return !_wcsicmp(module, L"StartTAP.dll") || !_wcsicmp(module, slash ? slash + 1 : dll);
	}

	// An upgrade can replace the file at the same path while the old image
	// is still mapped. Never register a second copy over a live shell host.
	// Check only for this project's module, including a configured /dllname.
	inline StylePresence CheckStylePresence(DWORD pid, const wchar_t* dll)
	{
		if (!pid) return StylePresence::Unknown;
		HANDLE modules = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
		if (modules == INVALID_HANDLE_VALUE) return StylePresence::Unknown;
		MODULEENTRY32W entry{};
		entry.dwSize = sizeof(entry);
		StylePresence result = StylePresence::Unknown;
		if (Module32FirstW(modules, &entry))
		{
			do
			{
				if (IsStyleModule(entry.szModule, dll))
				{
					result = StylePresence::Loaded;
					break;
				}
			} while (Module32NextW(modules, &entry));
			if (result != StylePresence::Loaded && GetLastError() == ERROR_NO_MORE_FILES)
				result = StylePresence::Missing;
		}
		CloseHandle(modules);
		return result;
	}

	inline constexpr auto StopMonitor = L"Local\\TranslucentSM.PanelMonitor.Stop";
	inline constexpr auto RefreshMonitor = L"Local\\TranslucentSM.PanelMonitor.Refresh";

	// The refresh event is also the ownership token. A second launch wakes
	// the current session without running a second set of XAML watchers.
	struct MonitorSignals
	{
		HANDLE stop = nullptr;
		HANDLE refresh = nullptr;

		MonitorSignals() = default;
		MonitorSignals(MonitorSignals const&) = delete;
		MonitorSignals& operator=(MonitorSignals const&) = delete;
		~MonitorSignals()
		{
			if (stop) CloseHandle(stop);
			if (refresh) CloseHandle(refresh);
		}

		enum class Result { Started, Requested, Failed };

		Result Start(const wchar_t* stopName = StopMonitor, const wchar_t* refreshName = RefreshMonitor)
		{
			refresh = CreateEventW(nullptr, FALSE, FALSE, refreshName);
			if (!refresh) return Result::Failed;
			if (GetLastError() == ERROR_ALREADY_EXISTS)
				return SetEvent(refresh) ? Result::Requested : Result::Failed;

			// The older notification-only monitor has just the stop event.
			// Ask it to exit through its normal /stop path before taking over.
			const auto deadline = GetTickCount64() + 5000;
			do
			{
				stop = CreateEventW(nullptr, TRUE, FALSE, stopName);
				if (!stop) return Result::Failed;
				if (GetLastError() != ERROR_ALREADY_EXISTS) return Result::Started;
				const bool signaled = SetEvent(stop) != FALSE;
				CloseHandle(stop);
				stop = nullptr;
				if (!signaled) return Result::Failed;
				Sleep(50);
			} while (GetTickCount64() < deadline);
			return Result::Failed;
		}
	};
}
