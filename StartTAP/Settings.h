#pragma once
#include <windows.h>

namespace tsm
{
	inline constexpr wchar_t SettingsKey[] = L"Software\\TranslucentSM";
	struct Setting { const wchar_t* name; DWORD initial; DWORD maximum; };
	inline constexpr Setting Tint{ L"TintOpacity", 0, 100 };
	inline constexpr Setting Luminosity{ L"TintLuminosityOpacity", 0, 100 };
	inline constexpr Setting HideSearch{ L"HideSearch", 0, 1 };
	inline constexpr Setting HideBorder{ L"HideBorder", 1, 1 };
	inline constexpr Setting HideRecommended{ L"HideRecommended", 0, 1 };
	inline constexpr Setting EditButton{ L"EditButton", 1, 1 };
	inline constexpr Setting NeutralDefaults{ L"NeutralDefaultsApplied", 0, 1 };
	inline constexpr DWORD DarkColor = 0x202020, LightColor = 0xf3f3f3;
	inline constexpr Setting Defaults[] = { Tint, Luminosity, HideSearch, HideBorder, HideRecommended, EditButton };

	inline DWORD Read(Setting setting)
	{
		DWORD value = 0, size = sizeof(value);
		if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey, setting.name, RRF_RT_REG_DWORD,
			nullptr, &value, &size) != ERROR_SUCCESS || size != sizeof(value))
			return setting.initial;

		if (value <= setting.maximum) return value;
		return setting.maximum == 1 ? setting.initial : setting.maximum;
	}

	inline bool Write(Setting setting, DWORD value)
	{
		return value <= setting.maximum && RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey,
			setting.name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
	}

	// Migrate only the old default pair. Once applied, even an explicit
	// return to 30/30 via the sliders survives subsequent launches.
	inline bool UpgradeAcrylicDefaults()
	{
		if (Read(NeutralDefaults)) return true;
		if (Read(Tint) == 30 && Read(Luminosity) == 30)
		{
			if (!Write(Tint, Tint.initial) || !Write(Luminosity, Luminosity.initial) ||
				!Write(HideBorder, HideBorder.initial)) return false;
		}
		return Write(NeutralDefaults, 1);
	}

	struct TintSettings
	{
		double tint;
		double luminosity;
		DWORD rgb = DarkColor;

		static DWORD NeutralColor()
		{
			DWORD light = 0, size = sizeof(light);
			RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
				L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
			return light ? LightColor : DarkColor;
		}

		template<class Color> Color ColorValue() const
		{
			return { 255, static_cast<BYTE>(rgb >> 16), static_cast<BYTE>(rgb >> 8), static_cast<BYTE>(rgb) };
		}

		// A deactivated flyout can use its fallback even while Windows still
		// allows transparency. Composite the same two layers over the shell's
		// native backdrop instead of painting an opaque wall over it.
		template<class Color> Color FallbackValue() const
		{
			auto color = ColorValue<Color>();
			color.A = static_cast<BYTE>(255.0 * (tint + (1.0 - tint) * luminosity) + 0.5);
			return color;
		}

		static TintSettings ReadCurrent()
		{
			return { Read(Tint) / 100.0, Read(Luminosity) / 100.0, NeutralColor() };
		}
	};
}
