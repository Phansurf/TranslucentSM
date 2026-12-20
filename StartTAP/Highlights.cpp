#include "Highlights.h"
#include "Helpers.h"
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.Xaml.Documents.h>

namespace
{
	namespace ux = winrt::Windows::UI::Xaml;
	auto HighlightDispatcher(FrameworkElement const& part) { return part.Dispatcher(); }
	bool EnqueueHighlight(CoreDispatcher const& dispatcher, DispatchedHandler const& callback)
	{
		dispatcher.RunAsync(CoreDispatcherPriority::Normal, callback);
		return true;
	}
}

#include "HighlightBinding.h"

void tsm::WatchHighlight(FrameworkElement const& part, Host host)
{
	// The initial diagnostic replay can report a Quick Settings tile before
	// its presenter has an owner. Resolve both split halves independently
	// after template creation. BindHighlight also handles later replacements.
	if ((host == Host::Shell || host == Host::ShellExperience) &&
		get_class_name(part) == L"ControlCenter.PaginatedToggleButton")
	{
		EnqueueHighlight(HighlightDispatcher(part), [weak = make_weak(part), host]() noexcept {
			try
			{
				auto tile = weak.get();
				if (!tile) return;
				auto face = FindDescendantByName(tile, L"ContentPresenter", L"Windows.UI.Xaml.Controls.ContentPresenter");
				if (face && face.try_as<ContentPresenter>()) BindHighlight(face, host);
				if (tsmlog::Enabled())
					TSMLOG(L"Quick tile split=%d enabled=%d presenter=%d bound=%d",
						tile.Name() == L"SplitL2Button", tile.as<Control>().IsEnabled(), !!face,
						face && face.Resources().HasKey(box_value(L"TranslucentSM.Highlight")));
			}
			catch (...) { TSMLOG(L"Quick tile binding failed hr=0x%08X", to_hresult().value); }
		});
		return;
	}
	BindHighlight(part, host);
}
