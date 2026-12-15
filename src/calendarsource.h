// Calendar access for Windows: Windows.ApplicationModel.Appointments through the raw WinRT ABI,
// with Outlook COM as a fallback when the appointment store is denied and Outlook is installed.
// AGPL-3.0, as Tinycast. Nothing is cached here; main.cpp calls load() on a worker thread.
#pragma once
#include <windows.h>
#pragma warning(push, 0)
#include <windows.applicationmodel.appointments.h>
#pragma warning(pop)
#include <roapi.h>
#include <winstring.h>
#include <objbase.h>
#include <oleauto.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "calendar.h"
#pragma comment(lib, "runtimeobject")
#pragma comment(lib, "ole32")
#pragma comment(lib, "oleaut32")

namespace calendarsource {

namespace detail {

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    explicit Com(T* raw) : p(raw) {}
    ~Com() { reset(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    Com(Com&& other) noexcept : p(other.p) { other.p = nullptr; }
    Com& operator=(Com&& other) noexcept {
        if (this != &other) {
            reset();
            p = other.p;
            other.p = nullptr;
        }
        return *this;
    }
    void reset() {
        if (p) p->Release();
        p = nullptr;
    }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
    T** put() {
        reset();
        return &p;
    }
};

inline std::wstring takeHString(HSTRING value) {
    if (!value) return {};
    UINT32 length = 0;
    PCWSTR raw = WindowsGetStringRawBuffer(value, &length);
    std::wstring out(raw ? raw : L"", length);
    WindowsDeleteString(value);
    return out;
}

inline HSTRING makeHString(const std::wstring& text) {
    HSTRING value = nullptr;
    if (FAILED(WindowsCreateString(text.c_str(), (UINT32)text.size(), &value))) return nullptr;
    return value;
}

inline HRESULT activateFactory(const wchar_t* className, REFIID iid, void** out) {
    HSTRING name = makeHString(className);
    if (!name) return E_OUTOFMEMORY;
    HRESULT hr = RoGetActivationFactory(name, iid, out);
    WindowsDeleteString(name);
    return hr;
}

// IAsyncOperation reports completion through IAsyncInfo; the worker thread has no message pump to await it.
template <class TOp, class TResult>
inline HRESULT awaitOperation(TOp* op, TResult* result, DWORD timeoutMs = 15000) {
    if (!op || !result) return E_POINTER;
    Com<ABI::Windows::Foundation::IAsyncInfo> info;
    HRESULT hr = op->QueryInterface(__uuidof(ABI::Windows::Foundation::IAsyncInfo),
                                    reinterpret_cast<void**>(&info.p));
    if (FAILED(hr) || !info) return FAILED(hr) ? hr : E_NOINTERFACE;
    ABI::Windows::Foundation::AsyncStatus status = ABI::Windows::Foundation::AsyncStatus::Started;
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        hr = info->get_Status(&status);
        if (FAILED(hr)) return hr;
        if (status != ABI::Windows::Foundation::AsyncStatus::Started) break;
        if (GetTickCount64() >= deadline) {
            info->Cancel();
            return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        }
        Sleep(10);
    }
    if (status == ABI::Windows::Foundation::AsyncStatus::Completed) return op->GetResults(result);
    if (status == ABI::Windows::Foundation::AsyncStatus::Error) {
        HRESULT error = E_FAIL;
        info->get_ErrorCode(&error);
        return FAILED(error) ? error : E_FAIL;
    }
    return E_ABORT;
}

// Windows.Foundation.DateTime is 100ns ticks since 1601-01-01 UTC.
constexpr int64_t kFileTimeUnixEpoch = 116444736000000000LL;
constexpr double kTicksPerSecond = 10000000.0;

inline int64_t systemTimeToTicks(const SYSTEMTIME& st) {
    FILETIME ft{};
    if (!SystemTimeToFileTime(&st, &ft)) return 0;
    return ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

inline double ticksToUnix(int64_t ticks) { return (double)(ticks - kFileTimeUnixEpoch) / kTicksPerSecond; }

inline bool systemTimeFromUnix(double utc, SYSTEMTIME& out) {
    int64_t ticks = (int64_t)std::llround(utc * kTicksPerSecond) + kFileTimeUnixEpoch;
    if (ticks < 0) return false;
    ULARGE_INTEGER value;
    value.QuadPart = (ULONGLONG)ticks;
    FILETIME ft{value.LowPart, value.HighPart};
    return FileTimeToSystemTime(&ft, &out) != 0;
}

inline dates::Civil localCivilFromUnix(double utc) {
    SYSTEMTIME us{}, ls{};
    if (!systemTimeFromUnix(utc, us)) return {};
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &us, &ls)) ls = us;
    return {ls.wYear, ls.wMonth, ls.wDay, ls.wHour, ls.wMinute, ls.wSecond};
}

inline bool localDayRange(double nowUtc, int spanDays, SYSTEMTIME& startLocal, SYSTEMTIME& endLocal) {
    SYSTEMTIME nowUtcSt{};
    if (!systemTimeFromUnix(nowUtc, nowUtcSt)) return false;
    SYSTEMTIME localNow{};
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &nowUtcSt, &localNow)) return false;
    startLocal = {};
    startLocal.wYear = localNow.wYear;
    startLocal.wMonth = localNow.wMonth;
    startLocal.wDay = localNow.wDay;
    FILETIME localStartFile{};
    if (!SystemTimeToFileTime(&startLocal, &localStartFile)) return false;
    ULARGE_INTEGER value;
    value.LowPart = localStartFile.dwLowDateTime;
    value.HighPart = localStartFile.dwHighDateTime;
    // Treat the wall clock as FILETIME to add whole calendar days, then convert back to local fields.
    value.QuadPart += (ULONGLONG)spanDays * 24ULL * 60ULL * 60ULL * 10000000ULL;
    FILETIME endFile{value.LowPart, value.HighPart};
    return FileTimeToSystemTime(&endFile, &endLocal) != 0;
}

inline bool localSystemTimeToUnix(const SYSTEMTIME& local, double& utc) {
    SYSTEMTIME us{};
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &us)) return false;
    utc = ticksToUnix(systemTimeToTicks(us));
    return true;
}

// --- Windows.ApplicationModel.Appointments ---------------------------------------------------------------

inline bool loadWindowsAppointments(double nowUtc, int spanDays, std::vector<calendar::Event>& out) {
    SYSTEMTIME localStart{}, localEnd{};
    if (!localDayRange(nowUtc, spanDays, localStart, localEnd)) return false;
    SYSTEMTIME startUtc{}, endUtc{};
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &localStart, &startUtc) ||
        !TzSpecificLocalTimeToSystemTime(nullptr, &localEnd, &endUtc))
        return false;
    const int64_t startTicks = systemTimeToTicks(startUtc);
    const int64_t endTicks = systemTimeToTicks(endUtc);
    if (endTicks <= startTicks) return false;

    Com<ABI::Windows::ApplicationModel::Appointments::IAppointmentManagerStatics2> manager;
    HRESULT hr = activateFactory(
        RuntimeClass_Windows_ApplicationModel_Appointments_AppointmentManager,
        __uuidof(ABI::Windows::ApplicationModel::Appointments::IAppointmentManagerStatics2),
        reinterpret_cast<void**>(&manager.p));
    if (FAILED(hr) || !manager) return false;

    Com<__FIAsyncOperation_1_Windows__CApplicationModel__CAppointments__CAppointmentStore> storeOp;
    hr = manager->RequestStoreAsync(
        ABI::Windows::ApplicationModel::Appointments::AppointmentStoreAccessType_AllCalendarsReadOnly, &storeOp.p);
    if (FAILED(hr) || !storeOp) return false;

    Com<ABI::Windows::ApplicationModel::Appointments::IAppointmentStore> store;
    hr = awaitOperation(storeOp.p, &store.p);
    if (FAILED(hr) || !store) return false;

    ABI::Windows::Foundation::DateTime rangeStart{startTicks};
    ABI::Windows::Foundation::TimeSpan rangeLength{endTicks - startTicks};
    Com<__FIAsyncOperation_1___FIVectorView_1_Windows__CApplicationModel__CAppointments__CAppointment> listOp;
    hr = store->FindAppointmentsAsync(rangeStart, rangeLength, &listOp.p);
    if (FAILED(hr) || !listOp) return false;

    Com<__FIVectorView_1_Windows__CApplicationModel__CAppointments__CAppointment> list;
    hr = awaitOperation(listOp.p, &list.p);
    if (FAILED(hr) || !list) return false;

    UINT32 count = 0;
    if (FAILED(list->get_Size(&count))) return false;
    std::unordered_map<std::wstring, std::wstring> calendarNames;

    auto calendarNameFor = [&](const std::wstring& calendarId) -> std::wstring {
        if (calendarId.empty()) return L"";
        auto it = calendarNames.find(calendarId);
        if (it != calendarNames.end()) return it->second;
        std::wstring name;
        HSTRING id = makeHString(calendarId);
        if (id) {
            Com<__FIAsyncOperation_1_Windows__CApplicationModel__CAppointments__CAppointmentCalendar> op;
            if (SUCCEEDED(store->GetAppointmentCalendarAsync(id, &op.p)) && op) {
                Com<ABI::Windows::ApplicationModel::Appointments::IAppointmentCalendar> calendar;
                if (SUCCEEDED(awaitOperation(op.p, &calendar.p)) && calendar) {
                    HSTRING display = nullptr;
                    if (SUCCEEDED(calendar->get_DisplayName(&display))) name = takeHString(display);
                }
            }
            WindowsDeleteString(id);
        }
        calendarNames.emplace(calendarId, name);
        return name;
    };

    out.clear();
    out.reserve(count);
    for (UINT32 i = 0; i < count; ++i) {
        ABI::Windows::ApplicationModel::Appointments::IAppointment* raw = nullptr;
        if (FAILED(list->GetAt(i, &raw)) || !raw) continue;
        Com<ABI::Windows::ApplicationModel::Appointments::IAppointment> appointment(raw);
        Com<ABI::Windows::ApplicationModel::Appointments::IAppointment2> extra;
        if (FAILED(appointment->QueryInterface(
                __uuidof(ABI::Windows::ApplicationModel::Appointments::IAppointment2),
                reinterpret_cast<void**>(&extra.p))))
            extra.reset();

        boolean canceled = 0;
        if (extra && SUCCEEDED(extra->get_IsCanceledMeeting(&canceled)) && canceled) continue;

        ABI::Windows::Foundation::DateTime startTime{};
        ABI::Windows::Foundation::TimeSpan duration{};
        if (FAILED(appointment->get_StartTime(&startTime)) || FAILED(appointment->get_Duration(&duration))) continue;

        calendar::Event event;
        event.start = ticksToUnix(startTime.UniversalTime);
        event.end = ticksToUnix(startTime.UniversalTime + duration.Duration);
        if (event.end < event.start) event.end = event.start;
        event.localStart = localCivilFromUnix(event.start);
        event.localEnd = localCivilFromUnix(event.end);

        HSTRING subject = nullptr;
        if (SUCCEEDED(appointment->get_Subject(&subject))) event.title = takeHString(subject);
        if (event.title.empty()) event.title = L"(No Title)";
        HSTRING location = nullptr;
        if (SUCCEEDED(appointment->get_Location(&location))) event.location = takeHString(location);
        HSTRING details = nullptr;
        std::wstring body;
        if (SUCCEEDED(appointment->get_Details(&details))) body = takeHString(details);
        boolean allDay = 0;
        if (SUCCEEDED(appointment->get_AllDay(&allDay))) event.allDay = allDay != 0;

        std::wstring calendarId;
        std::wstring onlineMeeting;
        if (extra) {
            HSTRING localId = nullptr;
            if (SUCCEEDED(extra->get_LocalId(&localId))) event.id = takeHString(localId);
            HSTRING calendarIdString = nullptr;
            if (SUCCEEDED(extra->get_CalendarId(&calendarIdString))) calendarId = takeHString(calendarIdString);
            HSTRING online = nullptr;
            if (SUCCEEDED(extra->get_OnlineMeetingLink(&online))) onlineMeeting = takeHString(online);
            ABI::Windows::ApplicationModel::Appointments::AppointmentParticipantResponse response =
                ABI::Windows::ApplicationModel::Appointments::AppointmentParticipantResponse_Unknown;
            if (SUCCEEDED(extra->get_UserResponse(&response)))
                event.declined =
                    response == ABI::Windows::ApplicationModel::Appointments::AppointmentParticipantResponse_Declined;
        }
        if (event.id.empty()) event.id = calendarId + L"|" + std::to_wstring(startTime.UniversalTime);
        event.link = calendar::detect(std::vector<std::wstring>{onlineMeeting, event.location, body});
        event.calendarName = calendarNameFor(calendarId);
        out.push_back(std::move(event));
    }
    return true;
}

// --- Outlook COM fallback ---------------------------------------------------------------------------------

inline HRESULT invokeDispatch(IDispatch* object, const wchar_t* name, VARIANT* arg, VARIANT* out) {
    if (!object) return E_POINTER;
    LPOLESTR names[] = {const_cast<LPOLESTR>(name)};
    DISPID id = 0;
    HRESULT hr = object->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &id);
    if (FAILED(hr)) return hr;
    DISPPARAMS params{};
    if (arg) {
        params.rgvarg = arg;
        params.cArgs = 1;
    }
    return object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD | DISPATCH_PROPERTYGET, &params, out,
                          nullptr, nullptr);
}

inline Com<IDispatch> dispatchResult(IDispatch* object, const wchar_t* name, VARIANT* arg) {
    VARIANT out;
    VariantInit(&out);
    Com<IDispatch> result;
    if (SUCCEEDED(invokeDispatch(object, name, arg, &out)) && out.vt == VT_DISPATCH && out.pdispVal) {
        result.p = out.pdispVal;
        result.p->AddRef();
    }
    VariantClear(&out);
    return result;
}

inline bool propertyString(IDispatch* object, const wchar_t* name, std::wstring& out) {
    VARIANT value;
    VariantInit(&value);
    bool ok = SUCCEEDED(invokeDispatch(object, name, nullptr, &value)) && value.vt == VT_BSTR && value.bstrVal;
    if (ok) out.assign(value.bstrVal, SysStringLen(value.bstrVal));
    VariantClear(&value);
    return ok;
}

inline bool propertyLong(IDispatch* object, const wchar_t* name, long& out) {
    VARIANT value;
    VariantInit(&value);
    bool ok = false;
    if (SUCCEEDED(invokeDispatch(object, name, nullptr, &value))) {
        if (value.vt == VT_I4) {
            out = value.lVal;
            ok = true;
        } else if (value.vt == VT_I2) {
            out = value.iVal;
            ok = true;
        } else if (value.vt == VT_R8) {
            out = (long)value.dblVal;
            ok = true;
        }
    }
    VariantClear(&value);
    return ok;
}

inline bool propertyBool(IDispatch* object, const wchar_t* name, bool& out) {
    VARIANT value;
    VariantInit(&value);
    bool ok = false;
    if (SUCCEEDED(invokeDispatch(object, name, nullptr, &value))) {
        if (value.vt == VT_BOOL) {
            out = value.boolVal != VARIANT_FALSE;
            ok = true;
        } else if (value.vt == VT_I4) {
            out = value.lVal != 0;
            ok = true;
        }
    }
    VariantClear(&value);
    return ok;
}

inline bool propertyDate(IDispatch* object, const wchar_t* name, DATE& out) {
    VARIANT value;
    VariantInit(&value);
    bool ok = false;
    if (SUCCEEDED(invokeDispatch(object, name, nullptr, &value))) {
        if (value.vt == VT_DATE) {
            out = value.date;
            ok = true;
        } else if (value.vt == VT_R8) {
            out = value.dblVal;
            ok = true;
        }
    }
    VariantClear(&value);
    return ok;
}

inline bool putBoolProperty(IDispatch* object, const wchar_t* name, bool value) {
    if (!object) return false;
    LPOLESTR names[] = {const_cast<LPOLESTR>(name)};
    DISPID id = 0;
    if (FAILED(object->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &id))) return false;
    VARIANT argument;
    VariantInit(&argument);
    argument.vt = VT_BOOL;
    argument.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    DISPID named = DISPID_PROPERTYPUT;
    DISPPARAMS params{};
    params.rgvarg = &argument;
    params.cArgs = 1;
    params.rgdispidNamedArgs = &named;
    params.cNamedArgs = 1;
    HRESULT hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &params, nullptr, nullptr, nullptr);
    VariantClear(&argument);
    return SUCCEEDED(hr);
}

struct BstrArg {
    VARIANT value;
    explicit BstrArg(const std::wstring& text) {
        VariantInit(&value);
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocStringLen(text.c_str(), (UINT)text.size());
    }
    ~BstrArg() { VariantClear(&value); }
    BstrArg(const BstrArg&) = delete;
    BstrArg& operator=(const BstrArg&) = delete;
};

inline bool dateToLocalAndUnix(DATE date, dates::Civil& local, double& utc) {
    SYSTEMTIME st{};
    if (!VariantTimeToSystemTime(date, &st)) return false;
    local = {st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond};
    if (!localSystemTimeToUnix(st, utc)) {
        utc = (date - 25569.0) * 86400.0;
        return true;
    }
    return true;
}

inline std::wstring outlookDateText(const SYSTEMTIME& st) {
    wchar_t date[64] = L"", time[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, nullptr, date, (int)std::size(date), nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &st, nullptr, time, (int)std::size(time));
    return std::wstring(date) + L" " + time;
}

inline bool loadOutlook(double nowUtc, int spanDays, std::vector<calendar::Event>& out) {
    CLSID clsid{};
    if (FAILED(CLSIDFromProgID(L"Outlook.Application", &clsid))) return false;
    Com<IDispatch> app;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&app.p))) || !app) return false;

    BstrArg mapi(L"MAPI");
    Com<IDispatch> ns = dispatchResult(app.p, L"GetNamespace", &mapi.value);
    if (!ns) return false;

    VARIANT folderArg;
    VariantInit(&folderArg);
    folderArg.vt = VT_I4;
    folderArg.lVal = 9;  // olFolderCalendar
    Com<IDispatch> folder = dispatchResult(ns.p, L"GetDefaultFolder", &folderArg);
    VariantClear(&folderArg);
    if (!folder) return false;

    std::wstring calendarName;
    if (!propertyString(folder.p, L"Name", calendarName) || calendarName.empty()) calendarName = L"Calendar";
    Com<IDispatch> items = dispatchResult(folder.p, L"Items", nullptr);
    if (!items) return false;

    putBoolProperty(items.p, L"IncludeRecurrences", true);
    BstrArg sortOrder(L"[Start]");
    invokeDispatch(items.p, L"Sort", &sortOrder.value, nullptr);

    SYSTEMTIME localStart{}, localEnd{};
    if (!localDayRange(nowUtc, spanDays, localStart, localEnd)) return false;
    // shortcut: Outlook Restrict dates use the user's short date/time format, which Outlook normally accepts;
    // switch to a DASL query if a locale rejects it.
    std::wstring filter = L"[Start] >= '" + outlookDateText(localStart) + L"' AND [Start] < '" +
                          outlookDateText(localEnd) + L"'";
    BstrArg filterArg(filter);
    Com<IDispatch> restricted = dispatchResult(items.p, L"Restrict", &filterArg.value);
    if (!restricted) return false;
    items = std::move(restricted);

    long count = 0;
    if (!propertyLong(items.p, L"Count", count) || count <= 0) {
        // A successful empty calendar is still a working Outlook source.
        out.clear();
        return true;
    }

    out.clear();
    out.reserve((size_t)(std::min)(count, 500L));
    for (long i = 1; i <= count; ++i) {
        VARIANT index;
        VariantInit(&index);
        index.vt = VT_I4;
        index.lVal = i;
        Com<IDispatch> item = dispatchResult(items.p, L"Item", &index);
        VariantClear(&index);
        if (!item) continue;

        bool canceled = false;
        long meetingStatus = 0;
        if (propertyLong(item.p, L"MeetingStatus", meetingStatus) && (meetingStatus == 5 || meetingStatus == 7)) canceled = true;
        if (canceled) continue;

        DATE startDate = 0, endDate = 0;
        if (!propertyDate(item.p, L"Start", startDate) || !propertyDate(item.p, L"End", endDate)) continue;

        calendar::Event event;
        if (!dateToLocalAndUnix(startDate, event.localStart, event.start)) continue;
        if (!dateToLocalAndUnix(endDate, event.localEnd, event.end)) continue;
        if (event.end < event.start) event.end = event.start;

        if (!propertyString(item.p, L"Subject", event.title) || event.title.empty()) event.title = L"(No Title)";
        propertyString(item.p, L"Location", event.location);
        propertyBool(item.p, L"AllDayEvent", event.allDay);
        long responseStatus = 0;
        if (propertyLong(item.p, L"ResponseStatus", responseStatus)) event.declined = responseStatus == 4;  // olResponseDeclined

        std::wstring body, onlineMeeting, entryId;
        propertyString(item.p, L"Body", body);
        propertyString(item.p, L"OnlineMeetingLink", onlineMeeting);
        propertyString(item.p, L"EntryID", entryId);
        event.calendarName = calendarName;
        event.id = (entryId.empty() ? event.title : entryId) + L"|" + std::to_wstring((long long)std::llround(event.start));
        event.link = calendar::detect(std::vector<std::wstring>{onlineMeeting, event.location, body});
        out.push_back(std::move(event));
    }
    return true;
}

}  // namespace detail

struct Result {
    std::vector<calendar::Event> events;
    std::wstring source;  // "Windows appointments", "Outlook", or empty when neither was readable
    std::wstring notice;  // one-line status for the screen when no events are shown
    bool hasCalendar = false;
};

inline Result load(double nowUtc, int spanDays = calendar::kSpanDays) {
    HRESULT ro = RoInitialize(RO_INIT_MULTITHREADED);
    bool roInitialized = SUCCEEDED(ro);
    bool comInitialized = false;
    if (!roInitialized && ro != RPC_E_CHANGED_MODE) comInitialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));

    Result result;
    bool windowsWorked = detail::loadWindowsAppointments(nowUtc, spanDays, result.events);
    if (windowsWorked) {
        result.hasCalendar = true;
        result.source = L"Windows appointments";
        result.notice = L"Nothing scheduled in the next 7 days";
    } else {
        result.events.clear();
        bool outlookWorked = detail::loadOutlook(nowUtc, spanDays, result.events);
        if (outlookWorked) {
            result.hasCalendar = true;
            result.source = L"Outlook";
            result.notice = L"Nothing scheduled in the next 7 days";
        } else {
            result.events.clear();
            result.hasCalendar = false;
            result.source.clear();
            result.notice = L"No calendar available. Add a calendar account in Windows Settings or install Outlook.";
        }
    }

    if (comInitialized) CoUninitialize();
    if (roInitialized) RoUninitialize();
    CoFreeUnusedLibrariesEx(0, 0);
    return result;
}

// Availability probes for diagnostics; they never ask for the appointment store or open a calendar folder.
inline bool winrtAppointmentManagerAvailable() {
    HRESULT ro = RoInitialize(RO_INIT_MULTITHREADED);
    bool roInitialized = SUCCEEDED(ro);
    bool comInitialized = false;
    if (!roInitialized && ro != RPC_E_CHANGED_MODE) comInitialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ABI::Windows::ApplicationModel::Appointments::IAppointmentManagerStatics2* manager = nullptr;
    HRESULT hr = detail::activateFactory(
        RuntimeClass_Windows_ApplicationModel_Appointments_AppointmentManager,
        __uuidof(ABI::Windows::ApplicationModel::Appointments::IAppointmentManagerStatics2),
        reinterpret_cast<void**>(&manager));
    if (SUCCEEDED(hr) && manager) manager->Release();
    if (comInitialized) CoUninitialize();
    if (roInitialized) RoUninitialize();
    return SUCCEEDED(hr);
}

inline bool outlookInstalled() {
    CLSID clsid{};
    return SUCCEEDED(CLSIDFromProgID(L"Outlook.Application", &clsid));
}

}  // namespace calendarsource
