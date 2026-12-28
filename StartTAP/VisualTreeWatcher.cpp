#include "VisualTreeWatcher.h"
#include "misc.h"
#include "Log.h"
#include "Helpers.h"
#include "SettingsWatch.h"
#include "Highlights.h"
#include "Diagnostics.h"
#include <winrt/Windows.UI.Composition.h>
#include <cmath>
#include <memory>

void StyleWidgetElement(IXamlDiagnostics* diagnostics, InstanceHandle handle);

namespace
{
	using namespace tsm;

	Host CurrentHost()
	{
		wchar_t path[MAX_PATH]{};
		DWORD length = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
		if (!length || length >= ARRAYSIZE(path)) return Host::Unknown;
		const auto slash = wcsrchr(path, L'\\');
		return HostFor(slash ? slash + 1 : path);
	}

	Brush Background(FrameworkElement const& element)
	{
		if (auto border = element.try_as<Border>()) return border.Background();
		if (auto panel = element.try_as<Panel>()) return panel.Background();
		if (auto control = element.try_as<Control>()) return control.Background();
		return nullptr;
	}

	bool SetBackground(FrameworkElement const& element, Brush const& brush)
	{
		if (auto border = element.try_as<Border>()) border.Background(brush);
		else if (auto panel = element.try_as<Panel>()) panel.Background(brush);
		else if (auto control = element.try_as<Control>()) control.Background(brush);
		else return false;
		return true;
	}

	bool InsideInputSwitcher(DependencyObject element)
	{
		// Query live ancestry only for acrylic candidates. Removed/reused diagnostics
		// handles and simultaneous flyouts on different UI threads share no state.
		while ((element = VisualTreeHelper::GetParent(element)))
		{
			if (IsInputSwitcher(winrt::get_class_name(element))) return true;
		}
		return false;
	}

	bool InsideDesktopToast(DependencyObject element)
	{
		// Desktop banners and the saved notifications in Win+N can use the
		// same card template. Only paint the border in the desktop toast host.
		while ((element = VisualTreeHelper::GetParent(element)))
		{
			if (auto grid = element.try_as<Grid>())
			{
				const auto name = grid.Name();
				if (name == L"NotificationCenterGrid") return false;
				if (name == L"ToastCenterMainGrid") return true;
			}
			if (get_class_name(element) == L"ActionCenter.ToastCenterView") return true;
		}
		return false;
	}

	DependencyProperty BackgroundProperty(FrameworkElement const& target)
	{
		if (target.try_as<Border>()) return Border::BackgroundProperty();
		if (target.try_as<Panel>()) return Panel::BackgroundProperty();
		if (target.try_as<Control>()) return Control::BackgroundProperty();
		return nullptr;
	}

	// Callbacks belong to the element and hold no strong reference back to it.
	// Coalesce template updates on its dispatcher, outside property notification.
	struct BackgroundBinding : std::enable_shared_from_this<BackgroundBinding>
	{
		weak_ref<FrameworkElement> target;
		Surface surface;
		bool applying = false;
		bool queued = false;
		SettingsWatch settingsWatch;

		void ObserveSettings(CoreDispatcher const& dispatcher)
		{
			settingsWatch.Start([dispatcher, weak = weak_from_this()] {
				dispatcher.RunAsync(CoreDispatcherPriority::Normal, [weak]() noexcept {
					if (auto binding = weak.lock())
					{
						binding->settingsWatch.Arm();
						binding->Refresh();
					}
				});
			});
		}

		BackgroundBinding(FrameworkElement const& element, Surface kind)
			: target(make_weak(element)), surface(kind) {}

		void Refresh() noexcept
		{
			if (applying) return;
			applying = true;
			try
			{
				if (auto element = target.get())
				{
					const auto values = TintSettings::ReadCurrent();
					if (ApplyBackground(element, surface, values))
					{
						auto painted = Background(element).try_as<AcrylicBrush>();
						if (painted && tsmlog::Enabled())
						{
							auto base = painted.try_as<IXamlCompositionBrushBaseProtected>();
							auto render = base ? base.CompositionBrush() : nullptr;
							TSMLOG(L"Acrylic %d name=%s tint=%.2f lum=%.2f rgb=%06X op=%.2f render=%s",
								static_cast<int>(surface), element.Name().c_str(), painted.TintOpacity(),
								painted.TintLuminosityOpacity().Value(), values.rgb, painted.Opacity(),
								render ? get_class_name(render).c_str() : L"pending");
						}
					}
				}
			}
			catch (...) { TSMLOG(L"Flyout update failed hr=0x%08X", winrt::to_hresult().value); }
			applying = false;
		}

		void Schedule() noexcept
		{
			if (queued || applying) return;
			try
			{
				auto element = target.get();
				if (!element) return;
				queued = true;
				element.Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [self = shared_from_this()]() noexcept {
					self->queued = false;
					self->Refresh();
				});
			}
			catch (...) { queued = false; }
		}
	};

	void ApplySurface(FrameworkElement const& element, Surface surface, Host host)
	{
		if (surface == Surface::Highlight)
		{
			WatchHighlight(element, host);
			return;
		}
		if (surface == Surface::StartRoot)
		{
			if (auto root = element.try_as<Grid>()) AddSettingsPanel(root);
			return;
		}

		if (surface == Surface::InputRoot)
		{
			// Some builds report the unnamed background before its parent. Resolve
			// it again from the complete switcher template when the root loads.
			auto overlay = FindDescendantByName(element, L"OverlayPanel");
			if (overlay)
			{
				auto background = VisualTreeHelper::GetParent(overlay).try_as<Grid>();
				if (background && background.Name().empty())
					WatchBackground(background, Surface::InputCandidate);
			}
			return;
		}
		if (surface == Surface::InputCandidate &&
			(!Background(element).try_as<AcrylicBrush>() || !InsideInputSwitcher(element))) return;
		WatchBackground(element, surface);
	}

	void LogElementProperties(FrameworkElement const& element)
	{
		auto bg = Background(element);
		if (auto acrylic = bg.try_as<AcrylicBrush>())
		{
			auto luminosity = acrylic.TintLuminosityOpacity();
			const auto c = acrylic.TintColor();
			const auto f = acrylic.FallbackColor();
			TSMLOG(L"PROPS AcrylicBrush tint=%.2f lum=%.2f op=%.2f host=%d color=%02X%02X%02X%02X fallback=%02X%02X%02X%02X",
				acrylic.TintOpacity(), luminosity ? luminosity.Value() : -1.0, acrylic.Opacity(),
				acrylic.BackgroundSource() == AcrylicBackgroundSource::HostBackdrop, c.A, c.R, c.G, c.B, f.A, f.R, f.G, f.B);
		}
		else if (auto solid = bg.try_as<SolidColorBrush>())
		{
			auto c = solid.Color();
			TSMLOG(L"PROPS SolidColorBrush color=#%02X%02X%02X%02X op=%.2f",
				c.A, c.R, c.G, c.B, solid.Opacity());
		}
	}
}

void tsm::WatchBackground(FrameworkElement const& element, Surface surface)
{
	if (!element || (!IsFlyout(surface) && surface != Surface::StartBackground &&
		surface != Surface::StartUnderlay && surface != Surface::Search)) return;
	if (surface == Surface::Toast && !InsideDesktopToast(element)) return;
	auto property = BackgroundProperty(element);
	if (!property) return;
	const auto marker = box_value(L"TranslucentSM.BackgroundBinding");
	if (element.Resources().HasKey(marker))
	{
		// A diagnostics replay can revisit a bound element whose brush was
		// modified in place. Recheck it without adding more event handlers.
		if (surface == Surface::Overflow || surface == Surface::OverflowContainer ||
			surface == Surface::InputCandidate)
			ApplyBackground(element, surface, TintSettings::ReadCurrent());
		return;
	}

	auto binding = std::make_shared<BackgroundBinding>(element, surface);
	binding->ObserveSettings(element.Dispatcher());
	auto changed = [binding](DependencyObject const&, DependencyProperty const&) noexcept {
		binding->Schedule();
	};
	element.RegisterPropertyChangedCallback(property, changed);
	element.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(), changed);
	element.Loaded([binding](auto const&, auto const&) noexcept { binding->Schedule(); });
	element.ActualThemeChanged([binding](auto const&, auto const&) noexcept { binding->Schedule(); });
	element.Resources().Insert(marker, box_value(true));
	binding->Refresh();
}

bool tsm::ApplyBackground(FrameworkElement const& element, Surface surface, TintSettings settings)
{
	if (!element || surface == Surface::None || surface == Surface::StartRoot ||
		surface == Surface::InputRoot || surface == Surface::Highlight) return false;
	if (surface == Surface::Toast && !InsideDesktopToast(element)) return false;
	auto bg = Background(element);
	auto original = bg.try_as<AcrylicBrush>();
	if (!original && (surface == Surface::InputCandidate || surface == Surface::OverflowContainer ||
		surface == Surface::Media || surface == Surface::StartUnderlay)) return false;

	if (bg && !original && !bg.try_as<SolidColorBrush>()) return false;
	const auto color = settings.ColorValue<Color>();
	auto fallback = settings.FallbackValue<Color>();
	if (ViewManagement::AccessibilitySettings().HighContrast() || !ViewManagement::UISettings().AdvancedEffectsEnabled())
		fallback.A = 255;
	// Preserve the template's source. Some hosts supply their own blurred
	// backing visual behind XAML and use in-app acrylic above that visual.
	const auto source = original ? original.BackgroundSource() :
		(surface == Surface::Toast ? AcrylicBackgroundSource::Backdrop : AcrylicBackgroundSource::HostBackdrop);
	const double tint = surface == Surface::StartUnderlay ? 0.0 : settings.tint;
	if (original &&
		!original.AlwaysUseFallback() && original.TintColor() == color && original.FallbackColor() == fallback)
	{
		auto lum = original.TintLuminosityOpacity();
		if (lum && std::abs(original.TintOpacity() - tint) < 0.0001 &&
			std::abs(lum.Value() - settings.luminosity) < 0.0001 &&
			original.Opacity() == 1.0) return true;
	}

	// Keep the blurred layer at full coverage. Reducing Brush.Opacity mixes
	// sharp desktop pixels back in, even when the tint and luminosity match.
	AcrylicBrush brush;
	brush.BackgroundSource(source);
	if (original) brush.TintTransitionDuration(original.TintTransitionDuration());
	brush.AlwaysUseFallback(false);
	brush.TintColor(color);
	brush.FallbackColor(fallback);
	brush.Opacity(1.0);
	brush.TintOpacity(tint);
	brush.TintLuminosityOpacity(settings.luminosity);
	return SetBackground(element, brush);
}

VisualTreeWatcher::VisualTreeWatcher(winrt::com_ptr<IUnknown> const& site)
	: m_XamlDiagnostics(site.as<IXamlDiagnostics>()), m_host(CurrentHost())
{
	TSMLOG_INIT(nullptr);
	TSMLOG(L"watcher created host=%d", static_cast<int>(m_host));
}

void VisualTreeWatcher::AdviseVisualTreeChange(tsm::ExplorerSignals* explorer)
{
	// Advise can synchronously replay the tree. Keep this watcher alive during
	// registration without a permanent self-reference or a thread in its ctor.
	std::thread([watcher = get_strong(), explorer]() mutable {
		const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		HRESULT hr = init;
		try
		{
			winrt::check_hresult(init);
			const auto service = watcher->m_XamlDiagnostics.as<IVisualTreeService3>();
			auto subscribe = [&]() -> HRESULT {
				if (watcher->m_cancelled.load()) return E_ABORT;
				if (explorer) explorer->Begin();
				watcher->m_replaying = true;
				const auto status = service->AdviseVisualTreeChange(watcher.get());
				watcher->m_replaying = false;
				if (FAILED(status)) TSMLOG(L"XAML subscription hr=0x%08X", status);
				return status;
			};
			auto revoke = [&] { return service->UnadviseVisualTreeChange(watcher.get()); };
			auto activity = [&] { return watcher->m_activity.load(); };
			if (explorer && explorer->refresh && watcher->m_stop)
			{
				tsm::WatchExplorer(subscribe, revoke, [&] {
					return ExplorerActivity{ activity(), watcher->m_panelActivity.load() };
				}, [&](DWORD delay) {
					const auto reason = explorer->Wait(watcher->m_stop.get(), delay);
					if (reason == ExplorerWake::Refresh) TSMLOG(L"Explorer replay requested");
					return reason;
				}, [&](HRESULT status) {
					if (watcher->m_cancelled.load()) return;
					TSMLOG(L"Explorer watcher hr=0x%08X panel events=%u", status, watcher->m_panelActivity.load());
					explorer->Complete(status);
				});
				hr = E_ABORT;
			}
			else
			{
				hr = tsm::RegisterWatcher(subscribe, revoke, activity, [&](DWORD delay) {
					return watcher->m_stop && WaitForSingleObject(watcher->m_stop.get(), delay) == WAIT_TIMEOUT;
				});
			}
		}
		catch (...) { hr = winrt::to_hresult().value; }
		TSMLOG(L"watcher AdviseVisualTreeChange hr=0x%08X", hr);
		if (explorer && !watcher->m_cancelled.load()) explorer->Complete(hr);
		watcher = nullptr;
		if (SUCCEEDED(init)) CoUninitialize();
	}).detach();
}

FrameworkElement VisualTreeWatcher::FromHandle(InstanceHandle handle) const
{
	winrt::Windows::Foundation::IInspectable obj;
	if (!handle || FAILED(m_XamlDiagnostics->GetIInspectableFromHandle(handle,
		reinterpret_cast<::IInspectable**>(winrt::put_abi(obj))))) return nullptr;
	return obj.try_as<FrameworkElement>();
}

HRESULT VisualTreeWatcher::OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) noexcept
{
	return S_OK;
}

HRESULT VisualTreeWatcher::OnVisualTreeChange(ParentChildRelation relation, VisualElement element,
	VisualMutationType mutationType) noexcept
{
	if (mutationType != Add || m_host == Host::Unknown || m_cancelled.load()) return S_OK;
	m_activity.fetch_add(1, std::memory_order_relaxed);
	try
	{
		const std::wstring_view type = element.Type ? std::wstring_view(element.Type, SysStringLen(element.Type)) : L"";
		const std::wstring_view name = element.Name ? std::wstring_view(element.Name, SysStringLen(element.Name)) : L"";
		const auto surface = tsm::Match(m_host, type, name);
		if (m_host == Host::Widgets && surface != Surface::None)
		{
			StyleWidgetElement(m_XamlDiagnostics.get(), element.Handle);
			return S_OK;
		}
		static std::atomic<unsigned> logCount{ 0 };
		const bool log = surface != Surface::None && surface != Surface::InputCandidate && surface != Surface::Highlight &&
			tsmlog::Enabled() && logCount.fetch_add(1) < 2000;
		if (surface == Surface::None) return S_OK;
		auto target = FromHandle(element.Handle);
		if (log)
		{
			TSMLOG(L"ADD parent=0x%llX handle=0x%llX type=%s name=%s",
				relation.Parent, element.Handle, type.data(), name.data());
			try { if (target) LogElementProperties(target); } catch (...) {}
		}
		if (!target) return S_OK;
		if (m_host == Host::Explorer && (surface == Surface::Overflow || surface == Surface::InputRoot))
			m_panelActivity.fetch_add(1, std::memory_order_relaxed);

		// Initial diagnostics can arrive before templates, ancestors and theme
		// brushes exist. A one-shot Loaded handler also covers lazy flyouts.
		if (target.IsLoaded())
		{
			// Explorer can enumerate several XAML islands in one synchronous
			// replay. Avoid changing brushes in the middle of that traversal.
			if (m_host == Host::Explorer && m_replaying.load())
			{
				target.Dispatcher().RunAsync(CoreDispatcherPriority::Normal,
					[weak = make_weak(target), surface]() noexcept {
						try { if (auto current = weak.get()) ApplySurface(current, surface, Host::Explorer); }
						catch (...) { TSMLOG(L"Explorer style failed hr=0x%08X", winrt::to_hresult().value); }
					});
			}
			else ApplySurface(target, surface, m_host);
		}
		else
		{
			if (surface == Surface::InputCandidate && !Background(target).try_as<AcrylicBrush>() &&
				!InsideInputSwitcher(target)) return S_OK;
			auto token = std::make_shared<winrt::event_token>();
			*token = target.Loaded([surface, token, host = m_host](auto const& sender, auto const&) noexcept {
				try
				{
					auto loaded = sender.template as<FrameworkElement>();
					loaded.Loaded(*token);
					ApplySurface(loaded, surface, host);
				}
				catch (...) { TSMLOG(L"Loaded failed hr=0x%08X", winrt::to_hresult().value); }
			});
		}
	}
	catch (...) { TSMLOG(L"OnVisualTreeChange failed hr=0x%08X", winrt::to_hresult().value); }
	return S_OK;
}
