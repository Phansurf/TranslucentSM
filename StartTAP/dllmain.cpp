#include "framework.h"
#include "VisualTreeWatcher.h"
#include "Diagnostics.h"
#include "Log.h"

namespace
{
	HMODULE module = nullptr;
	std::atomic<bool> explorerStarted{ false };

	tsm::ExplorerSignals& Signals()
	{
		static tsm::ExplorerSignals events(GetCurrentProcessId(), true);
		return events;
	}

	void WaitForTaskbarStartup()
	{
		FILETIME created{}, exited{}, kernel{}, user{}, now{};
		if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return;
		GetSystemTimeAsFileTime(&now);
		auto ticks = [](FILETIME time) {
			return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
		};
		const auto delay = tsm::TaskbarStartupDelay(ticks(created), ticks(now));
		if (delay)
		{
			TSMLOG(L"Waiting %lu ms for Explorer startup", delay);
			Sleep(delay);
		}
	}

	HRESULT InitializeExplorer()
	{
		wchar_t path[MAX_PATH]{};
		DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
		if (!length || length >= ARRAYSIZE(path)) return HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME);
		const auto name = wcsrchr(path, L'\\');
		if (!name || tsm::HostFor(name + 1) != tsm::Host::Explorer) return E_ACCESSDENIED;
		length = GetModuleFileNameW(module, path, ARRAYSIZE(path));
		if (!length || length >= ARRAYSIZE(path)) return HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME);
		// Let Explorer load its own XAML runtime. The taskbar hook's worker
		// holds our DLL reference while the UI thread finishes initializing.
		HMODULE xaml = nullptr;
		tsm::InitializeDiagnostics initialize = nullptr;
		unsigned attempts = 0;
		auto hr = tsm::ConnectTaskbar([&](unsigned number) -> HRESULT {
			if (!xaml)
			{
				if (!GetModuleHandleExW(0, L"Windows.UI.Xaml.dll", &xaml))
					return HRESULT_FROM_WIN32(ERROR_NOT_READY);
				initialize = reinterpret_cast<tsm::InitializeDiagnostics>(
					GetProcAddress(xaml, "InitializeXamlDiagnosticsEx"));
			}
			if (!initialize) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
			wchar_t endpoint[48]{};
			swprintf_s(endpoint, L"VisualDiagConnection%u", number);
			const auto status = initialize(endpoint, GetCurrentProcessId(), nullptr, path, tsm::TapClsid, nullptr);
			++attempts;
			if (SUCCEEDED(status)) TSMLOG(L"Explorer XAML connection=%u attempts=%u", number, attempts);
			return status;
		}, [](DWORD delay) {
			return WaitForSingleObject(Signals().refresh, delay) != WAIT_FAILED;
		});
		if (xaml) FreeLibrary(xaml);
		if (FAILED(hr)) TSMLOG(L"Explorer XAML unavailable attempts=%u hr=0x%08X", attempts, hr);
		return hr;
	}

	DWORD WINAPI StartExplorer(void* reference)
	{
		TSMLOG_INIT(nullptr);
		auto& signals = Signals();
		WaitForTaskbarStartup();
		HRESULT hr;
		do
		{
			signals.Begin();
			hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			if (SUCCEEDED(hr))
			{
				hr = InitializeExplorer();
				CoUninitialize();
			}
			// Once connected, only the resident watcher consumes refreshes.
			if (SUCCEEDED(hr)) break;
			signals.Complete(hr);
		} while (signals.refresh && WaitForSingleObject(signals.refresh,
			tsm::NeedsManualRefresh(hr) ? INFINITE : 10000) != WAIT_FAILED);
		FreeLibraryAndExitThread(static_cast<HMODULE>(reference), FAILED(hr) ? 1 : 0);
	}
}

LRESULT CALLBACK CallWndProc(int code, WPARAM wParam, LPARAM lParam)
{
	if (code >= 0)
	{
		if (!explorerStarted.exchange(true))
		{
			// A timeout in the launcher can remove the hook while the worker is
			// still running. Hold one module reference until the worker exits.
			HMODULE reference = nullptr;
			if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
				reinterpret_cast<LPCWSTR>(&module), &reference))
			{
				HANDLE thread = CreateThread(nullptr, 0, StartExplorer, reference, 0, nullptr);
				if (thread) CloseHandle(thread);
				else
				{
					FreeLibrary(reference);
					Signals().Complete(E_FAIL);
				}
			}
			else Signals().Complete(E_FAIL);
		}
	}
	return CallNextHookEx(nullptr, code, wParam, lParam);
}

BOOL APIENTRY DllMain(HMODULE instance, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH) module = instance;
	return TRUE;
}

struct StartTAP : winrt::implements<StartTAP, IObjectWithSite>
{
    // Do not cancel on TAP destruction: the Explorer watcher owns its async lifetime.

	HRESULT STDMETHODCALLTYPE SetSite(IUnknown* newSite) noexcept override
	{
		try
		{
			if (newSite == site.get()) return S_OK;
			if (watcher) TSMLOG(L"SetSite cancelling watcher (newSite=%s)", newSite ? L"present" : L"null");
			if (watcher) watcher->CancelRegistration();
			watcher = nullptr;
			site.copy_from(newSite);
			if (!site) return S_OK;
			watcher = winrt::make_self<VisualTreeWatcher>(site);
			watcher->AdviseVisualTreeChange(explorerStarted.load() ? &Signals() : nullptr);
			return S_OK;
		}
		catch (...)
		{
			const HRESULT hr = winrt::to_hresult().value;
			TSMLOG(L"SetSite failed hr=0x%08X", hr);
			site = nullptr;
			watcher = nullptr;
			return hr;
		}
	}

	HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void** ppvSite) noexcept override
	{
		if (!ppvSite) return E_POINTER;
		*ppvSite = nullptr;
		if (!site) return E_FAIL;
		return site.as(riid, ppvSite);
	}

private:
	winrt::com_ptr<IUnknown> site;
	winrt::com_ptr<VisualTreeWatcher> watcher;
};

struct TAPFactory : winrt::implements<TAPFactory, IClassFactory>
{
	HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** object) noexcept override try
	{
		if (!object) return E_POINTER;
		*object = nullptr;
		if (outer) return CLASS_E_NOAGGREGATION;
		return winrt::make<StartTAP>().as(riid, object);
	}
	catch (...) { return winrt::to_hresult(); }

	HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) noexcept override
	{
		if (lock) ++winrt::get_module_lock();
		else --winrt::get_module_lock();
		return S_OK;
	}
};

_Use_decl_annotations_ STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* object) try
{
	if (!object) return E_POINTER;
	*object = nullptr;
	if (clsid != tsm::TapClsid) return CLASS_E_CLASSNOTAVAILABLE;
	return winrt::make<TAPFactory>().as(riid, object);
}
catch (...) { return winrt::to_hresult(); }

_Use_decl_annotations_ STDAPI DllCanUnloadNow(void)
{
	return winrt::get_module_lock() ? S_FALSE : S_OK;
}
