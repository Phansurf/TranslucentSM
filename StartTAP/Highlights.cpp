#include "Highlights.h"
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
	BindHighlight(part, host);
}
