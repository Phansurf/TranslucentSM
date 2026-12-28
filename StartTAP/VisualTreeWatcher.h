#pragma once
#include "framework.h"
#include "PanelRules.h"
#include "Settings.h"

namespace tsm
{
	struct ExplorerSignals;
	bool ApplyBackground(FrameworkElement const& element, Surface surface, TintSettings settings);
	void WatchBackground(FrameworkElement const& element, Surface surface);
}

struct VisualTreeWatcher : winrt::implements<VisualTreeWatcher, IVisualTreeServiceCallback2, winrt::non_agile>
{
	explicit VisualTreeWatcher(winrt::com_ptr<IUnknown> const& site);
	void AdviseVisualTreeChange(tsm::ExplorerSignals* explorer);

	void CancelRegistration() noexcept
	{
		m_cancelled.store(true);
		if (m_stop) SetEvent(m_stop.get());
	}

private:
	winrt::handle m_stop{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
	std::atomic<bool> m_cancelled{ false };
	std::atomic<bool> m_replaying{ false };
	std::atomic<unsigned> m_activity{ 0 };
	std::atomic<unsigned> m_panelActivity{ 0 };
	HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation relation, VisualElement element, VisualMutationType mutationType) noexcept override;
	HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle element, VisualElementState elementState, LPCWSTR context) noexcept override;
	FrameworkElement FromHandle(InstanceHandle handle) const;

	winrt::com_ptr<IXamlDiagnostics> m_XamlDiagnostics;
	tsm::Host m_host;
};
