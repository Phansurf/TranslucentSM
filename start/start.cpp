#include <windows.h>
#include <tlhelp32.h>
#include <aclapi.h>
#include <cstdio>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include <appmodel.h>
#include "Options.h"
#include "Monitor.h"
#include "PanelWindow.h"
#include "../StartTAP/Diagnostics.h"
#include "../StartTAP/Log.h"
#include "../StartTAP/Settings.h"

namespace
{
	using namespace tsm;

	// Preserve existing user and administrator permissions. Older versions
	// replaced the entire ACL, including on every launch.
	DWORD GrantPackageRead(HANDLE object, SE_OBJECT_TYPE type, DWORD access)
	{
		BYTE sid[SECURITY_MAX_SID_SIZE];
		DWORD size = sizeof(sid);
		if (!CreateWellKnownSid(WinBuiltinAnyPackageSid, nullptr, sid, &size)) return GetLastError();
		PACL current = nullptr, updated = nullptr;
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		DWORD error = GetSecurityInfo(object, type, DACL_SECURITY_INFORMATION,
			nullptr, nullptr, &current, nullptr, &descriptor);
		if (error != ERROR_SUCCESS) return error;
		if (current)
		{
			EXPLICIT_ACCESSW entry{};
			BuildTrusteeWithSidW(&entry.Trustee, sid);
			entry.grfAccessMode = GRANT_ACCESS;
			entry.grfAccessPermissions = access;
			DWORD existing = 0;
			if (GetEffectiveRightsFromAclW(current, &entry.Trustee, &existing) != ERROR_SUCCESS ||
				(existing & access) != access)
			{
				error = SetEntriesInAclW(1, &entry, current, &updated);
				if (error == ERROR_SUCCESS)
					error = SetSecurityInfo(object, type, DACL_SECURITY_INFORMATION, nullptr,
						nullptr, updated, nullptr);
				LocalFree(updated);
			}
		}
		LocalFree(descriptor);
		return error;
	}

	void PrepareSettings()
	{
		HKEY key = nullptr;
		LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, nullptr, 0,
			KEY_READ | KEY_SET_VALUE | WRITE_DAC, nullptr, &key, nullptr);
		if (status != ERROR_SUCCESS)
		{
			wprintf(L"Settings unavailable (%ld). Missing values will use defaults.\n", status);
			return;
		}
		DWORD error = GrantPackageRead(key, SE_REGISTRY_KEY, KEY_READ);
		if (error) wprintf(L"Could not grant package read access to settings (%lu).\n", error);
		for (auto setting : Defaults)
		{
			if (RegQueryValueExW(key, setting.name, nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND)
			{
				status = RegSetValueExW(key, setting.name, 0, REG_DWORD,
					reinterpret_cast<const BYTE*>(&setting.initial), sizeof(setting.initial));
				if (status != ERROR_SUCCESS) wprintf(L"Could not initialize %s (%ld).\n", setting.name, status);
			}
		}
		if (!UpgradeAcrylicDefaults()) wprintf(L"Could not update the default acrylic settings.\n");
		RegCloseKey(key);
	}

	DWORD FindPid(const wchar_t* name)
	{
		DWORD session = 0;
		if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return 0;
		HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (snapshot == INVALID_HANDLE_VALUE) return 0;
		PROCESSENTRY32W entry{};
		entry.dwSize = sizeof(entry);
		DWORD result = 0;
		if (Process32FirstW(snapshot, &entry))
		{
			do
			{
				DWORD other = 0;
				if (!_wcsicmp(name, entry.szExeFile) && ProcessIdToSessionId(entry.th32ProcessID, &other)
					&& session == other)
				{
					result = entry.th32ProcessID;
					break;
				}
			} while (Process32NextW(snapshot, &entry));
		}
		CloseHandle(snapshot);
		return result;
	}

	// Use the board's registered framework dependency. Loading a different
	// Windows App Runtime on a machine with several versions can fail.
	std::wstring BoardRuntime(DWORD pid)
	{
		HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
		if (!process) return {};
		wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{}, full[PACKAGE_FULL_NAME_MAX_LENGTH + 1]{};
		UINT32 length = ARRAYSIZE(family), fullLength = ARRAYSIZE(full);
		const bool board = GetPackageFamilyName(process, &length, family) == ERROR_SUCCESS &&
			!wcscmp(family, L"MicrosoftWindows.Client.WebExperience_cw5n1h2txyewy") &&
			GetPackageFullName(process, &fullLength, full) == ERROR_SUCCESS;
		CloseHandle(process);
		if (!board) return {};

		PACKAGE_INFO_REFERENCE info = nullptr;
		if (OpenPackageInfoByFullName(full, 0, &info) != ERROR_SUCCESS) return {};
		UINT32 size = 0, count = 0;
		constexpr UINT32 flags = PACKAGE_FILTER_DIRECT | PACKAGE_INFORMATION_FULL;
		std::vector<BYTE> buffer;
		if (GetPackageInfo(info, flags, &size, nullptr, &count) == ERROR_INSUFFICIENT_BUFFER)
			buffer.resize(size);
		const bool ok = !buffer.empty() && GetPackageInfo(info, flags, &size, buffer.data(), &count) == ERROR_SUCCESS;
		ClosePackageInfo(info);
		if (ok)
		{
			const auto packages = reinterpret_cast<const PACKAGE_INFO*>(buffer.data());
			for (UINT32 i = 0; i < count; ++i)
				if (!wcscmp(packages[i].packageFamilyName, L"Microsoft.WindowsAppRuntime.2_8wekyb3d8bbwe"))
					return packages[i].path;
		}
		return {};
	}

	StylePresence ExistingStyle(const wchar_t* name, DWORD pid, const wchar_t* path)
	{
		const auto state = CheckStylePresence(pid, path);
		if (state == StylePresence::Loaded)
		{
			TSMLOG(L"%s (%lu) keeping the loaded TranslucentSM style", name, pid);
			wprintf(L"%s (%lu) already has TranslucentSM loaded.\n", name, pid);
		}
		else if (state == StylePresence::Unknown)
			TSMLOG(L"%s (%lu) could not verify style status, deferring registration", name, pid);
		return state;
	}

	bool ApplyWidgets(const wchar_t* requested, const wchar_t* path, DWORD pid)
	{
		if (!pid) return false;
		const auto state = ExistingStyle(requested, pid, path);
		if (state != StylePresence::Missing) return state == StylePresence::Loaded;
		const auto runtime = BoardRuntime(pid);
		if (runtime.empty())
		{
			TSMLOG(L"Widgets (%lu) no supported Windows App Runtime dependency", pid);
			return false;
		}
		if (FAILED(RestoreWidgetsWindow(requested, pid))) return false;
		auto module = LoadLibraryExW((runtime + L"\\Microsoft.Internal.FrameworkUdk.dll").c_str(),
			nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
		auto initialize = module ? reinterpret_cast<InitializeDiagnostics>(
			GetProcAddress(module, "InitializeXamlDiagnosticsEx")) : nullptr;
		HRESULT hr = initialize ? initialize(L"WinUIVisualDiagConnection1", pid,
			(runtime + L"\\Microsoft.UI.Xaml.dll").c_str(), path, TapClsid, nullptr) : HRESULT_FROM_WIN32(GetLastError());
		if (module) FreeLibrary(module);
		TSMLOG(L"Widgets %s (%lu) hr=0x%08X", requested, pid, hr);
		wprintf(L"%s (%lu) Widgets XAML diagnostics 0x%08X.\n", requested, pid, hr);
		return SUCCEEDED(hr);
	}

	// Match the dashboard window first. Some versions also have a service
	// process running beside the actual board.
	DWORD BoardPid(const wchar_t*& name)
	{
		DWORD pid = 0;
		HWND window = FindWindowW(L"WindowsDashboard", nullptr);
		if (!window || !GetWindowThreadProcessId(window, &pid) || !pid) return 0;
		if (name) return FindPid(name) == pid ? pid : 0;
		for (auto candidate : { L"WidgetBoard.exe", L"Widgets.exe" })
			if (FindPid(candidate) == pid)
			{
				name = candidate;
				return pid;
			}
		return 0;
	}

	DWORD TaskbarPid()
	{
		DWORD pid = 0;
		if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) GetWindowThreadProcessId(tray, &pid);
		return pid;
	}

	bool ApplyExplorer(const wchar_t* path, DWORD expectedPid = 0, HANDLE stop = nullptr, bool refresh = true)
	{
		const HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
		DWORD pid = 0;
		const DWORD thread = tray ? GetWindowThreadProcessId(tray, &pid) : 0;
		if (!thread || !pid || (expectedPid && expectedPid != pid))
		{
			wprintf(L"Explorer taskbar unavailable.\n");
			return false;
		}
		const auto state = CheckStylePresence(pid, path);
		if (state == StylePresence::Unknown) return false;
		if (state == StylePresence::Loaded)
		{
			const auto status = ExplorerSignals::Check(pid);
			const bool requested = refresh && ExplorerSignals::RequestRefresh(pid);
			TSMLOG(L"Explorer (%lu) loaded watcher: %s%s", pid,
				status == ExplorerSignals::Status::Ready ? L"ready" :
				status == ExplorerSignals::Status::Legacy ? L"legacy (no status)" :
				status == ExplorerSignals::Status::Failed ? L"failed" : L"pending",
				requested ? L", requested replay" : L"");
			// The resident DLL owns recovery. Never install a second hook.
			return status == ExplorerSignals::Status::Ready || status == ExplorerSignals::Status::Legacy;
		}

		HMODULE dll = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
		auto callback = dll ? reinterpret_cast<HOOKPROC>(GetProcAddress(dll, "CallWndProc")) : nullptr;
		if (!callback)
		{
			wprintf(L"Could not load taskbar callback (%lu).\n", GetLastError());
			if (dll) FreeLibrary(dll);
			return false;
		}

		ExplorerSignals signals(pid);
		HANDLE events[] = { signals.ready, signals.failed, stop };
		DWORD result = WAIT_FAILED;
		if (events[0] && events[1])
		{
			HHOOK hook = SetWindowsHookExW(WH_CALLWNDPROC, callback, dll, thread);
			if (hook)
			{
				if (SendMessageTimeoutW(tray, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, nullptr))
					result = WaitForMultipleObjects(stop ? 3 : 2, events, FALSE, 8000);
				UnhookWindowsHookEx(hook);
			}
		}
		FreeLibrary(dll);
		TSMLOG(L"Explorer (%lu) watcher result=%lu", pid, result);
		if (result == WAIT_OBJECT_0) wprintf(L"Explorer (%lu) watcher registered.\n", pid);
		else if (result == WAIT_TIMEOUT) wprintf(L"Explorer watcher timed out.\n");
		else wprintf(L"Explorer watcher failed.\n");
		return result == WAIT_OBJECT_0;
	}

	bool ApplyHost(InitializeDiagnostics initialize, const wchar_t* name, const wchar_t* path, DWORD panelPid = 0)
	{
		HRESULT hr = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
		DWORD pid = 0;
		for (int retry = 0; retry < 3; ++retry)
		{
			if (retry) Sleep(500);
			pid = panelPid ? panelPid : FindPid(name);
			if (!pid) continue;
			const auto state = ExistingStyle(name, pid, path);
			if (state == StylePresence::Loaded) return true;
			if (state == StylePresence::Unknown) continue;
			hr = initialize(L"VisualDiagConnection1", pid, nullptr, path, TapClsid, L"");
			TSMLOG(L"XAML %s (%lu) hr=0x%08X", name, pid, hr);
			if (SUCCEEDED(hr))
			{
				wprintf(L"%s (%lu) XAML diagnostics initialized.\n", name, pid);
				return true;
			}
		}
		if (pid) wprintf(L"%s (%lu) initialization failed (0x%08X).\n", name, pid, hr);
		else wprintf(L"%s is not running. Open its panel and run again.\n", name);
		return false;
	}

	bool WaitForPanel(InitializeDiagnostics initialize, const wchar_t* name, const wchar_t* path)
	{
		wprintf(L"Waiting up to two minutes for %s. Open its panel now.\n", name);
		TSMLOG(L"Waiting for %s to become visible", name);
		const auto until = GetTickCount64() + 120000;
		do
		{
			if (DWORD pid = OpenPanelPid(HostFor(name)))
				return ApplyHost(initialize, name, path, pid);
			Sleep(250);
		} while (GetTickCount64() < until);
		TSMLOG(L"Timed out waiting for %s", name);
		return false;
	}

	void MonitorDesktop(HANDLE stop, const std::atomic<unsigned>& revision,
		InitializeDiagnostics initialize, const wchar_t* path, bool taskbar)
	{
		DesktopSession primary, search;
		unsigned seen = 0;
		bool firstCheck = true;
		do
		{
			const unsigned current = revision.load();
			const bool requested = current != seen;
			seen = current;
			if (taskbar)
			{
				primary.Refresh(GetTickCount64(), requested, TaskbarPid,
					[&](DWORD pid) {
						const bool refresh = firstCheck || requested;
						firstCheck = false;
						return ApplyExplorer(path, pid, stop, refresh);
					}, true);
			}
			else
			{
				auto update = [&](DesktopSession& session, const wchar_t* name) {
					session.Refresh(GetTickCount64(), requested, [name] { return FindPid(name); },
						[&](DWORD pid) { return ApplyHost(initialize, name, path, pid); });
				};
				update(primary, L"StartMenuExperienceHost.exe");
				if (WaitForSingleObject(stop, 0) != WAIT_TIMEOUT) break;
				update(search, L"SearchHost.exe");
			}
		} while (WaitForSingleObject(stop, 650) == WAIT_TIMEOUT);
	}

	void MonitorPanels(HANDLE stop, HANDLE recheck, InitializeDiagnostics initialize, const wchar_t* path, PanelSession widgets)
	{
		PanelSession notifications, quick;
		auto refresh = [&](PanelSession& state, const wchar_t* name) {
			const DWORD pid = OpenPanelPid(HostFor(name));
			if (state.ShouldApply(pid, GetTickCount64()) && ApplyHost(initialize, name, path, pid))
				state.Applied(pid, GetTickCount64());
		};
		wprintf(L"Watching all supported shell panels. Run start.exe /stop to stop watching.\n");
		TSMLOG(L"Watching Start, Search, taskbar and on-demand panels");
		FreeConsole();
		// Explorer's readiness wait must never delay Start, Search, or a
		// short-lived toast. A second launch wakes pending registrations.
		std::atomic<unsigned> revision{ 0 };
		std::thread taskbar(MonitorDesktop, stop, std::cref(revision), initialize, path, true);
		std::thread menus(MonitorDesktop, stop, std::cref(revision), initialize, path, false);
		const HANDLE events[] = { stop, recheck };
		do
		{
			refresh(notifications, L"ShellExperienceHost.exe");
			refresh(quick, L"ShellHost.exe");
			HWND board = FindWindowW(L"WindowsDashboard", nullptr);
			if (board && PanelIsOpen(board))
			{
				DWORD owner = 0;
				GetWindowThreadProcessId(board, &owner);
				const wchar_t* name = nullptr;
				if (widgets.ShouldApply(owner, GetTickCount64()) && BoardPid(name) == owner &&
					ApplyWidgets(name, path, owner)) widgets.Applied(owner, GetTickCount64());
			}
			const auto result = WaitForMultipleObjects(ARRAYSIZE(events), events, FALSE, 650);
			if (result == WAIT_OBJECT_0) break;
			if (result == WAIT_FAILED)
			{
				SetEvent(stop);
				break;
			}
			if (result == WAIT_OBJECT_0 + 1)
			{
				notifications = {};
				quick = {};
				widgets = {};
				++revision;
				TSMLOG(L"Panel recheck requested");
			}
		} while (true);
		menus.join();
		taskbar.join();
	}
}

int wmain(int argc, wchar_t* argv[])
{
	if (AttachConsole(ATTACH_PARENT_PROCESS))
	{
		FILE* stream = nullptr;
		freopen_s(&stream, "CONOUT$", "w", stdout);
		freopen_s(&stream, "CONOUT$", "w", stderr);
	}

	tsm::Options options;
	if (!options.Parse(argc, argv))
	{
		wprintf(L"Usage: start.exe [/once | /stop | /monitor | /process shell-host.exe] [/dllname filename.dll]\n");
		return 2;
	}
	if (options.stop)
	{
		HANDLE stop = OpenEventW(EVENT_MODIFY_STATE, FALSE, tsm::StopMonitor);
		if (!stop) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : 1;
		const bool signaled = SetEvent(stop) != FALSE;
		CloseHandle(stop);
		return signaled ? 0 : 1;
	}
	TSMLOG_INIT(nullptr);
	bool success = true;

	wchar_t path[MAX_PATH]{};
	DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
	if (!length || length >= ARRAYSIZE(path)) return 1;
	std::wstring dll(path, length);
	dll.resize(dll.find_last_of(L"\\/") + 1);
	dll += options.dll;
	const DWORD attributes = GetFileAttributesW(dll.c_str());
	if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
	{
		wprintf(L"Expected a local DLL at %s.\n", dll.c_str());
		return 1;
	}

	tsm::MonitorSignals monitor;
	if (!options.process && !options.once)
	{
		const auto result = monitor.Start();
		if (result == tsm::MonitorSignals::Result::Failed)
		{
			TSMLOG(L"Could not start the panel monitor");
			return 1;
		}
		if (result == tsm::MonitorSignals::Result::Requested)
		{
			TSMLOG(L"Requested a recheck from the active monitor");
			wprintf(L"The active monitor will check for missing panels.\n");
			return 0;
		}
	}
	const auto stop = monitor.stop;
	PrepareSettings();
	HANDLE file = CreateFileW(dll.c_str(), READ_CONTROL | WRITE_DAC,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file != INVALID_HANDLE_VALUE)
	{
		DWORD error = GrantPackageRead(file, SE_FILE_OBJECT, FILE_GENERIC_READ | FILE_GENERIC_EXECUTE);
		if (error) wprintf(L"Could not grant package access to DLL (%lu).\n", error);
		CloseHandle(file);
	}
	else wprintf(L"Could not check package access to DLL (%lu).\n", GetLastError());

	PanelSession widgets;
	if (!options.monitorOnly && (!options.process || tsm::IsWidgetsHost(options.process)))
	{
		const wchar_t* name = options.process;
		const DWORD pid = BoardPid(name);
		if (widgets.ShouldApply(pid, GetTickCount64()) && ApplyWidgets(name, dll.c_str(), pid))
			widgets.Applied(pid, GetTickCount64());
		else if (!stop) success = false;
		if (options.process) return success ? 0 : 1;
	}

	HMODULE xaml = LoadLibraryExW(L"Windows.UI.Xaml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	auto initialize = xaml ? reinterpret_cast<tsm::InitializeDiagnostics>(
		GetProcAddress(xaml, "InitializeXamlDiagnosticsEx")) : nullptr;
	if (!initialize) wprintf(L"Windows.UI.Xaml diagnostics unavailable (%lu).\n", GetLastError());

	if (stop)
	{
		if (initialize) MonitorPanels(stop, monitor.refresh, initialize, dll.c_str(), widgets);
		if (xaml) FreeLibrary(xaml);
		return initialize ? 0 : 1;
	}

	// Only /once and /process perform one-shot initialization.
	for (const wchar_t* name : { L"StartMenuExperienceHost.exe", L"SearchHost.exe", L"ShellHost.exe",
		L"explorer.exe", L"ShellExperienceHost.exe" })
	{
		if (options.process && _wcsicmp(options.process, name)) continue;
		const auto host = tsm::HostFor(name);
		if (host == tsm::Host::Explorer)
			success = ApplyExplorer(dll.c_str()) && success;
		else if (host == tsm::Host::Shell || host == tsm::Host::ShellExperience)
		{
			if (!initialize) success = false;
			else if (options.process) success = WaitForPanel(initialize, name, dll.c_str());
			else if (!ApplyHost(initialize, name, dll.c_str())) success = false;
		}
		else if (!initialize || !ApplyHost(initialize, name, dll.c_str()))
			success = false;
	}
	if (xaml) FreeLibrary(xaml);
	return success ? 0 : 1;
}
