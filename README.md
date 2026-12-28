# TranslucentSM

TranslucentSM customizes Windows shell backgrounds with acrylic. This fork of [rounk-ctrl/TranslucentSM](https://github.com/rounk-ctrl/TranslucentSM) targets Windows 11 x64. Windows updates can change the host, XAML template or backdrop used by a panel.

## Panel coverage

| Panel | Host | Implementation and limits |
|---|---|---|
| Start menu (Win) | `StartMenuExperienceHost.exe` | Styles `AcrylicBorder` and the acrylic underlay. The gear and visibility options depend on which Start controls exist. |
| Search (Win+S) | `SearchHost.exe` | Styles `AppBorder` and `AccentAppBorder`. Content inside web views can still have its own background. |
| Notifications and date (Win+N) | `ShellExperienceHost.exe` | Styles `NotificationCenterGrid` and `CalendarCenterGrid` independently. Today’s circle, date text, selection borders, checked Do Not Disturb bell and settings link use neutral brushes. Lunar holidays use bold neutral text at 92% of the original opacity. Ordinary dates keep their native styling. |
| System notification banners (toasts) | `ShellExperienceHost.exe` | Applies acrylic to the [desktop toast border](https://github.com/ramensoftware/windows-11-notification-center-styling-guide#toast-notifications) inside the toast view. Preserves the message, buttons and animation. Cards saved in Win+N keep their own backgrounds. |
| Hidden tray icons (^) | `explorer.exe` | Styles the overflow background, including templates with a solid or missing brush. |
| Quick Settings (Win+A) | `ShellHost.exe` or `ShellExperienceHost.exe` | Styles `ControlCenterRegion` and the media card. Selected buttons, including split controls, switch fills and the active parts of sliders get neutral, translucent highlights. |
| Input method switcher (Win+Space) | `explorer.exe` | Styles unnamed acrylic backgrounds under the input switcher and the selected row and its indicator. IME candidate windows and the touch keyboard are separate surfaces. |
| Widgets and recommendations (Win+W) | `WidgetBoard.exe` or `Widgets.exe` | Uses a rounded [SystemBackdropElement](https://learn.microsoft.com/en-us/windows/windows-app-sdk/api/winrt/microsoft.ui.xaml.controls.systembackdropelement?view=windows-app-sdk-2.0) with desktop acrylic on `WidgetBoardContent`. Requires the Windows App Runtime 2 board template. Cards and text retain their opacity. |

## Running

Download the x64 ZIP from [GitHub Releases](https://github.com/Phansurf/TranslucentSM/releases/latest), extract it to a new folder and run `start.exe`. Leave the included DLL beside the launcher. The source code archives require a local build.

Keep `start.exe` and `StartTAP.dll` from the same build in one directory. Run the launcher in your normal desktop session. For example, from PowerShell at the repository root after a Release build, run

```powershell
.\x64\Release\start.exe
```

Run `start.exe` once per desktop session. One monitor watches Start, Search and the taskbar. If Windows replaces any of those processes, the monitor registers the new host automatically. The tray and Win+Space share the taskbar host. The monitor also handles notification banners, Win+N, Win+A and Widgets as Windows displays them.

The monitor follows the owner of the taskbar even if the previous Explorer process stays open. It rechecks desktop registrations every 30 seconds and checks on-demand panels while they are visible. Launching another copy requests a check right away. In Explorer, this also asks the existing watcher to scan the tray and Win+Space again and restore their current opacity. Regular periodic checks leave a working subscription alone. If an older notification-only monitor is running, this version asks it to stop before taking over.

| Command | Behavior |
|---|---|
| `start.exe` | Start monitoring all panels and initialize Widgets if available. |
| `start.exe /monitor` | Monitor all panels, deferring Widgets until the board is visible. |
| `start.exe /stop` | Stop monitoring. Existing XAML changes remain until the host closes. |
| `start.exe /once` | Attempt one pass. This mode cannot recover from a host restart. |

Keep the monitor running for automatic recovery. When upgrading, extract the program into a separate directory and stop the old monitor first. The launcher leaves an already loaded TranslucentSM DLL in place, even if the file on disk has changed. Each host gets the new DLL when Windows next starts that host. Signing out and back in and then launching the new build applies it to every host.

You can select a single host with `/process` and a different DLL file in the same directory with `/dllname`. For example, these commands target Search and the newer Widgets board individually.

```powershell
.\x64\Release\start.exe /process SearchHost.exe
.\x64\Release\start.exe /process WidgetBoard.exe
```

A targeted run exits after initialization. For `/process ShellExperienceHost.exe` and `/process ShellHost.exe`, open Win+N or Win+A respectively within two minutes. A desktop notification banner can also activate the Win+N host. The launcher waits until the flyout is visible. For single-pass runs, exit code 0 means the requested initialization calls succeeded. Code 1 indicates at least one missing host or initialization failure, and 2 indicates invalid arguments. A successful call does not prove that the current template exposes the expected background.

The XAML paths use `InitializeXamlDiagnosticsEx` and an `IVisualTreeServiceCallback2` listener. Explorer uses a temporary taskbar hook. Each Explorer process has separate readiness, failure and refresh signals. The worker lets a newly started Explorer reach four seconds of uptime before connecting. It tries the primary connection twice, then checks up to four connection names if the primary is missing. It keeps retrying if the connection is unavailable.

The Explorer watcher retries startup failures with delays from half a second to ten seconds. Permission errors and unavailable interfaces wait for a manual relaunch. After a partial registration, only fresh tray or input switcher events count as evidence that the subscription works. If registration succeeds before either panel appears, the watcher checks again after five seconds and once more ten seconds later. It revokes the previous subscription before requesting a fresh copy of the XAML tree. A manual relaunch can interrupt the wait.

Widgets uses the WinUI 3 diagnostics connection in the Windows Web Experience Pack. The launcher removes the extra backdrop and board fade from earlier builds. Only the region inside the rounded border gets acrylic. The launcher grants packaged apps read access to the settings and read/execute access to the DLL as needed, preserving existing permissions. It does not install a startup task.

## Settings

Open the gear in Start on supported layouts. Both sliders affect the seven panels and desktop notification banners. At zero on both sliders, the acrylic keeps the desktop blur with no extra tint or luminosity layer. This matches the intent of TranslucentTB’s acrylic mode with a transparent tint (`#00000000`). Windows still renders each panel’s blur and noise. Increasing the sliders adds a neutral light or dark tint for legibility. The old Start accent cache is ignored.

On the first run, an existing 30/30 default pair changes to 0/0 and the white Start overlay is hidden. Other slider combinations are preserved. After this migration you can set either slider to any value, including 30/30. The shell panels preserve their native acrylic source and cover the full background with the effect. Loaded panels watch for settings changes. Widgets checks for updated values while visible.

Selected Quick Settings tiles, calendar highlights and selected list entries use translucent white in dark mode and translucent black in light mode. The same rules cover native button, switch, slider, selection indicator and accent progress templates across the supported hosts. The tray and Win+Space rules require an ancestor in the target flyout. Widgets uses the same control rules with WinUI 3. Native links and system-accent text actions use neutral foregrounds. Widgets checks the foreground of each loaded card action and its individual text runs, including when a card reuses colors from an older Windows theme or replaces its text. Web content, images, app icons and independent data colors keep their original colors. The normal selected fill is 27% opaque, with distinct hover and pressed states. The filled slider track uses 79% opacity and the center of the thumb uses 88%. The Start settings sliders use the same highlights where their template exposes these parts. The style leaves the opacity of the control itself unchanged. Unselected controls, the unused slider track, disabled controls and High Contrast retain their native styling. These changes leave the Windows accent color alone.

The background beneath each panel affects the result. Compare panels over the same image. [Windows can substitute a solid background](https://learn.microsoft.com/en-us/windows/apps/design/style/acrylic#usability-and-adaptability) when transparency effects are disabled or Battery Saver is active. High Contrast also changes how Windows renders these surfaces.

All values are DWORDs under `HKCU\Software\TranslucentSM`.

| Value | Default | Meaning |
|---|---:|---|
| `TintOpacity` | 0 | Shared acrylic tint strength, 0–100 |
| `TintLuminosityOpacity` | 0 | Shared acrylic luminosity opacity, 0–100 |
| `HideSearch` | 0 | Collapse the Start search box |
| `HideBorder` | 1 | Hide Start's white overlay |
| `HideRecommended` | 0 | Collapse supported Start recommendation sections |
| `EditButton` | 1 | Show the Start settings gear |
| `NeutralDefaultsApplied` | 1 after first launch | Records the one-time change to the old 30/30 default pair. |
| `VerboseLog` | 0 | Enable diagnostic logs when a host initializes |

Verbose logs use the host's temporary directory and a name such as `TranslucentSM_SearchHost.exe_1234.log`. Packaged hosts can have a separate temporary directory. Disable logging when finished to limit disk usage.

## Building and testing

Use Visual Studio 2022 with Desktop development with C++, the v143 toolset, Windows SDK 10.0.26100 and the x64 Windows App Runtime 2. The build generates separate WinUI 3 headers for Widgets from the installed runtime. You can supply its metadata directory with `/p:WinUIRuntimeDirectory=...`. Restore the NuGet packages in `start.sln` and build **Release | x64**. From an x64 Visual Studio Developer PowerShell, run

```powershell
msbuild .\start.sln /restore /p:RestorePackagesConfig=true /p:Configuration=Release /p:Platform=x64
.\tests\run.ps1
```

The test executable creates real XAML controls, a hidden test window and a temporary registry key. It checks panel selection, preservation of native backdrop sources, shared tint and luminosity, fallback brushes, live settings updates, repeated opens, notification banners in a hidden XAML island, cleanup of the legacy Widgets fade and launcher restrictions. It also launches a temporary child process to test host exit and replacement, checks for an existing style DLL, tests duplicate launches with private events and simulates the handoff from the earlier monitor. The tests simulate delayed and partial registration and check the calendar, selected list items, checked buttons and slider parts in a hidden XAML window with light and dark themes. The WinUI 3 controller and the actual appearance require a live check.

For an Explorer recovery test, leave the monitor running and check the tray and Win+Space before and after a planned Explorer restart. Allow a few seconds for the new taskbar to load. Open each panel twice before relaunching `start.exe`, then check both again after relaunch. Verbose logs show the new process ID, registration results, panel event counts and manual replay requests. The program never restarts Explorer automatically.

For a visual check, enable Windows transparency effects, put a contrasting window behind each panel and open it twice. Check that the text and icons stay legible.

In Win+A, hover over each half of a selected split tile such as Bluetooth. Both halves should have a neutral fill that stands out against an inactive tile. Compare the filled and unfilled sections of a slider. Open **Select sound output** beside the volume slider, use **Back**, and repeat. The device list and mixer should remain responsive, and the main panel should retain its styling. You can check navigation without changing the output device or volume.

Test both halves of Win+N, the tray after reopening it, Win+Space with multiple input methods, and the background between Widgets cards. Check two banners in succession before opening Win+N, then check that the saved notifications remain legible. Compare light and dark themes. Verify the circle behind today’s date and the active input row’s thin bar, including after a selection change. Check the Do Not Disturb bell, the settings link and the action links in Widgets cards. Check that no white rectangle surrounds the board and that the controls in each flyout stay readable.
