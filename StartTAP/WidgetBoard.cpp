// This translation unit uses Windows App SDK projections, isolated from
// the Windows.UI.Xaml controls in the other shell hosts.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <xamlOM.h>
#define WINRT_LEAN_AND_MEAN
#include <winrt/base.h>
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Composition.SystemBackdrops.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Media.Animation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Shapes.h>
#include <winrt/Microsoft.UI.Xaml.Documents.h>
#include <chrono>
#include "Settings.h"
#include "Log.h"

namespace
{
	namespace ux = winrt::Microsoft::UI::Xaml;
	using namespace winrt::Microsoft::UI::Dispatching;
	auto HighlightDispatcher(ux::FrameworkElement const& part) { return part.DispatcherQueue(); }
	bool EnqueueHighlight(DispatcherQueue const& dispatcher, DispatcherQueueHandler const& callback)
	{
		return dispatcher.TryEnqueue(callback);
	}
}

#include "HighlightBinding.h"

namespace
{
	using namespace winrt;
	using namespace Microsoft::UI::Xaml;
	using namespace Microsoft::UI::Xaml::Controls;
	using namespace Microsoft::UI::Xaml::Media;
	using namespace Microsoft::UI::Composition;
	using namespace Microsoft::UI::Composition::SystemBackdrops;
	using namespace tsm;

	constexpr auto marker = L"TranslucentSM.BoardAcrylic";

	// An element-sized backdrop leaves WindowsDashboard's outer shadow and
	// transparent margins untouched. Its target follows XAML load/unload.
	struct BoardAcrylic : SystemBackdropT<BoardAcrylic>
	{
		DesktopAcrylicController controller{ nullptr };
		Microsoft::UI::Dispatching::DispatcherQueueTimer timer{ nullptr };
		~BoardAcrylic()
		{
			try { if (timer) timer.Stop(); } catch (...) {}
		}

		static void Refresh(DesktopAcrylicController const& current) noexcept
		{
			try
			{
				if (!current) return;
				const auto style = TintSettings::ReadCurrent();
				auto color = style.ColorValue<Windows::UI::Color>();
				auto fallback = style.FallbackValue<Windows::UI::Color>();
				if (Windows::UI::ViewManagement::AccessibilitySettings().HighContrast() ||
					!Windows::UI::ViewManagement::UISettings().AdvancedEffectsEnabled()) fallback.A = 255;
				const float tint = static_cast<float>(style.tint);
				const float luminosity = static_cast<float>(style.luminosity);
				if (current.TintColor() == color && current.FallbackColor() == fallback &&
					current.TintOpacity() == tint && current.LuminosityOpacity() == luminosity) return;
				current.TintColor(color);
				current.FallbackColor(fallback);
				current.TintOpacity(tint);
				current.LuminosityOpacity(luminosity);
				TSMLOG(L"Widgets acrylic tint=%.2f lum=%.2f rgb=%06X",
					current.TintOpacity(), current.LuminosityOpacity(), style.rgb);
			}
			catch (...) { TSMLOG(L"Widgets settings failed hr=0x%08X", to_hresult().value); }
		}

		void OnTargetConnected(ICompositionSupportsSystemBackdrop const& target, XamlRoot const& root) noexcept
		{
			try
			{
				SystemBackdropT::OnTargetConnected(target, root);
				auto configuration = GetDefaultSystemBackdropConfiguration(target, root);
				configuration.IsInputActive(true);
				controller = DesktopAcrylicController();
				controller.SetSystemBackdropConfiguration(configuration);
				if (!controller.AddSystemBackdropTarget(target)) throw hresult_error(E_FAIL);
				Refresh(controller);

				// Packaged Widgets can read the shared key but miss cross-package
				// registry notifications. Resync a live target when it is shown.
				timer = DispatcherQueue().CreateTimer();
				timer.Interval(std::chrono::seconds(1));
				timer.Tick([current = controller](auto const&, auto const&) noexcept {
					if (IsWindowVisible(FindWindowW(L"WindowsDashboard", nullptr))) Refresh(current);
				});
				timer.Start();
				TSMLOG(L"Widgets acrylic connected");
			}
			catch (...) { TSMLOG(L"Widgets connection failed hr=0x%08X", to_hresult().value); }
		}

		void OnTargetDisconnected(ICompositionSupportsSystemBackdrop const& target) noexcept
		{
			try
			{
				if (timer)
				{
					timer.Stop();
					timer = nullptr;
				}
				if (controller)
				{
					controller.RemoveSystemBackdropTarget(target);
					controller.Close();
					controller = nullptr;
				}
				SystemBackdropT::OnTargetDisconnected(target);
			}
			catch (...) { TSMLOG(L"Widgets disconnect failed hr=0x%08X", to_hresult().value); }
		}

		void OnDefaultSystemBackdropConfigurationChanged(ICompositionSupportsSystemBackdrop const& target,
			XamlRoot const& root) noexcept
		{
			try
			{
				SystemBackdropT::OnDefaultSystemBackdropConfigurationChanged(target, root);
				Refresh(controller);
			}
			catch (...) { TSMLOG(L"Widgets theme update failed"); }
		}
	};

	void StyleBoard(FrameworkElement const& element)
	{
		const auto name = element.Name();
		if (HighlightPart(Host::Widgets, get_class_name(element), name))
		{
			BindHighlight(element, Host::Widgets);
			return;
		}
		if (name == L"WidgetBoardContent")
		{
			auto board = element.as<Grid>();
			auto host = VisualTreeHelper::GetParent(board).try_as<Grid>();
			if (!host || host.Name() != L"WidgetBoardHost" || board.Resources().HasKey(box_value(marker)) ||
				!DesktopAcrylicController::IsSupported()) return;
			SystemBackdropElement background;
			background.IsHitTestVisible(false);
			background.CornerRadius(board.CornerRadius());
			background.SystemBackdrop(make<BoardAcrylic>());
			board.Children().InsertAt(0, background);
			board.Resources().Insert(box_value(marker), box_value(true));
			TSMLOG(L"Widgets backdrop installed %.0fx%.0f radius=%.1f",
				board.ActualWidth(), board.ActualHeight(), board.CornerRadius().TopLeft);
			return;
		}

		// Only the navigation content surface and the widget layout obscure
		// the board. The small item presenters also have grids named ContentGrid.
		auto parent = VisualTreeHelper::GetParent(element);
		if (name == L"ContentGrid")
		{
			auto border = parent.try_as<Border>();
			if (!border) return;
			auto root = VisualTreeHelper::GetParent(border).try_as<Grid>();
			if (!root || root.Name() != L"ContentRoot") return;
		}
		for (; parent; parent = VisualTreeHelper::GetParent(parent))
		{
			auto board = parent.try_as<Grid>();
			if (!board || board.Name() != L"WidgetBoardContent") continue;
			if (!board.Resources().HasKey(box_value(marker))) return;
			SolidColorBrush clear(Windows::UI::Color{});
			if (auto panel = element.try_as<Panel>())
			{
				if (panel.Background().try_as<SolidColorBrush>()) panel.Background(clear);
			}
			else if (auto control = element.try_as<Control>())
			{
				if (control.Background().try_as<SolidColorBrush>()) control.Background(clear);
			}
			TSMLOG(L"Widgets background %s", name.c_str());
			return;
		}
	}
}

void StyleWidgetElement(IXamlDiagnostics* diagnostics, InstanceHandle handle)
{
	winrt::Windows::Foundation::IInspectable obj;
	if (FAILED(diagnostics->GetIInspectableFromHandle(handle,
		reinterpret_cast<::IInspectable**>(winrt::put_abi(obj))))) return;
	if (auto element = obj.try_as<FrameworkElement>())
	{
		// Change children outside the visual tree notification.
		auto schedule = [](FrameworkElement const& target) {
			target.DispatcherQueue().TryEnqueue([weak = make_weak(target)]() noexcept {
				try { if (auto current = weak.get()) StyleBoard(current); }
				catch (...) { TSMLOG(L"Widgets style failed hr=0x%08X", to_hresult().value); }
			});
		};
		if (element.IsLoaded()) schedule(element);
		element.Loaded([schedule](auto const& sender, auto const&) noexcept {
			try { schedule(sender.template as<FrameworkElement>()); } catch (...) {}
		});
	}
}
