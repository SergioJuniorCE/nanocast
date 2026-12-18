//go:build windows

package main

// Calendar access for Windows: Windows.ApplicationModel.Appointments through the
// raw WinRT ABI, with Outlook COM as a fallback when the appointment store is
// denied and Outlook is installed. Ported from src/calendarsource.h.

import (
	"math"
	"runtime"
	"strconv"
	"syscall"
	"time"
	"unicode/utf16"
	"unsafe"
)

var (
	calOle32    = syscall.NewLazyDLL("ole32.dll")
	calOleAut32 = syscall.NewLazyDLL("oleaut32.dll")
	calCombase  = syscall.NewLazyDLL("combase.dll")

	procCalCoInitializeEx          = calOle32.NewProc("CoInitializeEx")
	procCalCoUninitialize          = calOle32.NewProc("CoUninitialize")
	procCalCoCreateInstance        = calOle32.NewProc("CoCreateInstance")
	procCalCLSIDFromProgID         = calOle32.NewProc("CLSIDFromProgID")
	procCalCoFreeUnusedLibrariesEx = calOle32.NewProc("CoFreeUnusedLibrariesEx")
	procCalRoInitialize            = calCombase.NewProc("RoInitialize")
	procCalRoUninitialize          = calCombase.NewProc("RoUninitialize")
	procCalRoGetActivationFactory  = calCombase.NewProc("RoGetActivationFactory")
	procCalWindowsCreateString     = calCombase.NewProc("WindowsCreateString")
	procCalWindowsGetStringRawBuf  = calCombase.NewProc("WindowsGetStringRawBuffer")
	procCalWindowsDeleteString     = calCombase.NewProc("WindowsDeleteString")
	procCalVariantClear            = calOleAut32.NewProc("VariantClear")
	procCalSysAllocStringLen       = calOleAut32.NewProc("SysAllocStringLen")
)

var (
	iidCalIAppointmentManagerStatics2 = comGUID{0x0a81f60d, 0xd04f, 0x4034, [8]byte{0xaf, 0x72, 0xa3, 0x65, 0x73, 0xb4, 0x5f, 0xf0}}
	iidCalIAppointmentStore           = comGUID{0xa461918c, 0x7a47, 0x4d96, [8]byte{0x96, 0xc9, 0x15, 0xcd, 0x8a, 0x05, 0xa7, 0x35}}
	iidCalIAppointment                = comGUID{0xdd002f2f, 0x2bdd, 0x4076, [8]byte{0x90, 0xa3, 0x22, 0xc2, 0x75, 0x31, 0x29, 0x65}}
	iidCalIAppointment2               = comGUID{0x5e85983c, 0x540f, 0x3452, [8]byte{0x9b, 0x5c, 0x0d, 0xd7, 0xad, 0x4c, 0x65, 0xa2}}
	iidCalIAppointmentCalendar        = comGUID{0x5273819d, 0x8339, 0x3d4f, [8]byte{0xa0, 0x2f, 0x64, 0x08, 0x44, 0x52, 0xbb, 0x5d}}
	iidCalIAsyncInfo                  = comGUID{0x00000036, 0x0000, 0x0000, [8]byte{0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}}
	iidCalIDispatch                   = comGUID{0x00020400, 0x0000, 0x0000, [8]byte{0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}}
)

const (
	calFileTimeUnixEpoch = int64(116444736000000000)
	calTicksPerSecond    = 10000000.0
	calAsyncTimeout      = 15000
)

func calFailed(r uintptr) bool { return int32(uint32(r)) < 0 }

func calTicksToUnix(ticks int64) float64 {
	return float64(ticks-calFileTimeUnixEpoch) / calTicksPerSecond
}

func calUnixToTicks(utc float64) int64 {
	return int64(math.Round(utc*calTicksPerSecond)) + calFileTimeUnixEpoch
}

// --- WinRT strings ------------------------------------------------------------------------------------

func calHStringCreate(text string) uintptr {
	u16, err := syscall.UTF16FromString(text)
	if err != nil || len(u16) == 0 {
		return 0
	}
	var h uintptr
	hr, _, _ := procCalWindowsCreateString.Call(
		uintptr(unsafe.Pointer(&u16[0])), uintptr(len(u16)-1), uintptr(unsafe.Pointer(&h)),
	)
	runtime.KeepAlive(u16)
	if calFailed(hr) {
		return 0
	}
	return h
}

func calHStringTake(h uintptr) string {
	if h == 0 {
		return ""
	}
	var length uint32
	raw, _, _ := procCalWindowsGetStringRawBuf.Call(h, uintptr(unsafe.Pointer(&length)))
	var text string
	if raw != 0 && length > 0 {
		text = string(utf16.Decode(unsafe.Slice((*uint16)(nativePtr(raw)), int(length))))
	}
	procCalWindowsDeleteString.Call(h)
	return text
}

func calHStringDelete(h uintptr) {
	if h != 0 {
		procCalWindowsDeleteString.Call(h)
	}
}

// --- WinRT async helpers ------------------------------------------------------------------------------

const (
	calAsyncStarted   = 0
	calAsyncCompleted = 1
	calAsyncError     = 3
)

// calAwaitOperation polls IAsyncInfo::get_Status (the worker has no message pump)
// and returns the GetResults pointer on success, or a failing HRESULT.
func calAwaitOperation(op uintptr, timeoutMs int) (uintptr, uintptr) {
	if op == 0 {
		return 0, 0x80004003 // E_POINTER
	}
	var info uintptr
	hr := comCall(op, 0, uintptr(unsafe.Pointer(&iidCalIAsyncInfo)), uintptr(unsafe.Pointer(&info)))
	if calFailed(hr) || info == 0 {
		return 0, hr
	}
	defer comRelease(info)
	deadline := time.Now().Add(time.Duration(timeoutMs) * time.Millisecond)
	var status int32
	for {
		hr = comCall(info, 7, uintptr(unsafe.Pointer(&status))) // get_Status
		if calFailed(hr) {
			return 0, hr
		}
		if status != calAsyncStarted {
			break
		}
		if time.Now().After(deadline) {
			comCall(info, 9) // Cancel
			return 0, 0x800705b4
		}
		time.Sleep(10 * time.Millisecond)
	}
	if status == calAsyncCompleted {
		var result uintptr
		hr = comCall(op, 8, uintptr(unsafe.Pointer(&result))) // GetResults
		if calFailed(hr) {
			return 0, hr
		}
		return result, 0
	}
	if status == calAsyncError {
		var code int32
		if hr2 := comCall(info, 8, uintptr(unsafe.Pointer(&code))); !calFailed(hr2) && code < 0 {
			return 0, uintptr(uint32(code))
		}
		return 0, 0x80004005 // E_FAIL
	}
	return 0, 0x80004004 // E_ABORT
}

// --- Windows.ApplicationModel.Appointments ------------------------------------------------------------

func calCalendarNameFor(store uintptr, calendarID string, cache map[string]string) string {
	if calendarID == "" {
		return ""
	}
	if name, ok := cache[calendarID]; ok {
		return name
	}
	name := ""
	idH := calHStringCreate(calendarID)
	if idH != 0 {
		var op uintptr
		hr := comCall(store, 8, idH, uintptr(unsafe.Pointer(&op))) // GetAppointmentCalendarAsync
		calHStringDelete(idH)
		if !calFailed(hr) && op != 0 {
			calendar, hr2 := calAwaitOperation(op, calAsyncTimeout)
			comRelease(op)
			if !calFailed(hr2) && calendar != 0 {
				var display uintptr
				if hr3 := comCall(calendar, 7, uintptr(unsafe.Pointer(&display))); !calFailed(hr3) && display != 0 {
					name = calHStringTake(display)
				}
				comRelease(calendar)
			}
		}
	}
	cache[calendarID] = name
	return name
}

func calReadWinRTAppointment(store, list uintptr, index uint32, calendarNames map[string]string) (calendarEvent, bool) {
	var raw uintptr
	if hr := comCall(list, 6, uintptr(index), uintptr(unsafe.Pointer(&raw))); calFailed(hr) || raw == 0 {
		return calendarEvent{}, false
	}
	defer comRelease(raw)

	var extra uintptr
	if hr := comCall(raw, 0, uintptr(unsafe.Pointer(&iidCalIAppointment2)), uintptr(unsafe.Pointer(&extra))); calFailed(hr) {
		extra = 0
	}
	if extra != 0 {
		defer comRelease(extra)
		var canceled byte
		if hr := comCall(extra, 22, uintptr(unsafe.Pointer(&canceled))); !calFailed(hr) && canceled != 0 {
			return calendarEvent{}, false
		}
	}

	var startTicks, durationTicks int64
	if hr := comCall(raw, 6, uintptr(unsafe.Pointer(&startTicks))); calFailed(hr) {
		return calendarEvent{}, false
	}
	if hr := comCall(raw, 8, uintptr(unsafe.Pointer(&durationTicks))); calFailed(hr) {
		return calendarEvent{}, false
	}
	var event calendarEvent
	event.Start = calTicksToUnix(startTicks)
	event.End = calTicksToUnix(startTicks + durationTicks)
	if event.End < event.Start {
		event.End = event.Start
	}
	event.LocalStart = calendarUnixToLocalCivil(event.Start)
	event.LocalEnd = calendarUnixToLocalCivil(event.End)

	var subject, location uintptr
	if hr := comCall(raw, 12, uintptr(unsafe.Pointer(&subject))); !calFailed(hr) {
		event.Title = calHStringTake(subject)
	}
	if event.Title == "" {
		event.Title = "(No Title)"
	}
	if hr := comCall(raw, 10, uintptr(unsafe.Pointer(&location))); !calFailed(hr) {
		event.Location = calHStringTake(location)
	}
	var body string
	var detailsH uintptr
	if hr := comCall(raw, 14, uintptr(unsafe.Pointer(&detailsH))); !calFailed(hr) {
		body = calHStringTake(detailsH)
	}
	var allDay byte
	if hr := comCall(raw, 25, uintptr(unsafe.Pointer(&allDay))); !calFailed(hr) {
		event.AllDay = allDay != 0
	}

	var calendarID, onlineMeeting string
	if extra != 0 {
		var localIDH, calendarIDH, onlineH uintptr
		if hr := comCall(extra, 6, uintptr(unsafe.Pointer(&localIDH))); !calFailed(hr) {
			event.ID = calHStringTake(localIDH)
		}
		if hr := comCall(extra, 7, uintptr(unsafe.Pointer(&calendarIDH))); !calFailed(hr) {
			calendarID = calHStringTake(calendarIDH)
		}
		if hr := comCall(extra, 15, uintptr(unsafe.Pointer(&onlineH))); !calFailed(hr) {
			onlineMeeting = calHStringTake(onlineH)
		}
		response := int32(4) // AppointmentParticipantResponse_Unknown
		if hr := comCall(extra, 19, uintptr(unsafe.Pointer(&response))); !calFailed(hr) {
			event.Declined = response == 3 // Declined
		}
	}
	if event.ID == "" {
		event.ID = calendarID + "|" + strconv.FormatInt(startTicks, 10)
	}
	if link, ok := calendarDetectLink([]string{onlineMeeting, event.Location, body}); ok {
		event.Link = &link
	}
	event.CalendarName = calCalendarNameFor(store, calendarID, calendarNames)
	return event, true
}

func loadWindowsAppointments(nowUtc float64, spanDays int) ([]calendarEvent, bool) {
	localNow := time.Unix(int64(math.Floor(nowUtc)), 0).Local()
	localStart := time.Date(localNow.Year(), localNow.Month(), localNow.Day(), 0, 0, 0, 0, time.Local)
	localEnd := localStart.AddDate(0, 0, spanDays)
	startTicks := calUnixToTicks(float64(localStart.Unix()))
	endTicks := calUnixToTicks(float64(localEnd.Unix()))
	if endTicks <= startTicks {
		return nil, false
	}

	classH := calHStringCreate("Windows.ApplicationModel.Appointments.AppointmentManager")
	if classH == 0 {
		return nil, false
	}
	var manager uintptr
	hr, _, _ := procCalRoGetActivationFactory.Call(classH,
		uintptr(unsafe.Pointer(&iidCalIAppointmentManagerStatics2)), uintptr(unsafe.Pointer(&manager)))
	calHStringDelete(classH)
	if calFailed(hr) || manager == 0 {
		return nil, false
	}
	defer comRelease(manager)

	var storeOp uintptr
	hr = comCall(manager, 9, 1 /* AppointmentStoreAccessType_AllCalendarsReadOnly */, uintptr(unsafe.Pointer(&storeOp)))
	if calFailed(hr) || storeOp == 0 {
		return nil, false
	}
	store, hr2 := calAwaitOperation(storeOp, calAsyncTimeout)
	comRelease(storeOp)
	if calFailed(hr2) || store == 0 {
		return nil, false
	}
	defer comRelease(store)

	var listOp uintptr
	hr = comCall(store, 13, uintptr(startTicks), uintptr(endTicks-startTicks), uintptr(unsafe.Pointer(&listOp)))
	if calFailed(hr) || listOp == 0 {
		return nil, false
	}
	list, hr2 := calAwaitOperation(listOp, calAsyncTimeout)
	comRelease(listOp)
	if calFailed(hr2) || list == 0 {
		return nil, false
	}
	defer comRelease(list)

	var count uint32
	if hr := comCall(list, 7, uintptr(unsafe.Pointer(&count))); calFailed(hr) {
		return nil, false
	}
	events := make([]calendarEvent, 0, count)
	calendarNames := map[string]string{}
	for i := uint32(0); i < count; i++ {
		if event, ok := calReadWinRTAppointment(store, list, i, calendarNames); ok {
			events = append(events, event)
		}
	}
	_ = iidCalIAppointment
	_ = iidCalIAppointmentCalendar
	return events, true
}

// --- Outlook COM fallback -----------------------------------------------------------------------------

type calVariant struct {
	vt    uint16
	r1    uint16
	r2    uint16
	r3    uint16
	val   uint64
	extra uint64
}

type calDispParams struct {
	rgvarg            *calVariant
	rgdispidNamedArgs *int32
	cArgs             uint32
	cNamedArgs        uint32
}

const (
	calVTEmpty    = 0
	calVTI2       = 2
	calVTI4       = 3
	calVTR8       = 5
	calVTDate     = 7
	calVTBSTR     = 8
	calVTDispatch = 9
	calVTBool     = 11
)

func calVariantInt(v int32) calVariant {
	return calVariant{vt: calVTI4, val: uint64(uint32(v))}
}

func calVariantBool(v bool) calVariant {
	if v {
		return calVariant{vt: calVTBool, val: 0xffff}
	}
	return calVariant{vt: calVTBool, val: 0}
}

func calVariantBSTR(text string) (calVariant, bool) {
	u16, err := syscall.UTF16FromString(text)
	if err != nil {
		return calVariant{}, false
	}
	bstr, _, _ := procCalSysAllocStringLen.Call(uintptr(unsafe.Pointer(&u16[0])), uintptr(len(u16)-1))
	runtime.KeepAlive(u16)
	if bstr == 0 {
		return calVariant{}, false
	}
	return calVariant{vt: calVTBSTR, val: uint64(bstr)}, true
}

func calVariantClear(v *calVariant) {
	if v == nil {
		return
	}
	if v.vt != calVTEmpty {
		procCalVariantClear.Call(uintptr(unsafe.Pointer(v)))
	}
	v.vt = calVTEmpty
	v.val = 0
}

func calBSTRString(b uintptr) string {
	if b == 0 {
		return ""
	}
	byteLen := *(*uint32)(unsafe.Add(nativePtr(b), -4))
	chars := int(byteLen / 2)
	if chars <= 0 {
		return ""
	}
	return string(utf16.Decode(unsafe.Slice((*uint16)(nativePtr(b)), chars)))
}

func calInvokeDispatch(obj uintptr, name string, arg *calVariant, out *calVariant) uintptr {
	if obj == 0 {
		return 0x80004003
	}
	name16, err := syscall.UTF16PtrFromString(name)
	if err != nil {
		return 0x80070057
	}
	var iidNull comGUID
	dispID := int32(0)
	hr := comCall(obj, 5, uintptr(unsafe.Pointer(&iidNull)), uintptr(unsafe.Pointer(&name16)),
		1, 0x400, uintptr(unsafe.Pointer(&dispID)))
	runtime.KeepAlive(name16)
	if calFailed(hr) {
		return hr
	}
	params := calDispParams{}
	if arg != nil {
		params.rgvarg = arg
		params.cArgs = 1
	}
	var outPtr uintptr
	if out != nil {
		outPtr = uintptr(unsafe.Pointer(out))
	}
	return comCall(obj, 6, uintptr(dispID), uintptr(unsafe.Pointer(&iidNull)), 0x400,
		3, /* DISPATCH_METHOD | DISPATCH_PROPERTYGET */
		uintptr(unsafe.Pointer(&params)), outPtr, 0, 0)
}

func calDispatchResult(obj uintptr, name string, arg *calVariant) uintptr {
	var out calVariant
	hr := calInvokeDispatch(obj, name, arg, &out)
	var result uintptr
	if !calFailed(hr) && out.vt == calVTDispatch && out.val != 0 {
		result = uintptr(out.val)
		comCall(result, 1) // AddRef; VariantClear releases the original reference
	}
	calVariantClear(&out)
	return result
}

func calPropertyString(obj uintptr, name string, out *string) bool {
	var v calVariant
	hr := calInvokeDispatch(obj, name, nil, &v)
	ok := !calFailed(hr) && v.vt == calVTBSTR && v.val != 0
	if ok {
		*out = calBSTRString(uintptr(v.val))
	}
	calVariantClear(&v)
	return ok
}

func calPropertyLong(obj uintptr, name string, out *int32) bool {
	var v calVariant
	hr := calInvokeDispatch(obj, name, nil, &v)
	ok := false
	if !calFailed(hr) {
		switch v.vt {
		case calVTI4:
			*out = int32(uint32(v.val))
			ok = true
		case calVTI2:
			*out = int32(int16(uint32(v.val)))
			ok = true
		case calVTR8:
			*out = int32(math.Float64frombits(v.val))
			ok = true
		}
	}
	calVariantClear(&v)
	return ok
}

func calPropertyBool(obj uintptr, name string, out *bool) bool {
	var v calVariant
	hr := calInvokeDispatch(obj, name, nil, &v)
	ok := false
	if !calFailed(hr) {
		switch v.vt {
		case calVTBool:
			*out = int16(uint16(v.val)) != 0
			ok = true
		case calVTI4:
			*out = int32(uint32(v.val)) != 0
			ok = true
		}
	}
	calVariantClear(&v)
	return ok
}

func calPropertyDate(obj uintptr, name string, out *float64) bool {
	var v calVariant
	hr := calInvokeDispatch(obj, name, nil, &v)
	ok := false
	if !calFailed(hr) {
		if v.vt == calVTDate || v.vt == calVTR8 {
			*out = math.Float64frombits(v.val)
			ok = true
		}
	}
	calVariantClear(&v)
	return ok
}

func calPutBoolProperty(obj uintptr, name string, value bool) bool {
	if obj == 0 {
		return false
	}
	name16, err := syscall.UTF16PtrFromString(name)
	if err != nil {
		return false
	}
	var iidNull comGUID
	dispID := int32(0)
	hr := comCall(obj, 5, uintptr(unsafe.Pointer(&iidNull)), uintptr(unsafe.Pointer(&name16)),
		1, 0x400, uintptr(unsafe.Pointer(&dispID)))
	runtime.KeepAlive(name16)
	if calFailed(hr) {
		return false
	}
	argument := calVariantBool(value)
	named := int32(-3) // DISPID_PROPERTYPUT
	params := calDispParams{
		rgvarg:            &argument,
		rgdispidNamedArgs: &named,
		cArgs:             1,
		cNamedArgs:        1,
	}
	hr = comCall(obj, 6, uintptr(dispID), uintptr(unsafe.Pointer(&iidNull)), 0x400,
		4 /* DISPATCH_PROPERTYPUT */, uintptr(unsafe.Pointer(&params)), 0, 0, 0)
	calVariantClear(&argument)
	return !calFailed(hr)
}

// calOleDateToCivil converts an OLE Automation DATE to local wall-clock fields.
// VariantTimeToSystemTime takes a double by value, which syscall cannot pass in
// XMM registers, so the date math is done here.
func calOleDateToCivil(date float64) (calendarCivil, bool) {
	if math.IsNaN(date) || math.IsInf(date, 0) {
		return calendarCivil{}, false
	}
	days := int64(math.Floor(date))
	frac := date - float64(days)
	secs := int64(math.Round(frac * 86400.0))
	if secs >= 86400 {
		days++
		secs -= 86400
	}
	// OLE automation epoch is 1899-12-30, 25569 days before 1970-01-01.
	y, m, d := calendarCivilFromDays(days - 25569)
	hour := secs / 3600
	secs %= 3600
	minute := secs / 60
	second := secs % 60
	return calendarCivil{Year: y, Month: m, Day: d, Hour: int(hour), Minute: int(minute), Second: int(second)}, true
}

func calOutlookDateText(c calendarCivil) string {
	ctx := calendarContext{}
	return calendarLocaleDateFormat(c, 0, "", ctx) + " " + calendarLocaleTimeFormat(c, 0, "", ctx)
}

func calParseOutlookItem(item uintptr, calendarName string) (calendarEvent, bool) {
	var meetingStatus int32
	if calPropertyLong(item, "MeetingStatus", &meetingStatus) && (meetingStatus == 5 || meetingStatus == 7) {
		return calendarEvent{}, false
	}
	var startDate, endDate float64
	if !calPropertyDate(item, "Start", &startDate) || !calPropertyDate(item, "End", &endDate) {
		return calendarEvent{}, false
	}
	var event calendarEvent
	localStart, ok := calOleDateToCivil(startDate)
	if !ok {
		return calendarEvent{}, false
	}
	localEnd, ok := calOleDateToCivil(endDate)
	if !ok {
		return calendarEvent{}, false
	}
	event.LocalStart = localStart
	event.LocalEnd = localEnd
	event.Start = calendarUnixFromLocalCivil(localStart)
	event.End = calendarUnixFromLocalCivil(localEnd)
	if event.End < event.Start {
		event.End = event.Start
	}
	if !calPropertyString(item, "Subject", &event.Title) || event.Title == "" {
		event.Title = "(No Title)"
	}
	calPropertyString(item, "Location", &event.Location)
	calPropertyBool(item, "AllDayEvent", &event.AllDay)
	var response int32
	if calPropertyLong(item, "ResponseStatus", &response) {
		event.Declined = response == 4 // olResponseDeclined
	}
	var body, onlineMeeting, entryID string
	calPropertyString(item, "Body", &body)
	calPropertyString(item, "OnlineMeetingLink", &onlineMeeting)
	calPropertyString(item, "EntryID", &entryID)
	event.CalendarName = calendarName
	idBase := entryID
	if idBase == "" {
		idBase = event.Title
	}
	event.ID = idBase + "|" + strconv.FormatInt(int64(math.Round(event.Start)), 10)
	if link, ok := calendarDetectLink([]string{onlineMeeting, event.Location, body}); ok {
		event.Link = &link
	}
	return event, true
}

func loadOutlookAppointments(nowUtc float64, spanDays int) ([]calendarEvent, bool) {
	progID, err := syscall.UTF16PtrFromString("Outlook.Application")
	if err != nil {
		return nil, false
	}
	var clsid comGUID
	hr, _, _ := procCalCLSIDFromProgID.Call(uintptr(unsafe.Pointer(progID)), uintptr(unsafe.Pointer(&clsid)))
	runtime.KeepAlive(progID)
	if calFailed(hr) {
		return nil, false
	}
	var app uintptr
	hr, _, _ = procCalCoCreateInstance.Call(
		uintptr(unsafe.Pointer(&clsid)), 0, 4, /* CLSCTX_LOCAL_SERVER */
		uintptr(unsafe.Pointer(&iidCalIDispatch)), uintptr(unsafe.Pointer(&app)),
	)
	if calFailed(hr) || app == 0 {
		return nil, false
	}
	defer comRelease(app)

	mapiArg, ok := calVariantBSTR("MAPI")
	if !ok {
		return nil, false
	}
	ns := calDispatchResult(app, "GetNamespace", &mapiArg)
	calVariantClear(&mapiArg)
	if ns == 0 {
		return nil, false
	}
	defer comRelease(ns)

	folderArg := calVariantInt(9) // olFolderCalendar
	folder := calDispatchResult(ns, "GetDefaultFolder", &folderArg)
	if folder == 0 {
		return nil, false
	}
	defer comRelease(folder)

	calendarName := ""
	if !calPropertyString(folder, "Name", &calendarName) || calendarName == "" {
		calendarName = "Calendar"
	}
	var items uintptr
	defer func() {
		if items != 0 {
			comRelease(items)
		}
	}()
	items = calDispatchResult(folder, "Items", nil)
	if items == 0 {
		return nil, false
	}

	calPutBoolProperty(items, "IncludeRecurrences", true)
	sortArg, ok := calVariantBSTR("[Start]")
	if ok {
		calInvokeDispatch(items, "Sort", &sortArg, nil)
		calVariantClear(&sortArg)
	}

	localNow := time.Unix(int64(math.Floor(nowUtc)), 0).Local()
	startLocalT := time.Date(localNow.Year(), localNow.Month(), localNow.Day(), 0, 0, 0, 0, time.Local)
	endLocalT := startLocalT.AddDate(0, 0, spanDays)
	startLocal := calendarCivil{startLocalT.Year(), int(startLocalT.Month()), startLocalT.Day(), 0, 0, 0}
	endLocal := calendarCivil{endLocalT.Year(), int(endLocalT.Month()), endLocalT.Day(), 0, 0, 0}
	// shortcut: Outlook Restrict dates use the user's short date/time format, which Outlook normally accepts;
	// switch to a DASL query if a locale rejects it.
	filter := "[Start] >= '" + calOutlookDateText(startLocal) + "' AND [Start] < '" + calOutlookDateText(endLocal) + "'"
	filterArg, ok := calVariantBSTR(filter)
	if !ok {
		return nil, false
	}
	restricted := calDispatchResult(items, "Restrict", &filterArg)
	calVariantClear(&filterArg)
	if restricted == 0 {
		return nil, false
	}
	comRelease(items)
	items = restricted

	var count int32
	if !calPropertyLong(items, "Count", &count) || count <= 0 {
		// A successful empty calendar is still a working Outlook source.
		return nil, true
	}
	events := make([]calendarEvent, 0, min(int(count), 500))
	for i := int32(1); i <= count; i++ {
		indexArg := calVariantInt(i)
		item := calDispatchResult(items, "Item", &indexArg)
		if item == 0 {
			continue
		}
		if event, ok := calParseOutlookItem(item, calendarName); ok {
			events = append(events, event)
		}
		comRelease(item)
	}
	return events, true
}

// loadCalendarPlatform loads the next spanDays of events on the calling goroutine,
// pinning it to an OS thread for the WinRT/COM apartment lifetime.
func loadCalendarPlatform(nowUtc float64, spanDays int) calendarResult {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	roHr, _, _ := procCalRoInitialize.Call(1) // RO_INIT_MULTITHREADED
	roOK := !calFailed(roHr)
	comOK := false
	if !roOK && uint32(roHr) != 0x80010106 { // RPC_E_CHANGED_MODE
		comHr, _, _ := procCalCoInitializeEx.Call(0, 0)
		comOK = !calFailed(comHr)
	}
	defer procCalCoFreeUnusedLibrariesEx.Call(0, 0)
	defer func() {
		if comOK {
			procCalCoUninitialize.Call()
		}
		if roOK {
			procCalRoUninitialize.Call()
		}
	}()

	var result calendarResult
	if events, ok := loadWindowsAppointments(nowUtc, spanDays); ok {
		result.HasCalendar = true
		result.Source = "Windows appointments"
		result.Notice = "Nothing scheduled in the next 7 days"
		result.Events = events
		return result
	}
	if events, ok := loadOutlookAppointments(nowUtc, spanDays); ok {
		result.HasCalendar = true
		result.Source = "Outlook"
		result.Notice = "Nothing scheduled in the next 7 days"
		result.Events = events
		return result
	}
	result.Notice = "No calendar available. Add a calendar account in Windows Settings or install Outlook."
	return result
}
