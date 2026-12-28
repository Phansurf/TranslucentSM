#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include "../StartTAP/VisualTreeWatcher.h"
#include "../StartTAP/Helpers.h"
#include "../StartTAP/Highlights.h"
#include "../StartTAP/Diagnostics.h"
#include <winrt/Windows.UI.Xaml.Markup.h>
#include <winrt/Windows.UI.Xaml.Documents.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include "../StartTAP/misc.h"
#include "../start/Options.h"
#include "../start/Monitor.h"
#include "../start/PanelWindow.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace
{
	using namespace tsm;
	constexpr auto gridType = L"Windows.UI.Xaml.Controls.Grid";
	constexpr auto borderType = L"Windows.UI.Xaml.Controls.Border";
	constexpr TintSettings settings{ 0.23, 0.67 };
	int checks = 0;

	void Check(bool ok, int line)
	{
		++checks;
		if (!ok) throw std::runtime_error("Failed check at line " + std::to_string(line));
	}
#define CHECK(expr) Check((expr), __LINE__)

	// Redirect HKCU in this process only. Never use the real TranslucentSM key.
	struct TestRegistry
	{
		std::wstring path = L"Software\\TranslucentSM.Test." + std::to_wstring(GetCurrentProcessId());
		HKEY temporary = nullptr;
		TestRegistry()
		{
			DWORD disposition = 0;
			CHECK(RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
				KEY_ALL_ACCESS, nullptr, &temporary, &disposition) == ERROR_SUCCESS);
			CHECK(disposition == REG_CREATED_NEW_KEY);
			HKEY settings = nullptr;
			CHECK(RegCreateKeyExW(temporary, SettingsKey, 0, nullptr, REG_OPTION_VOLATILE,
				KEY_ALL_ACCESS, nullptr, &settings, nullptr) == ERROR_SUCCESS);
			RegCloseKey(settings);
			CHECK(RegOverridePredefKey(HKEY_CURRENT_USER, temporary) == ERROR_SUCCESS);
		}
		~TestRegistry()
		{
			RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
			RegCloseKey(temporary);
			RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
		}
	};

	void CheckRegistry()
	{
		for (const auto& setting : Defaults) CHECK(Read(setting) == setting.initial);
		CHECK(TintSettings::ReadCurrent().tint == 0 && TintSettings::ReadCurrent().luminosity == 0);
		CHECK(Write(Tint, 18) && Write(Luminosity, 33) && UpgradeAcrylicDefaults());
		CHECK(Read(Tint) == 18 && Read(Luminosity) == 33);
		CHECK(Write(NeutralDefaults, 0) && Write(Tint, 30) && Write(Luminosity, 30) && Write(HideBorder, 0));
		CHECK(UpgradeAcrylicDefaults());
		CHECK(Read(Tint) == 0 && Read(Luminosity) == 0 && Read(HideBorder) == 1);
		CHECK(Write(Tint, 30) && Write(Luminosity, 30) && UpgradeAcrylicDefaults());
		CHECK(Read(Tint) == 30 && Read(Luminosity) == 30);
		CHECK(!Write(Tint, 101));
		DWORD tooLarge = 302;
		CHECK(RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, Tint.name, REG_DWORD,
			&tooLarge, sizeof(tooLarge)) == ERROR_SUCCESS);
		CHECK(Read(Tint) == 100);
		CHECK(RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, Luminosity.name, REG_SZ,
			L"x", sizeof(L"x")) == ERROR_SUCCESS);
		CHECK(Read(Luminosity) == Luminosity.initial);
		CHECK(Write(Tint, 0) && Write(Luminosity, 100));
		auto values = TintSettings::ReadCurrent();
		CHECK(values.tint == 0.0 && values.luminosity == 1.0);
		for (auto setting : Defaults) CHECK(Write(setting, setting.initial));
		puts("PASS settings, missing and malformed values, limits");
	}

	void PumpUI()
	{
		MSG msg{};
		for (int pass = 0; pass < 20; ++pass)
		{
			while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
			{
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
			Sleep(2);
		}
	}

	void CheckReopening()
	{
		CHECK(Write({ L"StartDarkRGB", 0, 0xffffff }, 0x2820B2));
		CHECK(Write({ L"StartLightRGB", 0, 0xffffff }, 0xFFFF00));
		CHECK(TintSettings::ReadCurrent().FallbackValue<Color>().A == 0);
		CHECK(TintSettings::ReadCurrent().rgb == DarkColor);
		for (auto surface : { Surface::StartBackground, Surface::Search, Surface::Calendar, Surface::Notifications, Surface::QuickSettings,
			Surface::Overflow, Surface::InputCandidate, Surface::Media })
		{
			CHECK(Write(Tint, 0) && Write(Luminosity, 0));
			Grid panel;
			AcrylicBrush initial;
			initial.BackgroundSource(AcrylicBackgroundSource::Backdrop);
			initial.AlwaysUseFallback(true);
			initial.TintColor(Colors::Blue());
			panel.Background(initial);
			WatchBackground(panel, surface);
			auto first = panel.Background();
			WatchBackground(panel, surface);
			CHECK(panel.Background() == first);
			CHECK(first.as<AcrylicBrush>().TintOpacity() == 0);
			CHECK(first.as<AcrylicBrush>().TintLuminosityOpacity().Value() == 0);
			CHECK(first.as<AcrylicBrush>().BackgroundSource() == AcrylicBackgroundSource::Backdrop);
			CHECK(std::abs(first.Opacity() - 1.0) < 0.0001);
			CHECK(panel.Opacity() == 1.0 && initial.Opacity() == 1.0);
			CHECK(initial.AlwaysUseFallback() && !first.as<AcrylicBrush>().AlwaysUseFallback());
			if (surface == Surface::Overflow || surface == Surface::InputCandidate)
			{
				// An in-place shell tint reset doesn't raise BackgroundChanged.
				first.as<AcrylicBrush>().TintOpacity(0.85);
				WatchBackground(panel, surface);
				auto repaired = panel.Background().as<AcrylicBrush>();
				CHECK(repaired.TintOpacity() == 0 && repaired != first);
				WatchBackground(panel, surface);
				CHECK(panel.Background() == repaired);
			}
			CHECK(Write(Tint, 22) && Write(Luminosity, 74));
			PumpUI();
			auto updated = panel.Background().as<AcrylicBrush>();
			CHECK(std::abs(updated.TintOpacity() - 0.22) < 0.0001);
			CHECK(std::abs(updated.TintLuminosityOpacity().Value() - 0.74) < 0.0001);
			CHECK(updated.TintColor() == TintSettings::ReadCurrent().ColorValue<Color>());
			CHECK(Write(Tint, 30) && Write(Luminosity, 30));
			for (int i = 0; i < 3; ++i)
			{
				panel.Visibility(Visibility::Collapsed);
				panel.Background(nullptr);
				panel.Background(initial);
				panel.Visibility(Visibility::Visible);
				PumpUI();
				CHECK(panel.Background() != initial);
				CHECK(std::abs(panel.Background().Opacity() - 1.0) < 0.0001);
			}
		}
		CHECK(TintSettings::ReadCurrent().FallbackValue<Color>().A == 130);
		puts("PASS shared brightness, live settings, brush replacement and repeated reopening");
	}

	void CheckLauncher()
	{
		const wchar_t* single[] = { L"start", L"/process", L"SearchHost.exe" };
		Options options;
		CHECK(options.Parse(3, single));
		CHECK(HostFor(options.process) == Host::Search);
		CHECK(wcscmp(options.dll, L"StartTAP.dll") == 0);
		const wchar_t* custom[] = { L"start", L"/dllname", L"Menu.dll", L"/process", L"eXPlorer.EXE" };
		CHECK(Options{}.Parse(5, custom));
		CHECK(!Options{}.Parse(4, custom));
		CHECK(!Options{}.Parse(2, custom));
		const wchar_t* path[] = { L"start", L"/dllname", L"..\\Menu.dll" };
		CHECK(!Options{}.Parse(3, path));
		const wchar_t* invalid[] = { L"start", L"/process", L"unknown.exe" };
		CHECK(!Options{}.Parse(3, invalid));
		const wchar_t* stop[] = { L"start", L"/stop" };
		const wchar_t* once[] = { L"start", L"/once" };
		Options stopOption, onceOption;
		const wchar_t* monitor[] = { L"start", L"/monitor", L"/once" };
		Options monitorOption;
		CHECK(monitorOption.Parse(2, monitor) && monitorOption.monitorOnly);
		CHECK(!monitorOption.once && !monitorOption.stop && !monitorOption.process);
		CHECK(!Options{}.Parse(3, monitor));
		CHECK(stopOption.Parse(2, stop) && stopOption.stop && !stopOption.once);
		CHECK(onceOption.Parse(2, once) && onceOption.once && !onceOption.stop);
		PanelSession state;
		CHECK(!state.ShouldApply(0, 0));
		CHECK(state.ShouldApply(100, 5));
		CHECK(!state.ShouldApply(100, 500));
		CHECK(state.ShouldApply(100, 3500));
		state.Applied(100, 3500);
		CHECK(!state.ShouldApply(100, 10000));
		PanelSession active;
		active.Applied(100, 0);
		CHECK(!active.ShouldApply(100, 29999));
		CHECK(active.ShouldApply(100, 30000));
		CHECK(state.ShouldApply(101, 10100));
		CHECK(state.ShouldApply(101, 14000));
		CHECK(state.ShouldApply(101, 18000));
		CHECK(!state.ShouldApply(101, 22000));
		CHECK(!state.ShouldApply(101, 77999));
		CHECK(state.ShouldApply(101, 78000));
		CHECK(!state.ShouldApply(101, 78001));
		state.RetryPending();
		CHECK(state.ShouldApply(101, 78002));
		CHECK(state.ShouldApply(102, 78003));
		CHECK(OpenPanelPid(Host::Explorer) == 0);
		CHECK(OpenPanelPid(Host::Start) == 0);
		CHECK(OpenPanelPid(Host::Search) == 0);
		CHECK(!PanelHasArea(Host::ShellExperience, 396, 0));
		CHECK(!PanelHasArea(Host::ShellExperience, 1, 1));
		CHECK(PanelHasArea(Host::ShellExperience, 396, 84));
		CHECK(PanelHasArea(Host::ShellExperience, 396, 152));
		CHECK(!PanelHasArea(Host::Shell, 396, 84));
		puts("PASS launcher options and host restrictions");
	}

	void CheckWatcher()
	{
		constexpr HRESULT missing = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
		DWORD elapsed = 0;
		unsigned calls = 0;
		auto delay = [&](DWORD millis) { elapsed += millis; return true; };
		CHECK(ConnectTaskbar([&](unsigned n) {
			++calls;
			return elapsed >= 4000 && n == 1 ? S_OK : missing;
		}, delay) == S_OK);
		CHECK(elapsed == 4000 && calls > 4);
		elapsed = 0;
		CHECK(ConnectTaskbar([](unsigned n) { return n == 3 ? S_OK : missing; }, delay) == S_OK);
		CHECK(elapsed == 750);
		calls = 0;
		CHECK(ConnectTaskbar([&](unsigned) { ++calls; return E_ACCESSDENIED; }, delay) == E_ACCESSDENIED);
		CHECK(calls == 1);
		CHECK(ConnectTaskbar([](unsigned) { return E_PENDING; }, [](DWORD) { return false; }) == E_ABORT);
		elapsed = 0;
		CHECK(ConnectTaskbar([](unsigned) { return missing; }, delay) == missing && elapsed == 6000);
		PanelSession taskbar;
		CHECK(taskbar.ShouldApply(123, 0, true) && taskbar.ShouldApply(123, 3000, true));
		CHECK(taskbar.ShouldApply(123, 6000, true));
		CHECK(!taskbar.ShouldApply(123, 15999, true) && taskbar.ShouldApply(123, 16000, true));

		const DWORD pid = GetCurrentProcessId();
		using Status = ExplorerSignals::Status;
		CHECK(ExplorerSignals::Check(pid) == Status::Legacy);
		CHECK(!ExplorerSignals::RequestRefresh(pid));
		{
			ExplorerSignals signals(pid);
			CHECK(ExplorerSignals::Check(pid) == Status::Pending);
			signals.Complete(E_UNEXPECTED);
			CHECK(ExplorerSignals::Check(pid) == Status::Failed);
			CHECK(WaitForSingleObject(signals.failed, 0) == WAIT_OBJECT_0);
			CHECK(!ExplorerSignals::RequestRefresh(pid));
			ExplorerSignals resident(pid, true);
			CHECK(ExplorerSignals::RequestRefresh(pid) && ExplorerSignals::RequestRefresh(pid));
			CHECK(WaitForSingleObject(resident.refresh, 0) == WAIT_OBJECT_0);
			CHECK(WaitForSingleObject(resident.refresh, 0) == WAIT_TIMEOUT);
			resident.Begin();
			CHECK(ExplorerSignals::Check(pid) == Status::Pending);
			signals.Complete(S_OK);
			CHECK(ExplorerSignals::Check(pid) == Status::Ready);
			CHECK(WaitForSingleObject(signals.failed, 0) == WAIT_TIMEOUT);
			resident.Begin();
			CHECK(ExplorerSignals::Check(pid) == Status::Pending);
		}
		CHECK(!ExplorerSignals::RequestRefresh(pid));
		CHECK(ExplorerSignals::Check(pid) == Status::Legacy);

		unsigned attempts = 0, changes = 0, revocations = 0;
		auto activity = [&] { return changes; };
		auto revoke = [&] { ++revocations; return S_OK; };
		auto wait = [](DWORD) { return true; };
		auto partial = [&] {
			++changes;
			return ++attempts == 1 ? E_UNEXPECTED : S_OK;
		};
		CHECK(RegisterWatcher(partial, revoke, activity, wait) == S_OK);
		CHECK(attempts == 2 && revocations == 1);
		attempts = revocations = changes = 0;
		CHECK(RegisterWatcher(partial, revoke, activity, [&](DWORD) { ++changes; return true; }) == S_OK);
		CHECK(attempts == 1 && revocations == 0);
		attempts = changes = 0;
		auto slow = [&] { return ++attempts == 4 ? S_OK : E_PENDING; };
		CHECK(RegisterWatcher(slow, revoke, activity, wait) == S_OK && attempts == 4);
		CHECK(RegisterWatcher(slow, revoke, activity, [](DWORD) { return false; }) == E_ABORT);
		attempts = 0;
		CHECK(RegisterWatcher([&] { ++attempts; return E_ACCESSDENIED; }, revoke, activity, wait) == E_ACCESSDENIED);
		CHECK(attempts == 1);
		attempts = 0;
		DWORD lastDelay = 0;
		CHECK(RegisterWatcher([&] { ++attempts; return E_PENDING; }, revoke, activity,
			[&](DWORD delay) { lastDelay = delay; return attempts < 9; }) == E_ABORT);
		CHECK(attempts == 9 && lastDelay == 60000);
		attempts = changes = 0;
		CHECK(RegisterWatcher(partial, [] { return E_FAIL; }, activity, wait) == E_UNEXPECTED);
		CHECK(attempts == 1);
		puts("PASS Explorer readiness, delayed registration, partial replay and cancellation");
	}

	void CheckExplorerReplay()
	{
		CHECK(TaskbarStartupDelay(0, 0) == 4000);
		CHECK(TaskbarStartupDelay(10000, 10510000) == 2950);
		CHECK(TaskbarStartupDelay(0, 40000000) == 0);
		CHECK(TaskbarStartupDelay(10000, 0) == 0);
		using Wake = ExplorerWake;
		ExplorerActivity events{};
		unsigned attempts = 0, revokes = 0;
		HRESULT latest = E_PENDING;
		auto activity = [&] { return events; };
		auto report = [&](HRESULT hr) { latest = hr; };
		auto revoke = [&] { ++revokes; return S_OK; };
		// A partial startup replay, unrelated activity, an apparently
		// successful but empty replay, a real tray and a manual relaunch.
		WatchExplorer([&] {
			CHECK(attempts == revokes);
			++attempts;
			++events.callbacks;
			if (attempts >= 3) ++events.panels;
			return attempts == 1 ? E_UNEXPECTED : S_OK;
		}, revoke, activity, [&](DWORD delay) {
			if (attempts == 1)
			{
				CHECK(latest == E_UNEXPECTED && delay == 500);
				++events.callbacks;
				return Wake::Timeout;
			}
			CHECK(latest == S_OK);
			if (attempts == 2)
			{
				CHECK(delay == 5000);
				return Wake::Timeout;
			}
			CHECK(delay == INFINITE);
			return attempts == 3 ? Wake::Refresh : Wake::Stop;
		}, report);
		CHECK(attempts == 4 && revokes == 3);

		// Late activity from the actual switcher proves a partial
		// subscription is live. Leave that callback alone until asked.
		events = {};
		attempts = revokes = 0;
		WatchExplorer([&] { ++attempts; return E_UNEXPECTED; }, revoke, activity, [&](DWORD delay) {
			if (delay == INFINITE) return Wake::Stop;
			CHECK(attempts == 1);
			++events.callbacks;
			++events.panels;
			return Wake::Timeout;
		}, report);
		CHECK(latest == S_OK && attempts == 1 && revokes == 0);

		// A failure outside the original transient list must be recoverable.
		// Stop automatic empty replays for shells that create both panels lazily.
		events = {};
		attempts = revokes = 0;
		WatchExplorer([&] { return ++attempts == 1 ? E_FAIL : S_OK; }, revoke, activity, [&](DWORD delay) {
			CHECK(attempts <= 4);
			if (attempts == 1) return Wake::Refresh;
			return delay == INFINITE ? Wake::Stop : Wake::Timeout;
		}, report);
		CHECK(attempts == 4 && revokes == 2 && latest == S_OK);

		// Don't keep trying a permission failure in the background.
		attempts = 0;
		WatchExplorer([&] { return ++attempts == 1 ? E_ACCESSDENIED : S_OK; }, revoke, activity,
			[&](DWORD delay) {
				if (attempts == 2) return Wake::Stop;
				CHECK(delay == INFINITE);
				return Wake::Refresh;
			}, report);
		CHECK(attempts == 2 && latest == S_OK);

		// A failed revoke must never create a second subscription.
		attempts = revokes = 0;
		WatchExplorer([&] { ++attempts; return S_OK; }, [&] { ++revokes; return E_FAIL; },
			activity, [&](DWORD) { return revokes ? Wake::Stop : Wake::Refresh; }, report);
		CHECK(attempts == 1 && revokes == 1 && latest == E_FAIL);
		puts("PASS Explorer startup, relevant activity, bounded empty replay and relaunch repair");
	}

	void CheckRecovery()
	{
		CHECK(IsStyleModule(L"StartTAP.dll", L"C:\\new\\StartTAP.dll"));
		CHECK(IsStyleModule(L"STARTTAP.DLL", L"C:\\new\\Menu.dll"));
		CHECK(IsStyleModule(L"Menu.dll", L"C:\\new\\Menu.dll"));
		CHECK(!IsStyleModule(L"OtherStartTAP.dll", L"C:\\new\\StartTAP.dll"));
		CHECK(CheckStylePresence(0, L"StartTAP.dll") == StylePresence::Unknown);
		CHECK(CheckStylePresence(GetCurrentProcessId(), L"StartTAP.dll") == StylePresence::Missing);
		CHECK(CheckStylePresence(GetCurrentProcessId(), L"XamlTests.exe") == StylePresence::Loaded);

		// Use isolated event names. No test signals the user's panel monitor.
		const auto suffix = std::to_wstring(GetCurrentProcessId());
		const auto stop = L"Local\\TranslucentSM.Tests.Stop." + suffix;
		const auto refresh = L"Local\\TranslucentSM.Tests.Refresh." + suffix;
		using Result = MonitorSignals::Result;
		auto legacy = CreateEventW(nullptr, TRUE, FALSE, stop.c_str());
		CHECK(legacy != nullptr);
		DWORD stopped = WAIT_FAILED;
		std::thread older([&] {
			stopped = WaitForSingleObject(legacy, 4000);
			CloseHandle(legacy);
		});
		MonitorSignals owner;
		auto result = owner.Start(stop.c_str(), refresh.c_str());
		older.join();
		CHECK(result == Result::Started && stopped == WAIT_OBJECT_0);
		CHECK(WaitForSingleObject(owner.stop, 0) == WAIT_TIMEOUT);
		MonitorSignals duplicate;
		CHECK(duplicate.Start(stop.c_str(), refresh.c_str()) == Result::Requested);
		CHECK(WaitForSingleObject(owner.refresh, 0) == WAIT_OBJECT_0);
		CHECK(WaitForSingleObject(owner.refresh, 0) == WAIT_TIMEOUT);
		CHECK(WaitForSingleObject(owner.stop, 0) == WAIT_TIMEOUT);

		// Exercise real process lifetime transitions with a copy of this test
		// binary. Only the counting lambdas stand in for shell initialization.
		const auto finish = L"Local\\TranslucentSM.Tests.Finish." + suffix;
		HANDLE signal = CreateEventW(nullptr, TRUE, FALSE, finish.c_str());
		CHECK(signal != nullptr);
		wchar_t path[MAX_PATH]{};
		CHECK(GetModuleFileNameW(nullptr, path, ARRAYSIZE(path)) != 0);
		std::wstring command = L"\"" + std::wstring(path) + L"\" --lifetime " + finish;
		STARTUPINFOW si{};
		si.cb = sizeof(si);
		PROCESS_INFORMATION child{};
		CHECK(CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
			nullptr, nullptr, &si, &child));
		CloseHandle(child.hThread);
		DWORD current = 0;
		unsigned attempts = 0, lookups = 0;
		auto find = [&] { ++lookups; return current; };
		auto apply = [&](DWORD pid) { ++attempts; return pid == current && attempts > 1; };
		DesktopSession session;
		session.Refresh(0, false, find, apply);
		CHECK(attempts == 0 && lookups == 1);
		current = child.dwProcessId;
		session.Refresh(100, false, find, apply);
		CHECK(attempts == 0 && lookups == 1);
		session.Refresh(2000, false, find, apply);
		CHECK(attempts == 1);
		session.Refresh(2100, false, find, apply);
		CHECK(attempts == 1);
		session.Refresh(2200, true, find, apply);
		CHECK(attempts == 2);
		const auto registered = lookups;
		session.Refresh(2300, true, find, apply);
		session.Refresh(5000, false, find, apply);
		CHECK(attempts == 3 && lookups == registered + 1);
		// The new taskbar can take ownership before the old process exits.
		DesktopSession taskbar;
		DWORD ownerPid = current, appliedPid = 0;
		unsigned registrations = 0;
		auto ownerOfTray = [&] { return ownerPid; };
		auto attach = [&](DWORD pid) { ++registrations; appliedPid = pid; return true; };
		taskbar.Refresh(0, false, ownerOfTray, attach, true);
		CHECK(appliedPid == child.dwProcessId && registrations == 1);
		ownerPid = GetCurrentProcessId();
		taskbar.Refresh(650, false, ownerOfTray, attach, true);
		CHECK(appliedPid == ownerPid && registrations == 2);
		taskbar.Refresh(1300, false, ownerOfTray, attach, true);
		CHECK(registrations == 2);
		// Exercise the actual cross-process wakeup, first while failed
		// and then while ready. No events belong to the real Explorer.
		{
			ExplorerSignals client(child.dwProcessId);
			CHECK(WaitForSingleObject(client.failed, 5000) == WAIT_OBJECT_0);
			CHECK(ExplorerSignals::RequestRefresh(child.dwProcessId));
			CHECK(WaitForSingleObject(client.ready, 5000) == WAIT_OBJECT_0);
			CHECK(ExplorerSignals::RequestRefresh(child.dwProcessId));
			CHECK(WaitForSingleObject(client.failed, 5000) == WAIT_OBJECT_0);
		}
		CHECK(SetEvent(signal));
		CHECK(WaitForSingleObject(child.hProcess, 10000) == WAIT_OBJECT_0);
		DWORD code = 1;
		CHECK(GetExitCodeProcess(child.hProcess, &code) && !code);
		CHECK(!ExplorerSignals::RequestRefresh(child.dwProcessId));
		CloseHandle(child.hProcess);
		CloseHandle(signal);
		current = GetCurrentProcessId();
		session.Refresh(5600, false, find, apply);
		session.Refresh(6300, false, find, apply);
		CHECK(attempts == 4 && lookups == registered + 2);
		session.Refresh(35599, false, find, apply);
		CHECK(attempts == 4);
		session.Refresh(35600, false, find, apply);
		CHECK(attempts == 5);
		puts("PASS legacy upgrade, duplicate launch, startup retry and host replacement");
	}

	void CheckAcrylic(Brush const& brush, AcrylicBackgroundSource expected = AcrylicBackgroundSource::HostBackdrop)
	{
		auto acrylic = brush.try_as<AcrylicBrush>();
		CHECK(!!acrylic);
		CHECK(acrylic.BackgroundSource() == expected);
		CHECK(!acrylic.AlwaysUseFallback() && acrylic.Opacity() == 1.0);
		CHECK(acrylic.TintColor() == settings.ColorValue<Color>());
		auto fallback = settings.FallbackValue<Color>();
		if (ViewManagement::AccessibilitySettings().HighContrast() || !ViewManagement::UISettings().AdvancedEffectsEnabled()) fallback.A = 255;
		CHECK(acrylic.FallbackColor() == fallback);
		CHECK(std::abs(acrylic.TintOpacity() - settings.tint) < 0.0001);
		CHECK(std::abs(acrylic.TintLuminosityOpacity().Value() - settings.luminosity) < 0.0001);
	}

	void CheckActions()
	{
		auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
			0, 0, 420, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		CHECK(window != nullptr);
		Hosting::DesktopWindowXamlSource source;
		CHECK(SUCCEEDED(source.as<IDesktopWindowXamlSourceNative>()->AttachToWindow(window)));
		Grid root, banner, subtext, board;
		root.Name(L"NotificationCenterGrid");
		banner.Name(L"NotificationCenterTopBanner");
		subtext.Name(L"DoNotDisturbSubtext");
		board.Name(L"WidgetBoardContent");
		root.Children().Append(banner);
		root.Children().Append(subtext);
		root.Children().Append(board);
		auto bell = Markup::XamlReader::Load(LR"(
			<ToggleButton xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" x:Name="DoNotDisturbButton" Background="#0FFFFFFF">
				<ToggleButton.Template>
					<ControlTemplate TargetType="ToggleButton">
						<Grid>
							<ContentPresenter x:Name="ContentPresenter" Background="{TemplateBinding Background}"/>
						</Grid>
					</ControlTemplate>
				</ToggleButton.Template>
			</ToggleButton>)").as<ToggleButton>();
		banner.Children().Append(bell);
		SolidColorBrush accent(ViewManagement::UISettings().GetColorValue(ViewManagement::UIColorType::AccentLight2));
		Button settingsButton, normal;
		settingsButton.Foreground(accent);
		normal.Foreground(accent);
		subtext.Children().Append(settingsButton);
		banner.Children().Append(normal);

		ContentControl card;
		StackPanel content;
		TextBlock action, value;
		action.Foreground(accent);
		Documents::Run label, detail;
		label.Text(L"Action");
		label.Foreground(accent);
		action.Inlines().Append(label);
		value.Text(L"Value");
		SolidColorBrush other(Color{255, 12, 93, 116});
		value.Foreground(other);
		detail.Text(L"Caption");
		detail.Foreground(other);
		action.Inlines().Append(detail);
		content.Children().Append(action);
		content.Children().Append(value);
		// This label and its Run keep a stale, non-accent color after a theme change.
		auto cardButton = Markup::XamlReader::Load(LR"(
			<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">
				<Button.Template>
					<ControlTemplate TargetType="Button">
						<Grid><ContentPresenter Content="{TemplateBinding Content}"/></Grid>
					</ControlTemplate>
				</Button.Template>
			</Button>)").as<Button>();
		TextBlock stale;
		stale.Foreground(other);
		Documents::Run staleRun;
		staleRun.Text(L"Widget action");
		staleRun.Foreground(other);
		stale.Inlines().Append(staleRun);
		cardButton.Content(stale);
		content.Children().Append(cardButton);
		RichTextBlock rich;
		Documents::Paragraph paragraph;
		Documents::Hyperlink link;
		Documents::Run run;
		run.Text(L"Example");
		link.Inlines().Append(run);
		link.Foreground(accent);
		paragraph.Inlines().Append(link);
		rich.Blocks().Append(paragraph);
		content.Children().Append(rich);
		card.Content(content);
		board.Children().Append(card);
		source.Content(root);
		PumpUI();
		auto face = FindDescendantByName(bell, L"ContentPresenter").as<ContentPresenter>();
		auto inactive = face.Background();
		CHECK(Match(Host::ShellExperience, get_class_name(settingsButton), L"") == Surface::Highlight);
		CHECK(Match(Host::Widgets, L"Microsoft.UI.Xaml.Controls.RichTextBlock", L"") == Surface::Highlight);
		CHECK(Match(Host::Explorer, get_class_name(action), L"") == Surface::None);
		WatchHighlight(face, Host::ShellExperience);
		WatchHighlight(settingsButton, Host::ShellExperience);
		WatchHighlight(normal, Host::ShellExperience);
		WatchHighlight(action, Host::Widgets);
		WatchHighlight(value, Host::Widgets);
		WatchHighlight(stale, Host::Widgets);
		WatchHighlight(rich, Host::Widgets);
		auto color = [](Brush const& brush) { return brush.as<SolidColorBrush>().Color(); };
		if (!ViewManagement::AccessibilitySettings().HighContrast())
		{
			for (auto theme : { ElementTheme::Dark, ElementTheme::Light })
			{
				root.RequestedTheme(theme);
				bell.IsChecked(true);
				PumpUI();
				auto ink = theme == ElementTheme::Dark ? Colors::White() : Colors::Black();
				CHECK(color(face.Background()).A == 0x44 && color(face.Foreground()) == ink);
				ink.A = 0xE8;
				CHECK(color(settingsButton.Foreground()) == ink);
				CHECK(color(action.Foreground()) == ink);
				CHECK(color(label.Foreground()) == ink && detail.Foreground() == other);
				CHECK(color(link.Foreground()) == ink);
				CHECK(color(stale.Foreground()) == ink && color(staleRun.Foreground()) == ink);
				stale.Inlines().Clear();
				staleRun = Documents::Run();
				staleRun.Text(L"Recycled label");
				staleRun.Foreground(other);
				stale.Inlines().Append(staleRun);
				const auto deadline = GetTickCount64() + 2200;
				while (color(staleRun.Foreground()) != ink && GetTickCount64() < deadline) PumpUI();
				CHECK(color(staleRun.Foreground()) == ink);
				CHECK(value.Foreground() == other && normal.Foreground() == accent);
				bell.IsChecked(false);
				PumpUI();
				CHECK(face.Background() == inactive);
			}
		}
		source.Content(nullptr);
		PumpUI();
		source.Close();
		DestroyWindow(window);
		puts("PASS Win+N bell, settings link, card actions and non-accent text");
	}

	void CheckPanelHighlights()
	{
		auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
			0, 0, 420, 480, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		CHECK(window != nullptr);
		Hosting::DesktopWindowXamlSource source;
		CHECK(SUCCEEDED(source.as<IDesktopWindowXamlSourceNative>()->AttachToWindow(window)));
		Grid root;
		root.Name(L"CalendarCenterGrid");
		root.RequestedTheme(ElementTheme::Dark);
		CalendarView calendar;
		SolidColorBrush accent(Color{ 255, 255, 237, 11 });
		calendar.TodayBackground(accent);
		calendar.TodayForeground(SolidColorBrush(Colors::Black()));
		root.Children().Append(calendar);
		auto day = Markup::XamlReader::Load(LR"(
			<CalendarViewDayItem xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">
				<CalendarViewDayItem.Template>
					<ControlTemplate TargetType="CalendarViewDayItem">
						<Grid>
							<TextBlock x:Name="LunarTextBlock" Text="Ordinary day"/>
							<TextBlock x:Name="DayNumber" Text="6"/>
						</Grid>
					</ControlTemplate>
				</CalendarViewDayItem.Template>
			</CalendarViewDayItem>)").as<CalendarViewDayItem>();
		root.Children().Append(day);
		TextBlock header;
		header.Name(L"LunarTextBlock");
		header.Foreground(accent);
		root.Children().Append(header);
		HyperlinkButton link;
		link.Foreground(accent);
		link.Content(box_value(L"Notification settings"));
		root.Children().Append(link);
		auto row = Markup::XamlReader::Load(LR"(
			<ListViewItem xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">
				<ListViewItem.Template>
					<ControlTemplate TargetType="ListViewItem">
						<ListViewItemPresenter x:Name="Root" SelectionIndicatorVisualEnabled="True"/>
					</ControlTemplate>
				</ListViewItem.Template>
			</ListViewItem>)").as<ListViewItem>();
		root.Children().Append(row);
		source.Content(root);
		PumpUI();
		auto lunar = FindDescendantByName(day, L"LunarTextBlock").as<TextBlock>();
		const auto originalWeight = lunar.FontWeight();
		auto number = FindDescendantByName(day, L"DayNumber").as<TextBlock>();
		SolidColorBrush numberBrush(Color{ 255, 155, 155, 155 });
		number.Foreground(numberBrush);
		SolidColorBrush dimmed(Color{ 0x66, 255, 255, 255 });
		lunar.Foreground(dimmed);
		const auto textType = get_class_name(lunar);
		CHECK(Match(Host::ShellExperience, textType, lunar.Name()) == Surface::Highlight);
		CHECK(Match(Host::Shell, textType, lunar.Name()) == Surface::Highlight);
		CHECK(Match(Host::Explorer, textType, lunar.Name()) == Surface::None);
		CHECK(Match(Host::ShellExperience, textType, L"CurrentLunarDateTextBlock") == Surface::None);
		CHECK(Match(Host::ShellExperience, textType, number.Name()) == Surface::None);
		WatchHighlight(header, Host::ShellExperience);
		WatchHighlight(lunar, Host::ShellExperience);
		WatchHighlight(lunar, Host::ShellExperience);
		auto item = FindDescendantByName(row, L"Root").as<ListViewItemPresenter>();
		item.SelectionIndicatorBrush(accent);
		const auto original = item.SelectedBackground();
		const auto indicator = get_class_name(item);
		for (auto host : { Host::Start, Host::Search, Host::Explorer, Host::Shell, Host::ShellExperience })
			CHECK(Match(host, indicator, item.Name()) == Surface::Highlight);
		CHECK(Match(Host::Widgets, L"Microsoft.UI.Xaml.Controls.Primitives.ListViewItemPresenter",
			L"Root") == Surface::Highlight);
		CHECK(Match(Host::Unknown, indicator, L"Root") == Surface::None);
		CHECK(Match(Host::ShellExperience, get_class_name(calendar), calendar.Name()) == Surface::Highlight);
		WatchHighlight(item, Host::Explorer);
		CHECK(!item.Resources().HasKey(box_value(L"TranslucentSM.Highlight")));
		WatchHighlight(item, Host::ShellExperience);
		WatchHighlight(calendar, Host::ShellExperience);
		CHECK(Match(Host::ShellExperience, get_class_name(link), link.Name()) == Surface::Highlight);
		WatchHighlight(link, Host::ShellExperience);
		PumpUI();
		CHECK(item.SelectedBackground() == original);
		CHECK(lunar.Foreground() == dimmed && !lunar.Resources().HasKey(box_value(L"TranslucentSM.Highlight")));
		CHECK(lunar.Resources().HasKey(box_value(L"TranslucentSM.CalendarLabel")));
		lunar.Text(L"Holiday");
		lunar.Foreground(accent);
		PumpUI();
		CHECK(!lunar.Resources().HasKey(box_value(L"TranslucentSM.CalendarLabel")));
		CHECK(lunar.Resources().HasKey(box_value(L"TranslucentSM.Highlight")));
		auto color = [](Brush const& brush) { return brush.as<SolidColorBrush>().Color(); };
		if (!ViewManagement::AccessibilitySettings().HighContrast())
		{
			for (auto theme : { ElementTheme::Dark, ElementTheme::Light })
			{
				root.RequestedTheme(theme);
				row.IsSelected(true);
				PumpUI();
				auto ink = theme == ElementTheme::Dark ? Colors::White() : Colors::Black();
				auto holidayInk = ink;
				holidayInk.A = 235;
				CHECK(color(lunar.Foreground()) == holidayInk);
				CHECK(lunar.FontWeight().Weight == 700);
				CHECK(header.Foreground() == accent && number.Foreground() == numberBrush);
				CHECK(color(calendar.TodayForeground()) == ink);
				CHECK(color(link.Foreground()).R == ink.R && color(link.Foreground()).A >= 224);
				CHECK(unbox_value<hstring>(link.Content()) == L"Notification settings");
				auto fill = color(calendar.TodayBackground());
				CHECK(fill.A == 0x44 && fill.R == ink.R && fill.G == ink.G && fill.B == ink.B);
				CHECK(color(calendar.TodayHoverBackground()).A > fill.A);
				CHECK(color(calendar.TodayPressedBackground()).A < fill.A);
				CHECK(color(item.SelectedBackground()) == fill);
				CHECK(color(item.SelectedForeground()) == ink);
				const auto bar = color(item.SelectionIndicatorBrush());
				CHECK(bar.A > fill.A && bar.A < 255 && bar.R == ink.R && bar.G == ink.G && bar.B == ink.B);
				row.IsSelected(false);
				calendar.IsEnabled(false);
				PumpUI();
				CHECK(item.SelectedBackground() == original && item.SelectionIndicatorBrush() == accent);
				CHECK(calendar.TodayBackground() == accent);
				calendar.IsEnabled(true);
			}
			// Windows can change a date's role without replacing its TextBlock.
			lunar.Text(L"Ordinary day");
			lunar.Foreground(dimmed);
			PumpUI();
			CHECK(lunar.Foreground() == dimmed && lunar.FontWeight() == originalWeight);
			SolidColorBrush alternate(Color{ 0xCC, 42, 82, 255 });
			alternate.Opacity(0.5);
			lunar.Text(L"Another holiday");
			lunar.Foreground(alternate);
			PumpUI();
			CHECK((color(lunar.Foreground()) == Color{ 94, 0, 0, 0 }));
			CHECK(lunar.FontWeight().Weight == 700);
			day.IsEnabled(false);
			PumpUI();
			CHECK(lunar.Foreground() == alternate && lunar.FontWeight() == originalWeight);
			day.IsEnabled(true);
			PumpUI();
			CHECK((color(lunar.Foreground()) == Color{ 94, 0, 0, 0 }));
			CHECK(lunar.FontWeight().Weight == 700);
		}
		else CHECK(lunar.Foreground() == accent && lunar.FontWeight() == originalWeight);
		CHECK(accent.Color().B == 11);
		source.Content(nullptr);
		PumpUI();
		source.Close();
		DestroyWindow(window);
		puts("PASS calendar day, holiday labels, date reuse, selected row, selection indicator and Explorer scope");
	}

	void CheckHighlights()
	{
		auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
			0, 0, 420, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		CHECK(window != nullptr);
		Hosting::DesktopWindowXamlSource source;
		CHECK(SUCCEEDED(source.as<IDesktopWindowXamlSourceNative>()->AttachToWindow(window)));
		Grid root;
		root.RequestedTheme(ElementTheme::Dark);
		auto button = Markup::XamlReader::Load(LR"(
			<ToggleButton xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" x:Name="SplitL2Button"
				Background="#0FFFFFFF" Foreground="White">
				<ToggleButton.Template>
					<ControlTemplate TargetType="ToggleButton">
						<ContentPresenter x:Name="ContentPresenter" Background="{TemplateBinding Background}"
							Foreground="{TemplateBinding Foreground}">
							<VisualStateManager.VisualStateGroups>
								<VisualStateGroup x:Name="CheckStates">
									<VisualState x:Name="Unchecked"/>
									<VisualState x:Name="Checked">
										<VisualState.Setters>
											<Setter Target="ContentPresenter.Background" Value="#FFFFED0B"/>
											<Setter Target="ContentPresenter.Foreground" Value="Black"/>
										</VisualState.Setters>
									</VisualState>
								</VisualStateGroup>
							</VisualStateManager.VisualStateGroups>
						</ContentPresenter>
					</ControlTemplate>
				</ToggleButton.Template>
			</ToggleButton>)").as<ToggleButton>();
		root.Children().Append(button);
		constexpr auto sliderTemplate = LR"(
			<Slider xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml" Value="40" Foreground="#FFFFED0B">
				<Slider.Template>
					<ControlTemplate TargetType="Slider">
						<Grid>
							<Rectangle x:Name="HorizontalTrackRect" Fill="#8BFFFFFF"/>
							<Rectangle x:Name="HorizontalDecreaseRect" Fill="{TemplateBinding Foreground}"/>
							<Ellipse x:Name="SliderInnerThumb" Fill="{TemplateBinding Foreground}"/>
						</Grid>
					</ControlTemplate>
				</Slider.Template>
			</Slider>)";
		auto slider = Markup::XamlReader::Load(sliderTemplate).as<Slider>();
		root.Children().Append(slider);
		auto action = Markup::XamlReader::Load(LR"(
			<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
				xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml">
				<Button.Template>
					<ControlTemplate TargetType="Button">
						<ContentPresenter x:Name="ContentPresenter" Background="{TemplateBinding Background}"/>
					</ControlTemplate>
				</Button.Template>
			</Button>)").as<Button>();
		SolidColorBrush primary(ViewManagement::UISettings().GetColorValue(ViewManagement::UIColorType::Accent));
		action.Background(primary);
		root.Children().Append(action);
		ProgressBar progress;
		progress.Foreground(primary);
		root.Children().Append(progress);
		source.Content(root);
		PumpUI();
		auto presenter = FindDescendantByName(button, L"ContentPresenter").as<ContentPresenter>();
		auto track = FindDescendantByName(slider, L"HorizontalDecreaseRect").as<Shapes::Shape>();
		auto thumb = FindDescendantByName(slider, L"SliderInnerThumb").as<Shapes::Shape>();
		auto unused = FindDescendantByName(slider, L"HorizontalTrackRect").as<Shapes::Shape>();
		auto native = presenter.Background();
		auto accent = slider.Foreground();
		auto remaining = unused.Fill();
		auto color = [](Brush const& brush) { return brush.as<SolidColorBrush>().Color(); };
		CHECK(Match(Host::Shell, get_class_name(unused), unused.Name()) == Surface::None);
		for (auto part : { presenter.as<FrameworkElement>(), track.as<FrameworkElement>(), thumb.as<FrameworkElement>() })
		{
			CHECK(Match(Host::Shell, get_class_name(part), part.Name()) == Surface::Highlight);
			CHECK(Match(Host::ShellExperience, get_class_name(part), part.Name()) == Surface::Highlight);
			CHECK(Match(Host::Start, get_class_name(part), part.Name()) == Surface::Highlight);
			WatchHighlight(part);
		}
		button.IsChecked(true);
		PumpUI();
		CHECK(color(presenter.Background()) == color(accent));
		CHECK(track.Fill() == accent && thumb.Fill() == accent);
		root.Name(L"ControlCenterRegion");
		for (auto host : { Host::Shell, Host::ShellExperience })
			CHECK(Match(host, L"ControlCenter.PaginatedToggleButton", L"SplitL2Button") == Surface::Highlight);
		CHECK(Match(Host::Explorer, L"ControlCenter.PaginatedToggleButton", L"ToggleButton") == Surface::None);
		auto primaryFace = FindDescendantByName(action, L"ContentPresenter").as<ContentPresenter>();
		WatchHighlight(primaryFace, Host::Search);
		WatchHighlight(progress, Host::Start);
		for (int pass = 0; pass < 2; ++pass)
		{
			WatchHighlight(presenter);
			WatchHighlight(track);
			WatchHighlight(thumb);
		}
		PumpUI();
		if (!ViewManagement::AccessibilitySettings().HighContrast())
		{
			for (auto theme : { ElementTheme::Dark, ElementTheme::Light, ElementTheme::Dark })
			{
				root.RequestedTheme(theme);
				PumpUI();
				const auto ink = theme == ElementTheme::Dark ? Colors::White() : Colors::Black();
				auto fill = color(presenter.Background());
				CHECK(fill.A > color(native).A && fill.A < 128);
				CHECK(fill.R == ink.R && fill.G == ink.G && fill.B == ink.B);
				CHECK(color(presenter.Foreground()) == ink && presenter.Opacity() == 1);
				CHECK(color(primaryFace.Background()) == fill);
				CHECK(color(progress.Foreground()).A == 0xCA && color(progress.Foreground()).R == ink.R);
				CHECK(action.Background() == primary);
				CHECK(color(track.Fill()).A > color(remaining).A && color(track.Fill()).A < 255);
				CHECK(color(thumb.Fill()).A > color(track.Fill()).A && color(thumb.Fill()).A < 255);
				CHECK(color(track.Fill()).R == ink.R && color(thumb.Fill()).B == ink.B);
				CHECK(slider.Foreground() == accent && unused.Fill() == remaining && slider.Value() == 40);
				button.IsChecked(false);
				slider.IsEnabled(false);
				PumpUI();
				CHECK(presenter.Background() == native && color(presenter.Foreground()) == Colors::White());
				CHECK(track.Fill() == accent && thumb.Fill() == accent);
				button.IsChecked(true);
				slider.IsEnabled(true);
				PumpUI();
			}

			// A paginated tile can drive the arrow's checked appearance via
			// visual states without changing its independent IsChecked value.
			button.IsChecked(false);
			PumpUI();
			CHECK(VisualStateManager::GoToState(button, L"Checked", false));
			PumpUI();
			CHECK(!button.IsChecked().Value());
			CHECK(color(presenter.Background()).A == 0x44);
			CHECK(color(presenter.Foreground()) == Colors::White());
			CHECK(VisualStateManager::GoToState(button, L"Unchecked", false));
			PumpUI();
			CHECK(presenter.Background() == native);
			button.IsChecked(true);
			PumpUI();

			// Simulate the switch between the main grid and the audio page
			// with a queued update, then reuse the same control outside Win+A.
			Grid audio;
			audio.Name(L"L2Frame");
			for (int pass = 0; pass < 3; ++pass)
			{
				slider.IsEnabled(false);
				root.Children().RemoveAt(1);
				PumpUI();
				CHECK(!slider.IsLoaded());
				slider.IsEnabled(true);
				audio.Children().Append(slider);
				root.Children().Append(audio);
				PumpUI();
				CHECK(slider.IsLoaded() && color(track.Fill()).A == 0xCA);
				slider.Value(45 + pass);
				CHECK(slider.Value() == 45 + pass);
				audio.Children().Clear();
				root.Children().RemoveAtEnd();
				PumpUI();
				root.Children().InsertAt(1, slider);
				PumpUI();
				CHECK(color(track.Fill()).A == 0xCA && color(thumb.Fill()).A == 0xE0);
			}

			// An unloaded template must not be kept alive by its overlay.
			weak_ref<FrameworkElement> discarded;
			{
				auto temporary = Markup::XamlReader::Load(sliderTemplate).as<Slider>();
				root.Children().Append(temporary);
				PumpUI();
				auto rect = FindDescendantByName(temporary, L"HorizontalDecreaseRect");
				discarded = make_weak(rect);
				WatchHighlight(rect);
				PumpUI();
				CHECK(color(rect.as<Shapes::Shape>().Fill()).A == 0xCA);
				root.Children().RemoveAtEnd();
			}
			PumpUI();
			CHECK(!discarded.get());

			root.Children().RemoveAt(0);
			PumpUI();
			Grid other;
			source.Content(other);
			other.Children().Append(button);
			PumpUI();
			CHECK(color(presenter.Background()) == color(accent));
		}
		else CHECK(color(presenter.Background()) == color(accent) && track.Fill() == accent);
		source.Content(nullptr);
		PumpUI();
		source.Close();
		DestroyWindow(window);
		puts("PASS Quick Settings split states, slider layers, audio page navigation, theme and scope");
	}

	void CheckToasts()
	{
		// XAML only exposes visual parents after attachment. Host both trees
		// in a hidden island so reparenting exercises the real ancestry check.
		auto window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
			0, 0, 420, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		CHECK(window != nullptr);
		Hosting::DesktopWindowXamlSource source;
		CHECK(SUCCEEDED(source.as<IDesktopWindowXamlSourceNative>()->AttachToWindow(window)));
		Grid root, desktop, history;
		desktop.Name(L"ToastCenterMainGrid");
		history.Name(L"NotificationCenterGrid");
		root.Children().Append(desktop);
		root.Children().Append(history);
		source.Content(root);
		PumpUI();
		for (auto name : { L"ToastBackgroundBorder", L"ToastBackgroundBorder2" })
		{
			auto surface = Match(Host::ShellExperience, borderType, name);
			CHECK(surface == Surface::Toast && IsFlyout(surface));
			CHECK(Match(Host::Shell, borderType, name) == surface);
			CHECK(Match(Host::Explorer, borderType, name) == Surface::None);
			CHECK(Match(Host::Start, borderType, name) == Surface::None);
			CHECK(Match(Host::ShellExperience, gridType, name) == Surface::None);
			Border card;
			card.Name(name);
			card.Opacity(0.83);
			Button action;
			card.Child(action);
			SolidColorBrush solid(Colors::White());
			card.Background(solid);
			history.Children().Append(card);
			WatchBackground(card, surface);
			CHECK(!ApplyBackground(card, surface, settings));
			CHECK(card.Background() == solid);
			history.Children().Clear();
			Grid container;
			desktop.Children().Append(container);
			container.Children().Append(card);
			CHECK(ApplyBackground(card, surface, settings));
			CheckAcrylic(card.Background(), AcrylicBackgroundSource::Backdrop);
			CHECK(card.Child() == action && std::abs(card.Opacity() - 0.83) < 0.0001);
			CHECK(solid.Color() == Colors::White());
			card.Background(nullptr);
			WatchBackground(card, surface);
			auto first = card.Background();
			CHECK(first.as<AcrylicBrush>().BackgroundSource() == AcrylicBackgroundSource::Backdrop);
			WatchBackground(card, surface);
			CHECK(card.Background() == first);
			CHECK(Write(Tint, 23) && Write(Luminosity, 67));
			PumpUI();
			CheckAcrylic(card.Background(), AcrylicBackgroundSource::Backdrop);
			for (int pass = 0; pass < 2; ++pass)
			{
				card.Visibility(Visibility::Collapsed);
				card.Background(solid);
				card.Visibility(Visibility::Visible);
				PumpUI();
				CheckAcrylic(card.Background(), AcrylicBackgroundSource::Backdrop);
			}
			container.Children().Clear();
			desktop.Children().Clear();
			history.Children().Append(card);
			card.Background(solid);
			CHECK(Write(Tint, 30) && Write(Luminosity, 30));
			PumpUI();
			CHECK(card.Background() == solid);
			history.Children().Clear();
		}
		CHECK(Match(Host::ShellExperience, borderType, L"BackgroundBorder") == Surface::None);
		source.Close();
		DestroyWindow(window);
		puts("PASS desktop toast acrylic, live settings, repeat banners and Win+N isolation");
	}

	void CheckStart()
	{
		CHECK(Match(Host::Start, gridType, L"RootGrid") == Surface::StartRoot);
		CHECK(Match(Host::Search, gridType, L"RootGrid") == Surface::None);
		CHECK(Match(Host::ShellExperience, gridType, L"RootGrid") == Surface::None);
		Grid root;
		Grid navigation;
		navigation.Name(L"RootPanel");
		root.Children().Append(navigation);
		Border background;
		background.Name(L"AcrylicBorder");
		root.Children().Append(background);
		CHECK(ApplyBackground(background, Match(Host::Start, borderType, L"AcrylicBorder"), settings));
		CheckAcrylic(background.Background());
		AcrylicBrush nativeStart;
		nativeStart.BackgroundSource(AcrylicBackgroundSource::Backdrop);
		background.Background(nativeStart);
		CHECK(ApplyBackground(background, Surface::StartBackground, settings));
		CheckAcrylic(background.Background(), AcrylicBackgroundSource::Backdrop);
		CHECK(ApplyBackground(background, Surface::StartUnderlay, settings));
		CHECK(background.Background().as<AcrylicBrush>().TintOpacity() == 0);

		Border search;
		search.Name(L"StartMenuSearchBox");
		search.Height(41.5);
		root.Children().Append(search);
		Border header;
		header.Name(L"TopLevelSuggestionsListHeader");
		root.Children().Append(header);
		Border overlay;
		overlay.Name(L"AcrylicOverlay");
		SolidColorBrush paint(Colors::White());
		overlay.Background(paint);
		overlay.Child(TextBlock());
		root.Children().Append(overlay);
		CHECK(Write(HideSearch, 1) && Write(HideRecommended, 1) && Write(HideBorder, 1));
		AddSettingsPanel(root);
		CHECK(overlay.Visibility() == Visibility::Visible);
		CHECK(overlay.Background().as<SolidColorBrush>().Color().A == 0);
		CHECK(paint.Color().A == 255 && paint.Opacity() == 1.0);
		CHECK(search.Visibility() == Visibility::Collapsed);
		CHECK(search.Height() == 41.5);
		CHECK(header.Visibility() == Visibility::Collapsed);
		header.Visibility(Visibility::Visible);
		CHECK(header.Visibility() == Visibility::Collapsed);
		AddSettingsPanel(root);
		CHECK(navigation.Children().Size() == 1);
		auto button = navigation.Children().GetAt(0).as<Button>();
		auto panel = button.Flyout().as<Flyout>().Content().as<StackPanel>();
		panel.Children().GetAt(1).as<Slider>().Value(73);
		CHECK(Read(Tint) == 73);
		CHECK(std::abs(background.Background().as<AcrylicBrush>().TintOpacity() - 0.73) < 0.0001);

		Grid second;
		Grid secondNav;
		secondNav.Name(L"RootPanel");
		second.Children().Append(secondNav);
		Border other;
		other.Name(L"AcrylicBorder");
		second.Children().Append(other);
		AddSettingsPanel(second);
		auto secondButton = secondNav.Children().GetAt(0).as<Button>();
		auto secondPanel = secondButton.Flyout().as<Flyout>().Content().as<StackPanel>();
		secondPanel.Children().GetAt(1).as<Slider>().Value(12);
		CHECK(std::abs(other.Background().as<AcrylicBrush>().TintOpacity() - 0.12) < 0.0001);
		CHECK(std::abs(background.Background().as<AcrylicBrush>().TintOpacity() - 0.73) < 0.0001);

		CHECK(Write(EditButton, 0));
		Grid noButton;
		Border box;
		box.Name(L"StartMenuSearchBox");
		noButton.Children().Append(box);
		AddSettingsPanel(noButton);
		CHECK(box.Visibility() == Visibility::Collapsed);
		puts("PASS Start, settings controls, optional items, duplicate and recreated trees");
	}

	void CheckPanels()
	{
		AcrylicBrush original;
		original.BackgroundSource(AcrylicBackgroundSource::HostBackdrop);
		original.TintOpacity(0.80);
		original.TintColor(Colors::Blue());
		original.FallbackColor(Colors::Red());
		for (auto name : { L"AppBorder", L"AccentAppBorder" })
		{
			Border border;
			border.Background(original);
			border.Opacity(0.75);
			CHECK(ApplyBackground(border, Match(Host::Search, borderType, name), settings));
			CheckAcrylic(border.Background());
			CHECK(border.Opacity() == 0.75);
			CHECK(original.TintColor() == Colors::Blue() && original.FallbackColor() == Colors::Red());
			AcrylicBrush nativeSearch;
			nativeSearch.BackgroundSource(AcrylicBackgroundSource::Backdrop);
			border.Background(nativeSearch);
			CHECK(ApplyBackground(border, Surface::Search, settings));
			CheckAcrylic(border.Background(), AcrylicBackgroundSource::Backdrop);
			CHECK(Match(Host::Start, borderType, name) == Surface::None);
		}
		CHECK(std::abs(original.TintOpacity() - 0.80) < 0.0001);
		puts("PASS Win+S, shared brush isolation and animation opacity");

		for (auto name : { L"NotificationCenterGrid", L"CalendarCenterGrid" })
		{
			Grid grid;
			grid.Background(original);
			CHECK(ApplyBackground(grid, Match(Host::ShellExperience, gridType, name), settings));
			CheckAcrylic(grid.Background());
			CHECK(grid.Opacity() == 1.0);
			CHECK(Match(Host::Explorer, gridType, name) == Surface::None);
		}
		puts("PASS Win+N notifications and calendar");

		Border tray;
		const auto overflow = Match(Host::Explorer, borderType, L"OverflowFlyoutBackgroundBorder");
		CHECK(ApplyBackground(tray, overflow, settings));
		CheckAcrylic(tray.Background());
		CHECK(tray.Background().as<AcrylicBrush>().BackgroundSource() == AcrylicBackgroundSource::HostBackdrop);
		tray.Background(SolidColorBrush(Colors::Black()));
		CHECK(ApplyBackground(tray, overflow, settings));
		CheckAcrylic(tray.Background());
		CHECK(ApplyBackground(tray, overflow, settings));
		CHECK(tray.Opacity() == 1.0);
		puts("PASS tray overflow, missing, solid and acrylic brushes");

		CHECK(Match(Host::Shell, L"ControlCenter.ControlCenterPage", L"") == Surface::None);
		for (auto host : { Host::Shell, Host::ShellExperience })
		{
			Grid quick;
			quick.Background(original);
			auto surface = Match(host, gridType, L"ControlCenterRegion");
			CHECK(surface == Surface::QuickSettings);
			CHECK(ApplyBackground(quick, surface, settings));
			CheckAcrylic(quick.Background());
			CHECK(quick.Opacity() == 1.0);
			CHECK(Match(host, gridType, L"MediaTransportControlsRegion") == Surface::Media);
			CHECK(Match(host, L"ControlCenter.MediaTransportControls", L"MediaTransportControls") == Surface::Media);
			CHECK(Match(host, gridType, L"NotificationCenterGrid") == Surface::Notifications);
		}
		CHECK(Match(Host::Search, gridType, L"ControlCenterRegion") == Surface::None);
		puts("PASS Win+A visible regions including the media card");

		WNDCLASSW wc{};
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.lpfnWndProc = DefWindowProcW;
		wc.lpszClassName = L"WindowsDashboard";
		CHECK(RegisterClassW(&wc) != 0);
		auto window = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, wc.lpszClassName,
			L"", WS_POPUP, 0, 0, 300, 300, nullptr, nullptr, wc.hInstance, nullptr);
		CHECK(window != nullptr);
		CHECK(!PanelIsOpen(window));
		auto previous = GetWindowLongPtrW(window, GWL_EXSTYLE);
		// Simulate the extra background a previous build left behind. Restrict
		// the call to this test process even if the real board is running.
		DWM_SYSTEMBACKDROP_TYPE backdrop = DWMSBT_TRANSIENTWINDOW;
		if (SUCCEEDED(DwmSetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop))))
		{
			CHECK(SUCCEEDED(RestoreWidgetsWindow(L"WidgetBoard.exe", GetCurrentProcessId())));
			CHECK(SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop))));
			CHECK(backdrop == DWMSBT_AUTO);
		}
		CHECK(SUCCEEDED(RestoreBoardOpacity(window)));
		CHECK(GetWindowLongPtrW(window, GWL_EXSTYLE) == previous);
		SetWindowLongPtrW(window, GWL_EXSTYLE, previous | WS_EX_LAYERED);
		CHECK(SetLayeredWindowAttributes(window, 0, 219, LWA_ALPHA));
		CHECK(RestoreBoardOpacity(window) == S_FALSE);
		CHECK(GetWindowLongPtrW(window, GWL_EXSTYLE) == (previous | WS_EX_LAYERED));
		CHECK(SetPropW(window, L"TranslucentSM.WidgetOpacity", reinterpret_cast<HANDLE>(1)));
		CHECK(RestoreBoardOpacity(window) == S_OK);
		CHECK(!GetPropW(window, L"TranslucentSM.WidgetOpacity"));
		CHECK(GetWindowLongPtrW(window, GWL_EXSTYLE) == previous);
		CHECK(RestoreBoardOpacity(window) == S_FALSE);
		DestroyWindow(window);
		UnregisterClassW(wc.lpszClassName, wc.hInstance);
		puts("PASS Widgets fade migration, restore and pre-existing styles");

		Grid input;
		CHECK(Match(Host::Explorer, L"WindowsInternal.ComposableShell.Experiences.TextInput.Common.InputSwitcher", L"") == Surface::InputRoot);
		CHECK(IsInputSwitcher(L"InputSwitcher.InputSwitcher"));
		CHECK(IsInputSwitcher(L"SystemTray.InputSwitcher"));
		CHECK(!IsInputSwitcher(L"SystemTray.NotificationAreaOverflow"));
		auto candidate = Match(Host::Explorer, gridType, L"");
		CHECK(!ApplyBackground(input, candidate, settings));
		input.Background(original);
		CHECK(ApplyBackground(input, candidate, settings));
		CheckAcrylic(input.Background());
		CHECK(input.Opacity() == 1.0);
		CHECK(Match(Host::Explorer, gridType, L"OtherGrid") == Surface::None);
		puts("PASS input switcher matching and acrylic-only styling");

		CHECK(HostFor(L"WidgetBoard.exe") == Host::Widgets);
		CHECK(Match(Host::Widgets, L"Microsoft.UI.Xaml.Controls.Grid", L"WidgetBoardContent") == Surface::Board);
		CHECK(Match(Host::Widgets, L"WidgetBoard.WidgetBoardLayoutView", L"WidgetBoardLayoutView") == Surface::Board);
		CHECK(Match(Host::Widgets, gridType, L"WidgetBoardContent") == Surface::None);
		CHECK(Match(Host::Widgets, L"WidgetBoard.WidgetFrame", L"") == Surface::None);
		CHECK(IsWidgetsWindow(L"WidgetBoard.exe", L"WindowsDashboard"));
		CHECK(IsWidgetsWindow(L"Widgets.exe", L"WindowsDashboard"));
		CHECK(!IsWidgetsWindow(L"WidgetService.exe", L"WindowsDashboard"));
		CHECK(!IsWidgetsWindow(L"WidgetBoard.exe", L"IME"));
		CHECK(RestoreWidgetsWindow(L"WidgetBoard.exe", 0) == E_INVALIDARG);
		puts("PASS Win+W host and window filtering");
	}
}

int wmain(int argc, wchar_t** argv)
{
	if (argc == 3 && !wcscmp(argv[1], L"--lifetime"))
	{
		HANDLE signal = OpenEventW(SYNCHRONIZE, FALSE, argv[2]);
		if (!signal) return 1;
		ExplorerSignals resident(GetCurrentProcessId(), true);
		resident.Complete(E_UNEXPECTED);
		if (resident.Wait(signal, 15000) != ExplorerWake::Refresh) return 2;
		resident.Begin();
		resident.Complete(S_OK);
		if (resident.Wait(signal, 15000) != ExplorerWake::Refresh) return 3;
		resident.Complete(E_FAIL);
		const auto result = resident.Wait(signal, 15000);
		CloseHandle(signal);
		return result == ExplorerWake::Stop ? 0 : 4;
	}
	try
	{
		winrt::init_apartment(winrt::apartment_type::single_threaded);
		auto manager = Windows::UI::Xaml::Hosting::WindowsXamlManager::InitializeForCurrentThread();
		CheckLauncher();
		CheckWatcher();
		CheckExplorerReplay();
		CheckRecovery();
		CheckPanels();
		CheckHighlights();
		CheckPanelHighlights();
		CheckActions();
		{
			TestRegistry registry;
			CheckRegistry();
			CheckReopening();
			CheckToasts();
			CheckStart();
		}
		manager.Close();
		winrt::uninit_apartment();
		printf("%d checks passed.\n", checks);
		return 0;
	}
	catch (winrt::hresult_error const& e)
	{
		fwprintf(stderr, L"XAML error 0x%08X: %s\n", e.code().value, e.message().c_str());
	}
	catch (std::exception const& e) { fprintf(stderr, "%s\n", e.what()); }
	return 1;
}
