#pragma once
#include <windows.h>
#include <strsafe.h>
#include <cstdarg>

namespace tsmlog
{
	inline HANDLE& FileHandle() { static HANDLE h = INVALID_HANDLE_VALUE; return h; }
	inline SRWLOCK& Lock() { static SRWLOCK lock = SRWLOCK_INIT; return lock; }
	inline bool Enabled()
	{
		AcquireSRWLockShared(&Lock());
		bool enabled = FileHandle() != INVALID_HANDLE_VALUE;
		ReleaseSRWLockShared(&Lock());
		return enabled;
	}
	inline bool VerboseRequested()
	{
		DWORD dw = 0, dwSize = sizeof(dw);
		if (RegGetValue(HKEY_CURRENT_USER, L"Software\\TranslucentSM", L"VerboseLog",
			RRF_RT_DWORD, nullptr, &dw, &dwSize) != ERROR_SUCCESS)
			return false;
		return dw != 0;
	}
	inline void Init(const wchar_t* processName)
	{
		AcquireSRWLockExclusive(&Lock());
		if (FileHandle() != INVALID_HANDLE_VALUE) { ReleaseSRWLockExclusive(&Lock()); return; }
		if (!VerboseRequested()) { ReleaseSRWLockExclusive(&Lock()); return; }
		wchar_t temp[MAX_PATH] = {};
		DWORD length = GetTempPathW(MAX_PATH, temp);
		if (!length || length >= MAX_PATH) { ReleaseSRWLockExclusive(&Lock()); return; }
		wchar_t nameBuf[MAX_PATH] = {};
		if (processName == nullptr || processName[0] == 0)
			GetModuleFileNameW(nullptr, nameBuf, MAX_PATH);
		else
			StringCchCopyW(nameBuf, ARRAYSIZE(nameBuf), processName);
		const wchar_t* base = nameBuf;
		if (const wchar_t* s = wcsrchr(nameBuf, L'\\')) base = s + 1;
		if (const wchar_t* s = wcsrchr(base, L'/')) base = s + 1;
		wchar_t path[MAX_PATH * 2] = {};
		StringCchPrintfW(path, ARRAYSIZE(path), L"%sTranslucentSM_%s_%lu.log", temp, base, GetCurrentProcessId());
		HANDLE h = CreateFileW(path, FILE_APPEND_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		FileHandle() = h;
		if (h != INVALID_HANDLE_VALUE && GetLastError() != ERROR_ALREADY_EXISTS)
		{
			const char bom[] = "\xEF\xBB\xBF";
			DWORD written = 0;
			WriteFile(h, bom, 3, &written, nullptr);
		}
		ReleaseSRWLockExclusive(&Lock());
	}
	inline void Write(const wchar_t* fmt, ...)
	{
		AcquireSRWLockExclusive(&Lock());
		HANDLE h = FileHandle();
		if (h == INVALID_HANDLE_VALUE) { ReleaseSRWLockExclusive(&Lock()); return; }
		wchar_t buffer[4096] = {};
		va_list args; va_start(args, fmt);
		StringCchVPrintfW(buffer, ARRAYSIZE(buffer), fmt, args);
		va_end(args);
		StringCchCatW(buffer, ARRAYSIZE(buffer), L"\r\n");
		char utf8[4096 * 3] = {};
		int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, -1, utf8, sizeof(utf8), nullptr, nullptr);
		if (bytes > 1) { DWORD written = 0; WriteFile(h, utf8, static_cast<DWORD>(bytes - 1), &written, nullptr); }
		ReleaseSRWLockExclusive(&Lock());
	}
}
#define TSMLOG_INIT(name) ::tsmlog::Init(name)
#define TSMLOG(...) ::tsmlog::Write(__VA_ARGS__)
