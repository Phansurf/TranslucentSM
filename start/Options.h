#pragma once
#include "../StartTAP/PanelRules.h"
#include "Widgets.h"
#include <string_view>

namespace tsm
{
	struct Options
	{
		const wchar_t* process = nullptr;
		const wchar_t* dll = L"StartTAP.dll";
		bool once = false;
		bool stop = false;
		bool monitorOnly = false;

		bool Parse(int argc, wchar_t const* const* argv)
		{
			if (argc == 2 && !_wcsicmp(argv[1], L"/once")) { once = true; return true; }
			if (argc == 2 && !_wcsicmp(argv[1], L"/stop")) { stop = true; return true; }
			if (argc == 2 && !_wcsicmp(argv[1], L"/monitor")) { monitorOnly = true; return true; }
			bool customDll = false;
			for (int i = 1; i < argc; i += 2)
			{
				if (i + 1 >= argc) return false;
				const auto value = argv[i + 1];
				if (!_wcsicmp(argv[i], L"/process") && !process)
				{
					if (HostFor(value) == Host::Unknown) return false;
					process = value;
				}
				else if (!_wcsicmp(argv[i], L"/dllname") && !customDll)
				{
					const std::wstring_view name(value);
					if (name.size() <= 4 || name.find_first_of(L"\\/:") != name.npos ||
						_wcsicmp(value + name.size() - 4, L".dll")) return false;
					customDll = true;
					dll = value;
				}
				else return false;
			}
			return true;
		}
	};
}
