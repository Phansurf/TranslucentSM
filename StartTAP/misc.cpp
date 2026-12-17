#include "misc.h"
#include "Helpers.h"
#include "Highlights.h"
#include "VisualTreeWatcher.h"
#include "Log.h"
#include <cmath>
#include <memory>

namespace
{
	using namespace tsm;
	constexpr wchar_t ButtonName[] = L"TranslucentSMSettingsButton";

	// Capture the original layout per Start tree, including Auto (NaN) heights.
	// The controls own the event handlers, so keep only weak references back.
	struct Section
	{
		weak_ref<FrameworkElement> element;
		Visibility original = Visibility::Visible;
		double height = 0;
		int64_t token = 0;

		explicit Section(FrameworkElement const& item)
		{
			if (!item) return;
			element = make_weak(item);
			original = item.Visibility();
			if (original == Visibility::Visible)
			{
				const auto margin = item.Margin();
				height = item.ActualHeight() + margin.Top + margin.Bottom;
			}
		}

		void Hide(bool hidden)
		{
			auto item = element.get();
			if (!item) return;
			if (hidden && !token)
			{
				token = item.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(),
					[](DependencyObject const& sender, DependencyProperty const&) noexcept {
						try
						{
							auto control = sender.as<FrameworkElement>();
							if (control.Visibility() != Visibility::Collapsed)
								control.Visibility(Visibility::Collapsed);
						}
						catch (...) { TSMLOG(L"Could not keep Start section collapsed"); }
					});
				item.Visibility(Visibility::Collapsed);
			}
			else if (!hidden && token)
			{
				item.UnregisterPropertyChangedCallback(UIElement::VisibilityProperty(), token);
				token = 0;
				item.Visibility(original);
			}
		}
	};

	struct Layout
	{
		Section search, suggestions, more, header;
		weak_ref<Border> overlay;
		Brush savedOverlay{ nullptr };
		weak_ref<FrameworkElement> pinned;
		double originalHeight = 0, measuredHeight = 0;
		bool expanded = false;

		explicit Layout(Grid const& root) :
			search(FindDescendantByName(root, L"StartMenuSearchBox", L"StartDocked.SearchBoxToggleButton")),
			suggestions(FindDescendantByName(root, L"SuggestionsParentContainer")),
			more(FindDescendantByName(root, L"ShowMoreSuggestions")),
			header(FindDescendantByName(root, L"TopLevelSuggestionsListHeader"))
		{
			if (auto border = FindDescendantByName(root, L"AcrylicOverlay").try_as<Border>())
				overlay = make_weak(border);
			if (auto list = FindDescendantByName(root, L"StartMenuPinnedList"))
			{
				pinned = make_weak(list);
				originalHeight = list.Height();
				measuredHeight = std::isfinite(originalHeight) ? originalHeight : list.ActualHeight();
			}
		}

		void Apply()
		{
			const bool hideSearch = Read(HideSearch) != 0;
			const bool hideRecommended = Read(HideRecommended) != 0;
			search.Hide(hideSearch);
			if (auto border = overlay.get())
			{
				// The overlay can contain children. Hide only its paint and leave
				// any shared theme resource untouched.
				const bool hidden = Read(HideBorder) != 0;
				if (hidden && !savedOverlay && border.Background())
				{
					savedOverlay = border.Background();
					border.Background(SolidColorBrush(Colors::Transparent()));
				}
				else if (!hidden && savedOverlay)
				{
					border.Background(savedOverlay);
					savedOverlay = nullptr;
				}
			}
			suggestions.Hide(hideRecommended);
			more.Hide(hideRecommended);
			header.Hide(hideRecommended);
			if (auto list = pinned.get())
			{
				const double extra = suggestions.height + more.height + header.height;
				if (hideRecommended && measuredHeight > 0 && extra > 0)
				{
					list.Height(measuredHeight + extra + (hideSearch ? search.height : 0));
					expanded = true;
				}
				else if (expanded)
				{
					list.Height(originalHeight);
					expanded = false;
				}
			}
		}
	};

	void AddToggle(StackPanel const& panel, std::shared_ptr<Layout> const& layout,
		Setting setting, const wchar_t* label)
	{
		CheckBox toggle;
		toggle.Content(box_value(hstring(label)));
		toggle.IsChecked(Read(setting) != 0);
		toggle.Click([layout, setting](auto const& sender, auto const&) noexcept {
			try
			{
				auto box = sender.template as<CheckBox>();
				if (!Write(setting, box.IsChecked().Value() ? 1 : 0))
					box.IsChecked(Read(setting) != 0);
				layout->Apply();
			}
			catch (...) { TSMLOG(L"Could not update %s", setting.name); }
		});
		panel.Children().Append(toggle);
	}

	void AddSlider(StackPanel const& panel, Grid const& root, Setting setting, double width)
	{
		TextBlock label;
		label.FontSize(13.0);
		label.Text(setting.name);
		panel.Children().Append(label);

		Slider slider;
		slider.Minimum(0);
		slider.Maximum(100);
		slider.StepFrequency(1);
		slider.Width(width);
		slider.Value(Read(setting));
		slider.Resources().Insert(box_value(L"TranslucentSM.SettingsSlider"), box_value(true));
		slider.Loaded([](auto const& sender, auto const&) noexcept {
			try
			{
				auto control = sender.template as<Slider>();
				for (auto name : { L"HorizontalDecreaseRect", L"HorizontalTrackValueRect", L"SliderInnerThumb" })
					if (auto part = FindDescendantByName(control, name)) WatchHighlight(part);
			}
			catch (...) { TSMLOG(L"Settings slider highlight failed hr=0x%08X", winrt::to_hresult().value); }
		});
		slider.ValueChanged([weakRoot = make_weak(root), setting](auto const& sender, auto const&) noexcept {
			try
			{
				auto value = sender.template as<Slider>().Value();
				if (!Write(setting, static_cast<DWORD>(std::lround(value)))) return;
				if (auto current = weakRoot.get())
				{
					auto settings = TintSettings::ReadCurrent();
					ApplyBackground(FindDescendantByName(current, L"AcrylicBorder"), Surface::StartBackground, settings);
					ApplyBackground(FindDescendantByName(current, L"BackgroundElement"), Surface::StartUnderlay, settings);
				}
			}
			catch (...) { TSMLOG(L"Could not update %s", setting.name); }
		});
		panel.Children().Append(slider);
	}
}

void AddSettingsPanel(Grid const& rootGrid)
{
	if (FindDescendantByName(rootGrid, ButtonName)) return;

	// When there is no settings button, the root still needs an idempotent
	// marker so replayed diagnostics don't register more visibility callbacks.
	const auto applied = box_value(L"TranslucentSM.LayoutApplied");
	if (rootGrid.Resources().HasKey(applied)) return;
	auto layout = std::make_shared<Layout>(rootGrid);
	layout->Apply();
	if (!Read(EditButton))
	{
		rootGrid.Resources().Insert(applied, box_value(true));
		return;
	}

	auto places = FindDescendantByName(rootGrid, L"NavigationPanePlacesListView");
	auto root = FindDescendantByName(places, L"Root");
	Grid destination{ nullptr };
	if (root && VisualTreeHelper::GetChildrenCount(root) > 0)
		destination = VisualTreeHelper::GetChild(root, 0).try_as<Grid>();
	const bool modern = !!destination;
	if (!modern) destination = FindDescendantByName(rootGrid, L"RootPanel").try_as<Grid>();
	if (!destination)
	{
		rootGrid.Resources().Insert(applied, box_value(true));
		return;
	}

	StackPanel panel;
	AddSlider(panel, rootGrid, Tint, modern ? 160 : 230);
	AddSlider(panel, rootGrid, Luminosity, modern ? 160 : 230);
	if (layout->search.element.get()) AddToggle(panel, layout, HideSearch, L"Hide search box");
	if (layout->overlay.get()) AddToggle(panel, layout, HideBorder, L"Hide white border");
	if (layout->suggestions.element.get() || layout->more.element.get() || layout->header.element.get())
		AddToggle(panel, layout, HideRecommended, L"Hide recommended");

	Button button;
	button.Name(ButtonName);
	button.BorderThickness({});
	button.Background(SolidColorBrush(Colors::Transparent()));
	ToolTipService::SetToolTip(button, box_value(L"TranslucentSM settings"));
	FontIcon icon;
	icon.Glyph(L"\uE713");
	icon.FontFamily(Media::FontFamily(modern ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets"));
	icon.FontSize(16);
	Flyout flyout;
	flyout.Content(panel);
	button.Flyout(flyout);

	if (modern)
	{
		button.Content(icon);
		button.Margin({ -40, 0, 0, 0 });
		button.Padding({ 11, 11, 11, 11 });
		button.Width(38);
		destination.Children().Append(button);
	}
	else
	{
		StackPanel content;
		content.Orientation(Orientation::Horizontal);
		icon.Margin({ 11, 11, 11, 11 });
		content.Children().Append(icon);
		TextBlock label;
		label.Text(L"TranslucentSM settings");
		label.Margin({ 5, 13, 0, 0 });
		content.Children().Append(label);
		button.Content(content);
		button.HorizontalAlignment(HorizontalAlignment::Left);
		button.Height(45);
		button.Width(256);
		button.Margin({ 0, -94, 0, 0 });
		Grid::SetRow(button, 3);
		Canvas::SetZIndex(button, 10);
		destination.Children().InsertAt(0, button);
	}
}
