#pragma once
#include "PanelRules.h"
#include "Log.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <utility>

// Compiled once per XAML runtime. Each translation unit supplies the XAML
// namespace and the dispatcher for that host. Never cross the two ABIs.
namespace
{
	using namespace ux;
	using namespace ux::Controls;
	using namespace ux::Controls::Primitives;
	using namespace ux::Media;
	using namespace ux::Media::Animation;
	using namespace ux::Shapes;
	using namespace winrt;
	using namespace winrt::Windows::UI;
	using tsm::Host;

	bool PanelRoot(Host host, DependencyObject const& node)
	{
		if (host == Host::Explorer)
		{
			const auto type = get_class_name(node);
			if (tsm::IsInputSwitcher(type) || type == L"SystemTray.NotificationAreaOverflow") return true;
		}
		auto grid = node.try_as<Grid>();
		if (!grid) return false;
		const auto name = grid.Name();
		switch (host)
		{
		case Host::Widgets: return name == L"WidgetBoardContent";
		case Host::Shell:
		case Host::ShellExperience:
			return name == L"ControlCenterRegion" || name == L"MediaTransportControlsRegion" ||
				name == L"CalendarCenterGrid" || name == L"NotificationCenterGrid" ||
				name == L"ToastCenterMainGrid";
		default: return false;
		}
	}

	bool NativeAccent(Brush const& brush)
	{
		auto solid = brush.try_as<SolidColorBrush>();
		if (!solid || !solid.Color().A) return false;
		const auto c = solid.Color();
		using ViewManagement::UIColorType;
		ViewManagement::UISettings settings;
		for (auto tone : { UIColorType::Accent, UIColorType::AccentLight1, UIColorType::AccentDark1,
			UIColorType::AccentLight2, UIColorType::AccentDark2, UIColorType::AccentLight3, UIColorType::AccentDark3 })
		{
			const auto color = settings.GetColorValue(tone);
			if (color.R == c.R && color.G == c.G && color.B == c.B) return true;
		}
		return false;
	}

	// The card renderer may reuse brushes from a previous Windows palette.
	// A direct label in an Adaptive Cards action is recognizable independently
	// of that palette. Do not treat a whole clickable card as a single label.
	bool CardButtonLabel(FrameworkElement const& part)
	{
		if (!part.try_as<TextBlock>() && !part.try_as<RichTextBlock>()) return false;
		auto node = VisualTreeHelper::GetParent(part);
		if (!node) return false;
		if (get_class_name(node) == L"AdaptiveCards.Rendering.WinUI3.WholeItemsPanel")
		{
			node = VisualTreeHelper::GetParent(node);
			if (!node.try_as<Grid>()) return false;
			node = VisualTreeHelper::GetParent(node);
		}
		if (!node.try_as<ContentPresenter>()) return false;
		node = VisualTreeHelper::GetParent(node);
		if (node.try_as<Grid>() || node.try_as<Border>()) node = VisualTreeHelper::GetParent(node);
		return !!node.try_as<ButtonBase>();
	}

	// Adaptive card actions can be a button, a text element or an inline
	// hyperlink. Inspect the brush and structure only. Keep imagery and
	// independently colored card data (such as market changes) untouched.
	template<class Visit>
	void VisitLinks(Documents::InlineCollection const& inlines, bool action, Visit const& visit)
	{
		for (auto line : inlines)
		{
			// Adaptive Cards assigns the accent twice, to the TextBlock and to
			// its Run. A local ink brush wins over the inherited text color.
			auto property = Documents::TextElement::ForegroundProperty();
			const bool hyperlink = !!line.try_as<Documents::Hyperlink>();
			if (hyperlink || (line.ReadLocalValue(property) != DependencyProperty::UnsetValue() &&
				(action || NativeAccent(line.GetAnimationBaseValue(property).try_as<Brush>())))) visit(line);
			if (auto span = line.try_as<Documents::Span>()) VisitLinks(span.Inlines(), action || hyperlink, visit);
		}
	}

	template<class Visit>
	void VisitCardActions(FrameworkElement const& part, Visit const& visit)
	{
		const bool action = CardButtonLabel(part);
		if (auto text = part.try_as<TextBlock>())
		{
			if (action || NativeAccent(text.GetAnimationBaseValue(TextBlock::ForegroundProperty()).try_as<Brush>())) visit(text);
			VisitLinks(text.Inlines(), action, visit);
		}
		else if (auto rich = part.try_as<RichTextBlock>())
		{
			if (action || NativeAccent(rich.GetAnimationBaseValue(RichTextBlock::ForegroundProperty()).try_as<Brush>())) visit(rich);
			for (auto block : rich.Blocks())
				if (auto paragraph = block.try_as<Documents::Paragraph>()) VisitLinks(paragraph.Inlines(), action, visit);
		}
	}

	bool QuickTile(Host host, Control const& control)
	{
		if (!control || (host != Host::Shell && host != Host::ShellExperience)) return false;
		const auto name = control.Name();
		return name == L"ToggleButton" || name == L"SplitL2Button" ||
			get_class_name(control) == L"ControlCenter.PaginatedToggleButton";
	}

	// The holiday name is a separate label from the day number. Calendar
	// cells are recycled, so identify them by template role, never by text.
	Control CalendarLabelOwner(TextBlock const& label)
	{
		if (label.Name() != L"LunarTextBlock") return nullptr;
		CalendarViewDayItem day{ nullptr };
		for (auto node = VisualTreeHelper::GetParent(label); node; node = VisualTreeHelper::GetParent(node))
		{
			if (!day) day = node.try_as<CalendarViewDayItem>();
			if (auto grid = node.try_as<Grid>(); grid && grid.Name() == L"CalendarCenterGrid")
				return day;
		}
		return nullptr;
	}

	SolidColorBrush HolidayBrush(TextBlock const& label)
	{
		auto base = label.GetAnimationBaseValue(TextBlock::ForegroundProperty()).try_as<SolidColorBrush>();
		if (!base || !base.Opacity()) return nullptr;
		const auto c = base.Color();
		// The shell can keep the previous accent until it refreshes the
		// month. Leave neutral, dimmed and transparent labels untouched.
		if (!c.A || (c.R == c.G && c.G == c.B)) return nullptr;
		return base;
	}

	Control HighlightOwner(FrameworkElement const& part, Host host)
	{
		if (auto label = part.try_as<TextBlock>(); label && (host == Host::ShellExperience || host == Host::Shell))
			return CalendarLabelOwner(label);
		const auto name = part.Name();
		const bool sliderPart = name == L"SliderInnerThumb" || name == L"HorizontalDecreaseRect" ||
			name == L"VerticalDecreaseRect" || name == L"HorizontalTrackValueRect" || name == L"VerticalTrackValueRect";
		const bool item = part.try_as<ListViewItemPresenter>() || part.try_as<GridViewItemPresenter>();
		const auto presenter = part.try_as<ContentPresenter>();
		Control owner = part.try_as<Control>();
		// Start and Search are dedicated hosts. Explorer and the notification
		// process also own unrelated surfaces, so require their flyout root.
		bool scoped = host == Host::Start || host == Host::Search;
		if (part.try_as<Button>())
		{
			if (host == Host::Widgets)
			{
				if (!NativeAccent(part.GetAnimationBaseValue(Control::ForegroundProperty()).try_as<Brush>()))
					return nullptr;
			}
			else
			{
				auto parent = VisualTreeHelper::GetParent(part).try_as<Grid>();
				if (!parent || parent.Name() != L"DoNotDisturbSubtext") return nullptr;
			}
		}
		for (auto node = VisualTreeHelper::GetParent(part); node; node = VisualTreeHelper::GetParent(node))
		{
			if (!owner)
			{
				if (item) owner = node.try_as<SelectorItem>();
				else if (presenter)
				{
					// The Win+N bell wraps its presenter in a template Grid.
					if (node.try_as<Grid>() || node.try_as<Border>()) continue;
					auto button = node.try_as<Control>();
					if (!QuickTile(host, button))
					{
						if (!button.try_as<ButtonBase>()) return nullptr;
						if (!button.try_as<ToggleButton>() && !NativeAccent(part.GetAnimationBaseValue(
							ContentPresenter::BackgroundProperty()).try_as<Brush>())) return nullptr;
					}
					owner = button;
				}
				else if (name == L"SwitchCurtain") owner = node.try_as<ToggleSwitch>();
				else if (sliderPart)
				{
					if (auto slider = node.try_as<Slider>())
					{
						if (slider.Resources().HasKey(box_value(L"TranslucentSM.SettingsSlider"))) return slider;
						owner = slider;
					}
				}
				else owner = node.try_as<Control>();
			}
			if (!scoped) scoped = PanelRoot(host, node);
			if (scoped && owner) return owner;
		}
		return nullptr;
	}

	// A zero-duration overlay leaves the template's resource references and
	// bindings intact. Stopping it exposes the current native brush, including
	// theme, disabled and unchecked state changes made while it was active.
	void OverlayValue(Storyboard const& story, DependencyObject const& part, const wchar_t* property,
		winrt::Windows::Foundation::IInspectable const& value)
	{
		DiscreteObjectKeyFrame frame;
		frame.KeyTime(KeyTime{});
		frame.Value(value);
		ObjectAnimationUsingKeyFrames animation;
		animation.KeyFrames().Append(frame);
		Storyboard::SetTarget(animation, part);
		Storyboard::SetTargetProperty(animation, property);
		story.Children().Append(animation);
	}

	void Paint(Storyboard const& story, DependencyObject const& part, const wchar_t* property, Color color)
	{
		OverlayValue(story, part, property, SolidColorBrush(color));
	}

	struct Highlight : std::enable_shared_from_this<Highlight>
	{
		Host host;
		weak_ref<FrameworkElement> target;
		weak_ref<Control> control;
		Storyboard overlay{ nullptr };
		ViewManagement::AccessibilitySettings accessibility;
		ViewManagement::AccessibilitySettings::HighContrastChanged_revoker contrastChanged;
		int64_t enabledToken = 0, stateToken = 0;
		DependencyProperty stateProperty{ nullptr };
		bool queued = false;
		bool detached = false;
		bool selectedByState = false;
		DispatcherTimer linkTimer{ nullptr };
		bool verified = false;

		Highlight(FrameworkElement const& part, Host context) : host(context), target(make_weak(part)) {}

		static bool Matches(Brush const& brush, Color color)
		{
			auto solid = brush.try_as<SolidColorBrush>();
			return solid && solid.Color() == color;
		}

		void Observe(Control const& owner)
		{
			control = make_weak(owner);
			auto changed = [weak = weak_from_this()](auto const&, auto const&) noexcept {
				if (auto binding = weak.lock()) binding->Schedule();
			};
			enabledToken = owner.RegisterPropertyChangedCallback(Control::IsEnabledProperty(), changed);
			if (owner.try_as<ToggleButton>()) stateProperty = ToggleButton::IsCheckedProperty();
			else if (owner.try_as<ToggleSwitch>()) stateProperty = ToggleSwitch::IsOnProperty();
			else if (owner.try_as<SelectorItem>()) stateProperty = SelectorItem::IsSelectedProperty();
			else if (owner.try_as<CalendarViewDayItem>()) stateProperty = CalendarViewDayItem::DateProperty();
			else stateProperty = nullptr;
			if (stateProperty) stateToken = owner.RegisterPropertyChangedCallback(stateProperty, changed);
		}

		void Disconnect()
		{
			if (auto owner = control.get())
			{
				owner.UnregisterPropertyChangedCallback(Control::IsEnabledProperty(), enabledToken);
				if (stateProperty) owner.UnregisterPropertyChangedCallback(stateProperty, stateToken);
			}
			control = {};
		}

		void Clear()
		{
			selectedByState = false;
			auto previous = std::exchange(overlay, nullptr);
			if (previous) previous.Stop();
		}

		// A card can replace its inline collection without replacing the
		// TextBlock. Validate just the handful of action labels while loaded.
		void CheckCardInk() noexcept
		{
			try
			{
				if (queued || detached || !overlay) return;
				auto part = target.get();
				if (!part) return;
				Color expected = part.ActualTheme() == ElementTheme::Dark ? Colors::White() : Colors::Black();
				expected.A = 0xE8;
				unsigned checked = 0, wrong = 0;
				VisitCardActions(part, [&](auto const& text) {
					++checked;
					if (!Matches(text.Foreground(), expected)) ++wrong;
				});
				if ((!verified || wrong) && tsmlog::Enabled())
					TSMLOG(L"Widget link brushes=%u mismatches=%u", checked, wrong);
				verified = !wrong;
				if (wrong || !checked) Schedule();
			}
			catch (...) { TSMLOG(L"Widget label refresh failed hr=0x%08X", winrt::to_hresult().value); }
		}

		void WatchCardInk()
		{
			linkTimer = DispatcherTimer();
			linkTimer.Interval(std::chrono::milliseconds(800));
			linkTimer.Tick([weak = weak_from_this()](auto const& timer, auto const&) noexcept {
				if (auto binding = weak.lock()) binding->CheckCardInk();
				else try { timer.template as<DispatcherTimer>().Stop(); } catch (...) {}
			});
			linkTimer.Start();
		}

		void Refresh()
		{
			auto part = target.get();
			// A queued update can race page navigation. Never call Stop on a
			// storyboard whose target is leaving the XAML tree.
			// IsLoaded can be false on a visible template child even when the
			// owner is loaded. Use the explicit Unloaded/Loaded lifetime here.
			if (!part || detached) return;
			auto owner = control.get();
			if (!owner || !owner.IsEnabled() ||
				accessibility.HighContrast() || HighlightOwner(part, host) != owner)
				return Clear();

			const bool dark = part.ActualTheme() == ElementTheme::Dark;
			const Color ink = dark ? Colors::White() : Colors::Black();
			auto tone = [ink](uint8_t alpha) { auto c = ink; c.A = alpha; return c; };
			const auto tile = tone(0x44), hover = tone(0x50), pressed = tone(0x38);
			const auto bar = tone(0xCA), thumb = tone(0xE0);

			// Only replace the relevant brushes. In particular, the calendar
			// draws today's circle itself and lists draw their own selection bar.
			Storyboard story;
			bool byState = false;
			auto paint = [&](const wchar_t* property, Color color) { Paint(story, part, property, color); };
			if (part.try_as<CalendarView>())
			{
				paint(L"TodayBackground", tile);
				paint(L"TodayHoverBackground", hover);
				paint(L"TodayPressedBackground", pressed);
				paint(L"TodayForeground", ink);
				paint(L"SelectedForeground", ink);
				paint(L"SelectedBorderBrush", bar);
				paint(L"SelectedHoverBorderBrush", thumb);
				paint(L"SelectedPressedBorderBrush", bar);
			}
			else if (auto label = part.try_as<TextBlock>(); label && owner.try_as<CalendarViewDayItem>())
			{
				auto base = HolidayBrush(label);
				if (!base) return Clear();
				// Bold text distinguishes holidays without a bright accent. Scale
				// the native alpha so adjacent months retain their dimming.
				constexpr winrt::Windows::UI::Text::FontWeight bold{ 700 };
				const auto neutral = tone(static_cast<uint8_t>(base.Color().A * base.Opacity() * 0.92 + 0.5));
				if (overlay && Matches(label.Foreground(), neutral) && label.FontWeight() == bold) return;
				paint(L"Foreground", neutral);
				OverlayValue(story, label, L"FontWeight", box_value(bold));
			}
			else if (part.try_as<ListViewItemPresenter>() || part.try_as<GridViewItemPresenter>())
			{
				auto item = owner.try_as<SelectorItem>();
				if (!item || !item.IsSelected()) return Clear();
				paint(L"SelectedBackground", tile);
				paint(L"SelectedPointerOverBackground", hover);
				paint(L"SelectedForeground", ink);
				if (part.try_as<ListViewItemPresenter>())
				{
					paint(L"SelectedPressedBackground", pressed);
					paint(L"SelectionIndicatorBrush", bar);
					paint(L"SelectionIndicatorPointerOverBrush", thumb);
					paint(L"SelectionIndicatorPressedBrush", bar);
				}
			}
			else if (auto presenter = part.try_as<ContentPresenter>())
			{
				const auto toggle = owner.try_as<ToggleButton>();
				const auto checked = toggle ? toggle.IsChecked() : nullptr;
				const bool tilePart = QuickTile(host, owner);
				bool selected = checked && checked.Value();
				bool checkedState = false, over = false, down = false;
				for (auto group : VisualStateManager::GetVisualStateGroups(part))
				{
					if (auto state = group.CurrentState())
					{
						const auto current = state.Name();
						const std::wstring_view name = current;
						if (name.find(L"Checked") == 0) checkedState = true;
						if (name.find(L"PointerOver") != name.npos) over = true;
						if (name.find(L"Pressed") != name.npos) down = true;
					}
				}
				if (!selected && (tilePart || !toggle))
				{
					// A split arrow may follow the primary button via a visual
					// state alone. The base brush excludes the state's animation.
					// Don't mistake a stale Checked state after IsChecked falls
					// for a new selection, or our own overlay for a native fill.
					if (tilePart && checkedState)
						selected = overlay ? selectedByState : presenter.Background() != owner.Background();
					else if (!toggle)
						selected = checkedState || NativeAccent(part.GetAnimationBaseValue(
							ContentPresenter::BackgroundProperty()).try_as<Brush>());
				}
				if (tilePart && tsmlog::Enabled())
				{
					static std::atomic<unsigned> traced{ 0 };
					if (traced.fetch_add(1) < 50)
						TSMLOG(L"Quick tile split=%d checked=%d selected=%d hover=%d pressed=%d",
							owner.Name() == L"SplitL2Button", checked && checked.Value(), selected, over, down);
				}
				if (!selected) return Clear();
				const auto fill = down ? pressed : over ? hover : tile;
				byState = tilePart && !(checked && checked.Value());
				if (overlay && byState == selectedByState &&
					Matches(presenter.Background(), fill) && Matches(presenter.Foreground(), ink)) return;
				paint(L"Background", fill);
				paint(L"Foreground", ink);
			}
			else if (host == Host::Widgets && (part.try_as<TextBlock>() || part.try_as<RichTextBlock>()))
			{
				VisitCardActions(part, [&](DependencyObject const& text) {
					Paint(story, text, L"Foreground", tone(0xE8));
				});
				if (!story.Children().Size()) return Clear();
			}
			else if (part.try_as<HyperlinkButton>() || part.try_as<Button>())
			{
				// Preserve the link's underline and native interaction behavior.
				paint(L"Foreground", tone(0xE8));
			}
			else if (part.try_as<ProgressBar>() || part.try_as<ProgressRing>())
			{
				if (!NativeAccent(part.GetAnimationBaseValue(Control::ForegroundProperty()).try_as<Brush>()))
					return Clear();
				paint(L"Foreground", bar);
			}
			else
			{
				if (auto sw = owner.try_as<ToggleSwitch>(); sw && !sw.IsOn()) return Clear();
				const auto name = part.Name();
				if (name == L"CheckBoxRectangle" || name == L"CheckOuterEllipse")
				{
					auto toggle = owner.try_as<ToggleButton>();
					auto checked = toggle ? toggle.IsChecked() : nullptr;
					if (!checked || !checked.Value()) return Clear();
				}
				const auto fill = name == L"SliderInnerThumb" ? thumb :
					(name == L"SwitchCurtain" || name == L"SelectedBackground" || name == L"TodayBackground" ||
					name == L"CheckBoxRectangle" || name == L"CheckOuterEllipse") ? tile : bar;
				if (auto shape = part.try_as<Shape>())
				{
					if (overlay && Matches(shape.Fill(), fill)) return;
					paint(L"Fill", fill);
				}
				else paint(L"Background", fill);
			}

			Clear();
			selectedByState = byState;
			overlay = story;
			overlay.Begin();
			overlay.SkipToFill();
			static std::atomic<unsigned> logged{ 0 };
			if (tsmlog::Enabled() && logged.fetch_add(1) < 80)
				TSMLOG(L"Highlight %s part=%s dark=%d", get_class_name(owner).c_str(),
					get_class_name(part).c_str(), dark);
		}

		void Schedule() noexcept
		{
			if (queued) return;
			try
			{
				auto part = target.get();
				if (!part || detached) return;
				queued = true;
				if (!EnqueueHighlight(HighlightDispatcher(part), [self = shared_from_this()]() noexcept {
					try { self->Refresh(); }
					catch (...) { TSMLOG(L"Highlight failed hr=0x%08X", winrt::to_hresult().value); }
					self->queued = false;
				})) queued = false;
			}
			catch (...) { queued = false; }
		}
	};

	void BindHighlight(FrameworkElement const& part, Host host);

	// Most cached days have no holiday. Only allocate a full binding when
	// Windows assigns a colored brush, including when a date is recycled.
	bool PrepareCalendarLabel(TextBlock const& label, Host host)
	{
		auto resources = label.Resources();
		const auto pending = box_value(L"TranslucentSM.CalendarLabel");
		const auto property = TextBlock::ForegroundProperty();
		if (HolidayBrush(label))
		{
			if (resources.HasKey(pending))
			{
				label.UnregisterPropertyChangedCallback(property, unbox_value<int64_t>(resources.Lookup(pending)));
				resources.Remove(pending);
			}
			return true;
		}
		if (resources.HasKey(pending)) return false;
		auto token = label.RegisterPropertyChangedCallback(property,
			[host](DependencyObject const& sender, auto const&) noexcept {
				try
				{
					auto text = sender.as<TextBlock>();
					if (!HolidayBrush(text)) return;
					EnqueueHighlight(HighlightDispatcher(text), [weak = make_weak(text), host]() noexcept {
						try { if (auto current = weak.get()) BindHighlight(current, host); }
						catch (...) { TSMLOG(L"Calendar label binding failed hr=0x%08X", to_hresult().value); }
					});
				}
				catch (...) { TSMLOG(L"Calendar label change failed hr=0x%08X", to_hresult().value); }
			});
		resources.Insert(pending, box_value(token));
		return false;
	}

	void BindHighlight(FrameworkElement const& part, Host host)
	{
		if (host == Host::Widgets && (part.try_as<TextBlock>() || part.try_as<RichTextBlock>()))
		{
			bool link = false;
			VisitCardActions(part, [&](DependencyObject const&) { link = true; });
			if (!link) return;
		}
		auto owner = HighlightOwner(part, host);
		if (!owner) return;
		const auto marker = box_value(L"TranslucentSM.Highlight");
		if (part.Resources().HasKey(marker)) return;
		const bool calendarLabel = (host == Host::ShellExperience || host == Host::Shell) && part.try_as<TextBlock>();
		if (calendarLabel && !PrepareCalendarLabel(part.as<TextBlock>(), host)) return;
		auto binding = std::make_shared<Highlight>(part, host);
		auto changed = [binding](auto const&, auto const&) noexcept { binding->Schedule(); };
		if (part.try_as<ContentPresenter>() && !part.try_as<ListViewItemPresenter>() && !part.try_as<GridViewItemPresenter>())
		{
			part.RegisterPropertyChangedCallback(ContentPresenter::BackgroundProperty(), changed);
			part.RegisterPropertyChangedCallback(ContentPresenter::ForegroundProperty(), changed);
			for (auto group : VisualStateManager::GetVisualStateGroups(part))
				group.CurrentStateChanged(changed);
		}
		else if (part.try_as<Shape>()) part.RegisterPropertyChangedCallback(Shape::FillProperty(), changed);
		else if (calendarLabel)
		{
			part.RegisterPropertyChangedCallback(TextBlock::ForegroundProperty(), changed);
			part.RegisterPropertyChangedCallback(TextBlock::TextProperty(), changed);
		}

		// Template controls outlive individual parts. Revoke callbacks on unload
		// and find the new parent again when Windows reuses a template.
		binding->Observe(owner);
		if (host == Host::Widgets && CardButtonLabel(part)) binding->WatchCardInk();
		part.ActualThemeChanged(changed);
		part.Loaded([binding](auto const& sender, auto const&) noexcept {
			try
			{
				if (binding->detached)
				{
					if (auto parent = HighlightOwner(sender.template as<FrameworkElement>(), binding->host))
						binding->Observe(parent);
					binding->detached = false;
					if (binding->linkTimer && binding->control.get()) binding->linkTimer.Start();
				}
				// A recycled part outside the original panel needs its native
				// brush restored too. Refresh only once it is attached again.
				binding->Schedule();
			}
			catch (...) { TSMLOG(L"Highlight reload failed hr=0x%08X", winrt::to_hresult().value); }
		});
		part.Unloaded([binding](auto const&, auto const&) noexcept {
			binding->detached = true;
			try { if (binding->linkTimer) binding->linkTimer.Stop(); } catch (...) {}
			try { binding->Disconnect(); } catch (...) {}
			// Stopping a storyboard here re-enters XAML while ShellHost tears
			// down the audio page. Let discarded parts release their overlay
			// naturally and reconcile surviving parts after Loaded instead.
		});
		// A desktop WinUI island may not have a CoreWindow for this optional
		// notification. The initial and ActualThemeChanged checks still apply.
		try
		{
			binding->contrastChanged = binding->accessibility.HighContrastChanged(auto_revoke,
				[weak = std::weak_ptr<Highlight>(binding), dispatcher = HighlightDispatcher(part)](auto const&, auto const&) noexcept {
					try
					{
						EnqueueHighlight(dispatcher, [weak]() noexcept {
							if (auto current = weak.lock()) current->Schedule();
						});
					}
					catch (...) {}
				});
		}
		catch (winrt::hresult_error const&) {}
		part.Resources().Insert(marker, box_value(true));
		binding->Schedule();
	}
}
