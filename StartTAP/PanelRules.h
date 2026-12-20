#pragma once
#include <string_view>
#include <cwchar>

namespace tsm
{
	enum class Host { Unknown, Start, Search, ShellExperience, Shell, Explorer, Widgets };

	inline Host HostFor(const wchar_t* name)
	{
		if (!_wcsicmp(name, L"StartMenuExperienceHost.exe")) return Host::Start;
		if (!_wcsicmp(name, L"SearchHost.exe")) return Host::Search;
		if (!_wcsicmp(name, L"ShellExperienceHost.exe")) return Host::ShellExperience;
		if (!_wcsicmp(name, L"ShellHost.exe")) return Host::Shell;
		if (!_wcsicmp(name, L"explorer.exe")) return Host::Explorer;
		if (!_wcsicmp(name, L"WidgetBoard.exe") || !_wcsicmp(name, L"Widgets.exe")) return Host::Widgets;
		return Host::Unknown;
	}

	enum class Surface
	{
		None, StartRoot, StartBackground, StartUnderlay, Search, Notifications, Calendar,
		Overflow, OverflowContainer, QuickSettings, Media, InputRoot, InputCandidate, Board, Toast,
		Highlight
	};

	// Both shell XAML runtimes expose these parts. Resolve the owner and
	// panel before painting so shared template names cannot affect other UI.
	inline bool HighlightPart(Host host, std::wstring_view type, std::wstring_view name)
	{
		if (host == Host::Unknown) return false;
		const std::wstring_view prefix = host == Host::Widgets ? L"Microsoft.UI.Xaml." : L"Windows.UI.Xaml.";
		if (type.substr(0, prefix.size()) != prefix) return false;
		type.remove_prefix(prefix.size());
		if (type == L"Controls.HyperlinkButton") return true;
		if (host == Host::Widgets && (type == L"Controls.TextBlock" ||
			type == L"Controls.RichTextBlock" || type == L"Controls.Button")) return true;
		if ((host == Host::ShellExperience || host == Host::Shell) &&
			type == L"Controls.TextBlock" && name == L"LunarTextBlock") return true;
		if ((host == Host::ShellExperience || host == Host::Shell) &&
			type == L"Controls.Button" && name.empty()) return true;
		if (type == L"Controls.ContentPresenter")
			return name == L"ContentPresenter" || name == L"Content";
		if (type == L"Controls.Primitives.ListViewItemPresenter" ||
			type == L"Controls.Primitives.GridViewItemPresenter" ||
			type == L"Controls.CalendarView" || type == L"Controls.ProgressBar" ||
			type == L"Controls.ProgressRing") return true;
		if (type == L"Shapes.Rectangle" && (name == L"HorizontalDecreaseRect" ||
			name == L"VerticalDecreaseRect" || name == L"HorizontalTrackValueRect" ||
			name == L"VerticalTrackValueRect" || name == L"SwitchCurtain")) return true;
		if (type == L"Shapes.Ellipse" && name == L"SliderInnerThumb") return true;
		if (type == L"Shapes.Rectangle" || type == L"Shapes.Ellipse" ||
			type == L"Controls.Border" || type == L"Controls.Grid")
			return name == L"SelectionIndicator" || name == L"SelectedIndicator" ||
				name == L"SelectionPill" || name == L"SelectionBar" || name == L"AccentBar" ||
				name == L"ActiveIndicator" || name == L"CheckedIndicator" ||
				name == L"CheckBoxRectangle" || name == L"CheckOuterEllipse" ||
				name == L"TodayBackground" || name == L"SelectedBackground";
		return false;
	}

	// Generic names such as RootGrid and BackgroundElement occur in many shell flyouts.
	inline Surface Match(Host host, std::wstring_view type, std::wstring_view name)
	{
		const bool border = type == L"Windows.UI.Xaml.Controls.Border";
		const bool grid = type == L"Windows.UI.Xaml.Controls.Grid";
		switch (host)
		{
		case Host::Widgets:
			if (type == L"Microsoft.UI.Xaml.Controls.Grid" &&
				(name == L"WidgetBoardContent" || name == L"ContentGrid")) return Surface::Board;
			if (type == L"WidgetBoard.WidgetBoardLayoutView" && name == L"WidgetBoardLayoutView")
				return Surface::Board;
			break;
		case Host::Start:
			if (grid && name == L"RootGrid") return Surface::StartRoot;
			if (border && name == L"AcrylicBorder") return Surface::StartBackground;
			if (border && name == L"BackgroundElement") return Surface::StartUnderlay;
			break;
		case Host::Search:
			if (border && (name == L"AppBorder" || name == L"AccentAppBorder")) return Surface::Search;
			break;
		case Host::ShellExperience:
		case Host::Shell:
			if (type == L"ControlCenter.PaginatedToggleButton") return Surface::Highlight;
			if (border && (name == L"ToastBackgroundBorder" || name == L"ToastBackgroundBorder2"))
				return Surface::Toast;
			if (grid && name == L"NotificationCenterGrid") return Surface::Notifications;
			if (grid && name == L"CalendarCenterGrid") return Surface::Calendar;
			// The page also covers transparent gaps and the flyout's shadow.
			// The actual paint is on its descendants, including the media card.
			if (grid && name == L"ControlCenterRegion") return Surface::QuickSettings;
			if ((grid && name == L"MediaTransportControlsRegion") ||
				(type == L"ControlCenter.MediaTransportControls" && name == L"MediaTransportControls"))
				return Surface::Media;
			break;
		case Host::Explorer:
			if (border && name == L"OverflowFlyoutBackgroundBorder") return Surface::Overflow;
			if (type == L"SystemTray.NotificationAreaOverflow") return Surface::OverflowContainer;
			if (type == L"WindowsInternal.ComposableShell.Experiences.TextInput.Common.InputSwitcher" ||
				type == L"SystemTray.InputSwitcher" || type == L"InputSwitcher.InputSwitcher")
				return Surface::InputRoot;
			if (grid && name.empty()) return Surface::InputCandidate;
			break;
		default:
			break;
		}
		return HighlightPart(host, type, name) ? Surface::Highlight : Surface::None;
	}

	inline bool IsFlyout(Surface surface)
	{
		return surface == Surface::Toast || surface == Surface::Notifications || surface == Surface::Calendar ||
			surface == Surface::Overflow || surface == Surface::OverflowContainer ||
			surface == Surface::QuickSettings || surface == Surface::Media || surface == Surface::InputCandidate;
	}

	inline bool IsInputSwitcher(std::wstring_view type)
	{
		// Accept the InputSwitcher namespace and classes such as SystemTray.InputSwitcher.
		return type.find(L"InputSwitcher") == 0 || type.find(L".InputSwitcher") != type.npos;
	}
}
