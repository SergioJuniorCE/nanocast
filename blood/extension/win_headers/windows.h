#ifndef _WIN_H_
#define _WIN_H_
#include <stddef.h>
#include <stdint.h>
#define WINAPI __stdcall
#define APIENTRY __stdcall
#define CALLBACK __stdcall
typedef void *PVOID;
typedef void **LPPVOID;
typedef void *HANDLE;
typedef void *HMODULE;
typedef void *LPVOID;
typedef const void *LPCVOID;
typedef unsigned long DWORD;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef unsigned int UINT;
typedef long LONG;
typedef long long LONGLONG;
typedef unsigned long long ULONG_PTR;
typedef __WCHAR_TYPE__ WCHAR;
typedef uintptr_t UINT_PTR;
typedef DWORD *LPDWORD;
typedef BOOL *LPBOOL;
typedef void *LPSECURITY_ATTRIBUTES;
typedef const WCHAR *LPCWSTR;
typedef WCHAR *LPWSTR;
typedef ULONG_PTR *PULONG_PTR;
#define TRUE 1
#define FALSE 0
#define WAIT_OBJECT_0 0u
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INFINITE 0xFFFFFFFFu
#define ERROR_TIMEOUT 1460u
#define DUPLICATE_SAME_ACCESS 2u
#define CP_UTF8 65001u
#define TIME_ZONE_ID_INVALID 0xFFFFFFFFu
#define TIME_ZONE_ID_STANDARD 1u
#define TIME_ZONE_ID_DAYLIGHT 2u
typedef struct _SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;
typedef struct _FILETIME {
    DWORD dwLowDateTime;
    DWORD dwHighDateTime;
} FILETIME, *PFILETIME, *LPFILETIME;
typedef union _LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; };
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct _RTL_CRITICAL_SECTION_DEBUG *PRTL_CRITICAL_SECTION_DEBUG;
typedef struct _RTL_CRITICAL_SECTION {
    PRTL_CRITICAL_SECTION_DEBUG DebugInfo;
    LONG LockCount;
    LONG RecursionCount;
    HANDLE OwningThread;
    HANDLE LockSemaphore;
    ULONG_PTR SpinCount;
} RTL_CRITICAL_SECTION, CRITICAL_SECTION, *PCRITICAL_SECTION, *LPCRITICAL_SECTION;
typedef struct _RTL_CONDITION_VARIABLE { void *Ptr; } RTL_CONDITION_VARIABLE, CONDITION_VARIABLE, *PCONDITION_VARIABLE;
typedef struct _RTL_RUN_ONCE { void *Ptr; } RTL_RUN_ONCE, INIT_ONCE, *PINIT_ONCE;
#define INIT_ONCE_STATIC_INIT { 0 }
typedef struct _TIME_ZONE_INFORMATION {
    LONG Bias;
    WCHAR StandardName[32];
    SYSTEMTIME StandardDate;
    LONG StandardBias;
    WCHAR DaylightName[32];
    SYSTEMTIME DaylightDate;
    LONG DaylightBias;
} TIME_ZONE_INFORMATION, *PTIME_ZONE_INFORMATION;
typedef struct _SECURITY_ATTRIBUTES { DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle; } SECURITY_ATTRIBUTES;
typedef struct _STARTUPINFOW { DWORD cb; LPWSTR lpReserved, lpDesktop, lpTitle; DWORD dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags; WORD wShowWindow, cbReserved2; void *lpReserved2; HANDLE hStdInput, hStdOutput, hStdError; } STARTUPINFOW, *LPSTARTUPINFOW;
typedef struct _PROCESS_INFORMATION { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } PROCESS_INFORMATION, *LPPROCESS_INFORMATION;
typedef struct _OVERLAPPED { ULONG_PTR Internal, InternalHigh; DWORD Offset, OffsetHigh; HANDLE hEvent; } OVERLAPPED, *LPOVERLAPPED;
typedef BOOL (WINAPI *PINIT_ONCE_FN)(PINIT_ONCE, PVOID, PVOID *);
__declspec(dllimport) void WINAPI GetSystemTime(LPSYSTEMTIME);
__declspec(dllimport) BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME *, LPFILETIME);
__declspec(dllimport) DWORD WINAPI GetTimeZoneInformation(PTIME_ZONE_INFORMATION);
__declspec(dllimport) BOOL WINAPI QueryPerformanceFrequency(PLARGE_INTEGER);
__declspec(dllimport) BOOL WINAPI QueryPerformanceCounter(PLARGE_INTEGER);
__declspec(dllimport) DWORD WINAPI GetModuleFileNameW(HMODULE, LPWSTR, DWORD);
__declspec(dllimport) int WINAPI WideCharToMultiByte(UINT, DWORD, const WCHAR *, int, char *, int, const char *, BOOL *);
__declspec(dllimport) HANDLE WINAPI GetCurrentProcess(void);
__declspec(dllimport) BOOL WINAPI DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, BOOL, DWORD);
__declspec(dllimport) DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) DWORD WINAPI GetLastError(void);
__declspec(dllimport) BOOL WINAPI InitOnceExecuteOnce(PINIT_ONCE, PINIT_ONCE_FN, PVOID, LPPVOID);
__declspec(dllimport) void WINAPI InitializeCriticalSection(LPCRITICAL_SECTION);
__declspec(dllimport) void WINAPI DeleteCriticalSection(LPCRITICAL_SECTION);
__declspec(dllimport) void WINAPI EnterCriticalSection(LPCRITICAL_SECTION);
__declspec(dllimport) void WINAPI LeaveCriticalSection(LPCRITICAL_SECTION);
__declspec(dllimport) void WINAPI InitializeConditionVariable(PCONDITION_VARIABLE);
__declspec(dllimport) void WINAPI WakeConditionVariable(PCONDITION_VARIABLE);
__declspec(dllimport) void WINAPI WakeAllConditionVariable(PCONDITION_VARIABLE);
__declspec(dllimport) BOOL WINAPI SleepConditionVariableCS(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD);
typedef size_t SIZE_T;
typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID);
typedef const WCHAR *PCWSTR;
__declspec(dllimport) BOOL WINAPI ReadFile(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
__declspec(dllimport) BOOL WINAPI WriteFile(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED);
__declspec(dllimport) HANDLE WINAPI GetStdHandle(DWORD);
__declspec(dllimport) HANDLE WINAPI CreateFileW(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
__declspec(dllimport) DWORD WINAPI GetFileAttributesW(LPCWSTR);
__declspec(dllimport) DWORD WINAPI GetFullPathNameW(LPCWSTR, DWORD, LPWSTR, LPWSTR *);
__declspec(dllimport) BOOL WINAPI GetFileSizeEx(HANDLE, PLARGE_INTEGER);
__declspec(dllimport) BOOL WINAPI CreateDirectoryW(LPCWSTR, LPSECURITY_ATTRIBUTES);
__declspec(dllimport) HANDLE WINAPI CreateEventW(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCWSTR);
__declspec(dllimport) BOOL WINAPI SetEvent(HANDLE);
__declspec(dllimport) BOOL WINAPI ResetEvent(HANDLE);
__declspec(dllimport) HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD);
__declspec(dllimport) LONG WINAPI InterlockedIncrement(volatile LONG *);
__declspec(dllimport) LONG WINAPI InterlockedDecrement(volatile LONG *);
__declspec(dllimport) int WINAPI MultiByteToWideChar(UINT, DWORD, const char *, int, LPWSTR, int);
__declspec(dllimport) long WINAPI BCryptGenRandom(void *, unsigned char *, unsigned long, unsigned long);
#endif
