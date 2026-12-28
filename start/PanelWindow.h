#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <cwchar>
#include "../StartTAP/PanelRules.h"

namespace tsm
{
	// Short single-line notification banners can be under 100 pixels tall.
	// The closed toast host can still be "visible" with zero height.
	inline bool PanelHasArea(Host host, LONG width, LONG height)
	{
		return width > 100 && height > (host == Host::ShellExperience ? 1 : 100);
	}

	inline bool PanelIsOpen(HWND window, Host host = Host::Unknown)
	{
		RECT bounds{};
		DWORD cloaked = 0;
		return IsWindowVisible(window) && GetWindowRect(window, &bounds) &&
			PanelHasArea(host, bounds.right - bounds.left, bounds.bottom - bounds.top) &&
			SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
			!cloaked;
	}

	inline DWORD OpenPanelPid(Host host)
	{
		if (host != Host::Shell && host != Host::ShellExperience) return 0;
		const wchar_t* windowClass = host == Host::Shell ?
			L"ControlCenterWindow" : L"Windows.UI.Core.CoreWindow";
		HWND window = nullptr;
		while ((window = FindWindowExW(nullptr, window, windowClass, nullptr)))
		{
			if (!PanelIsOpen(window, host)) continue;
			DWORD pid = 0;
			if (!GetWindowThreadProcessId(window, &pid) || !pid) continue;
			HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
			if (!process) continue;
			wchar_t path[MAX_PATH]{};
			DWORD length = ARRAYSIZE(path);
			BOOL ok = QueryFullProcessImageNameW(process, 0, path, &length);
			CloseHandle(process);
			if (!ok) continue;
			const auto slash = wcsrchr(path, L'\\');
			if (slash && HostFor(slash + 1) == host) return pid;
		}
		return 0;
	}

	struct PanelSession
	{
		DWORD activePid = 0;
		DWORD attemptedPid = 0;
		unsigned attempts = 0;
		ULONGLONG retryAfter = 0;
		ULONGLONG verifyAfter = 0;

		void Applied(DWORD pid, ULONGLONG now)
		{
			activePid = pid;
			verifyAfter = now + 30000;
			RetryPending();
		}

		void RetryPending()
		{
			attemptedPid = 0;
			attempts = 0;
			retryAfter = 0;
		}

		// A new host may exist before its XAML runtime is ready. Give it a
		// few quick retries, then back off without retiring the PID forever.
		bool ShouldApply(DWORD pid, ULONGLONG now, bool taskbar = false)
		{
			if (!pid) return false;
			if (pid == activePid && now < verifyAfter) return false;
			activePid = 0;
			if (attemptedPid != pid)
			{
				RetryPending();
				attemptedPid = pid;
			}
			if (now < retryAfter) return false;
			if (attempts < 3) ++attempts;
			// The tray and the input switcher become usable during startup.
			// Keep retrying until their shared XAML host is ready.
			const ULONGLONG slow = taskbar ? 10000 : 60000;
			retryAfter = now + (attempts == 3 ? slow : 3000);
			return true;
		}
	};

	// Start and Search can disappear independently, even while the monitor
	// and Explorer are alive. A process handle also catches PID reuse. No
	// process list scan is needed between periodic checks of an active host.
	class DesktopSession
	{
		HANDLE process = nullptr;
		PanelSession state;
		ULONGLONG nextLookup = 0;

	public:
		DesktopSession() = default;
		DesktopSession(DesktopSession const&) = delete;
		DesktopSession& operator=(DesktopSession const&) = delete;
		~DesktopSession() { if (process) CloseHandle(process); }

		template<class Find, class Apply>
		void Refresh(ULONGLONG now, bool requested, Find find, Apply apply, bool taskbar = false)
		{
			if (process)
			{
				// A diagnostics call can succeed before a DLL is loaded. A live
				// process alone is insufficient evidence of a working style.
				// Folder windows can keep the old Explorer alive after the
				// taskbar moves to a new process. Its HWND owner takes priority.
				if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT &&
					!requested && now < state.verifyAfter &&
					(!taskbar || find() == state.activePid)) return;
				CloseHandle(process);
				process = nullptr;
				state = {};
				nextLookup = 0;
			}
			if (requested)
			{
				state.RetryPending();
				nextLookup = 0;
			}
			if (now < nextLookup) return;
			const DWORD pid = find();
			if (!pid)
			{
				state = {};
				nextLookup = now + 2000;
				return;
			}
			if (!state.ShouldApply(pid, now, taskbar)) return;
			HANDLE candidate = OpenProcess(SYNCHRONIZE, FALSE, pid);
			if (!candidate) return;
			if (apply(pid) && WaitForSingleObject(candidate, 0) == WAIT_TIMEOUT)
			{
				state.Applied(pid, now);
				process = candidate;
			}
			else CloseHandle(candidate);
		}
	};
}
