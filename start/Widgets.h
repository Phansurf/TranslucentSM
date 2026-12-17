#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <cwchar>
#include "../StartTAP/PanelRules.h"
#pragma comment(lib, "dwmapi.lib")

namespace tsm
{
	inline bool IsWidgetsHost(const wchar_t* name)
	{
		return HostFor(name) == Host::Widgets;
	}

	inline bool IsWidgetsWindow(const wchar_t* process, const wchar_t* windowClass)
	{
		return IsWidgetsHost(process) && !wcscmp(windowClass, L"WindowsDashboard");
	}

	// Migrate the previous release's whole-window fade without taking over
	// a layered window owned by the board or another application.
	inline HRESULT RestoreBoardOpacity(HWND window)
	{
		constexpr auto marker = L"TranslucentSM.WidgetOpacity";
		if (!GetPropW(window, marker)) return S_FALSE;
		const LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
		if (style & WS_EX_LAYERED)
		{
			SetLastError(ERROR_SUCCESS);
			if (!SetWindowLongPtrW(window, GWL_EXSTYLE, style & ~WS_EX_LAYERED) && GetLastError())
				return HRESULT_FROM_WIN32(GetLastError());
		}
		RemovePropW(window, marker);
		return S_OK;
	}

	// The WinUI 3 board can exist while hidden. It has its own window and does
	// not share the Windows.UI.Xaml visual tree used by the other flyouts.
	inline HRESULT RestoreWidgetsWindow(const wchar_t* process, DWORD pid)
	{
		if (!pid || !IsWidgetsHost(process)) return E_INVALIDARG;
		HWND window = nullptr;
		while ((window = FindWindowExW(nullptr, window, L"WindowsDashboard", nullptr)))
		{
			DWORD owner = 0;
			wchar_t windowClass[64]{};
			if (!GetWindowThreadProcessId(window, &owner) || owner != pid ||
				!GetClassNameW(window, windowClass, ARRAYSIZE(windowClass)) ||
				!IsWidgetsWindow(process, windowClass)) continue;

			// A full-window system backdrop paints the transparent margins of
			// WindowsDashboard white, including in dark mode. Preserve the
			// board's own composition and remove the previous version's backdrop.
			DWM_SYSTEMBACKDROP_TYPE actual{};
			if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &actual, sizeof(actual))) &&
				actual == DWMSBT_TRANSIENTWINDOW)
			{
				const DWM_SYSTEMBACKDROP_TYPE type = DWMSBT_AUTO;
				HRESULT hr = DwmSetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type));
				if (FAILED(hr)) return hr;
			}
			return RestoreBoardOpacity(window);
		}
		return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
	}
}
