#pragma once
#include "Settings.h"
#include <functional>

namespace tsm
{
	// One registry notification per bound background. Only enqueue work on
	// the thread pool. The owning UI thread re-arms before reading the values
	// so changes coalesce while a panel is suspended or a slider is moving.
	class SettingsWatch
	{
		HKEY key = nullptr;
		HANDLE changed = nullptr;
		PTP_WAIT wait = nullptr;
		std::function<void()> enqueue;

		static void CALLBACK Changed(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT) noexcept
		{
			try { static_cast<SettingsWatch*>(context)->enqueue(); }
			catch (...) {} // The dispatcher can shut down with the host.
		}

	public:
		SettingsWatch() = default;
		SettingsWatch(SettingsWatch const&) = delete;
		SettingsWatch& operator=(SettingsWatch const&) = delete;

		void Start(std::function<void()> callback)
		{
			if (key || RegOpenKeyExW(HKEY_CURRENT_USER, SettingsKey, 0, KEY_NOTIFY, &key) != ERROR_SUCCESS) return;
			enqueue = std::move(callback);
			changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
			if (changed) wait = CreateThreadpoolWait(Changed, this, nullptr);
			Arm();
		}

		void Arm()
		{
			if (wait && RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC,
				changed, TRUE) == ERROR_SUCCESS)
				SetThreadpoolWait(wait, changed, nullptr);
		}

		~SettingsWatch()
		{
			if (wait)
			{
				SetThreadpoolWait(wait, nullptr, nullptr);
				WaitForThreadpoolWaitCallbacks(wait, TRUE);
				CloseThreadpoolWait(wait);
			}
			if (key) RegCloseKey(key);
			if (changed) CloseHandle(changed);
		}
	};
}
