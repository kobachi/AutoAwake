#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <strsafe.h>
#include <stdio.h>
#include <wchar.h>
#include "..\update_suppression.h"
#include "..\command_ipc.h"

static BOOL update_mock_enabled;
static int update_mock_calls;
static BOOL update_mock_failure;
static BOOL update_mock_rollback_failure;
static BOOL update_init_failure, update_recover_failure;
static int update_recover_calls, update_diagnostics;
static BOOL test_update_set(UpdateSuppression *state, BOOL enabled) {
	(void)state; ++update_mock_calls; if (update_mock_failure) { update_mock_failure = FALSE; state->rollback_failed = update_mock_rollback_failure; return FALSE; } update_mock_enabled = enabled; return TRUE;
}
static BOOL test_update_init(UpdateSuppression *state, HKEY root, const wchar_t *a, const wchar_t *b, const wchar_t *name) {
	(void)state; (void)root; (void)a; (void)b; (void)name; return !update_init_failure;
}
static BOOL test_update_recover(UpdateSuppression *state) { (void)state; ++update_recover_calls; return !update_recover_failure; }
static void WINAPI test_debug_output(LPCWSTR message) { (void)message; ++update_diagnostics; }
static BOOL test_update_close(UpdateSuppression *state) { return test_update_set(state, FALSE); }

static EXECUTION_STATE last_flags;
static int monitor_errors;
static const wchar_t *module_path = L"C:\\Program Files\\AutoAwake\\AutoAwakeCore.exe";
static BOOL module_path_failure;
static BOOL launch_failure;
static int launch_count;
static wchar_t launched_path[32768];
static BOOL mutex_failure;
static int power_creates, power_sets, power_clears;
static BOOL power_create_failure, power_set_failure, power_clear_failure;

static HANDLE WINAPI test_power_create(PREASON_CONTEXT reason)
{
	++power_creates;
	if (power_create_failure || reason->Version != POWER_REQUEST_CONTEXT_VERSION ||
		reason->Flags != POWER_REQUEST_CONTEXT_SIMPLE_STRING) return INVALID_HANDLE_VALUE;
	return CreateEventW(NULL, FALSE, FALSE, NULL);
}

static BOOL WINAPI test_power_set(HANDLE request, POWER_REQUEST_TYPE type)
{
	++power_sets;
	return request != NULL && type == PowerRequestDisplayRequired && !power_set_failure;
}

static BOOL WINAPI test_power_clear(HANDLE request, POWER_REQUEST_TYPE type)
{
	++power_clears;
	return request != NULL && type == PowerRequestDisplayRequired && !power_clear_failure;
}

static HANDLE WINAPI test_create_mutex(LPSECURITY_ATTRIBUTES attributes, BOOL owner, LPCWSTR name)
{
	HANDLE handle;
	(void)attributes;
	(void)owner;
	if (mutex_failure) {
		SetLastError(ERROR_ACCESS_DENIED);
		return NULL;
	}
	if (wcscmp(name, L"Local\\Kobachi.AutoAwake.Command.Startup") == 0) return CreateMutexW(NULL, FALSE, NULL);
	handle = CreateEventW(NULL, FALSE, FALSE, NULL);
	if (handle) SetLastError(ERROR_ALREADY_EXISTS);
	return handle;
}

static int WINAPI test_load_string(HINSTANCE instance, UINT id, LPWSTR buffer, int capacity)
{
	(void)instance;
	(void)id;
	return SUCCEEDED(StringCchCopyW(buffer, capacity, L"test")) ? 4 : 0;
}

static DWORD WINAPI test_module_filename(HMODULE module, LPWSTR path, DWORD size)
{
	(void)module;
	if (module_path_failure) return 0;
	if (FAILED(StringCchCopyW(path, size, module_path))) return size;
	return (DWORD)wcslen(path);
}

static HINSTANCE WINAPI test_shell_execute(HWND window, LPCWSTR operation, LPCWSTR file,
	LPCWSTR parameters, LPCWSTR directory, INT show)
{
	(void)window;
	(void)operation;
	(void)parameters;
	(void)directory;
	(void)show;
	++launch_count;
	if (FAILED(StringCchCopyW(launched_path, ARRAYSIZE(launched_path), file))) return (HINSTANCE)(INT_PTR)SE_ERR_OOM;
	return (HINSTANCE)(INT_PTR)(launch_failure ? SE_ERR_FNF : 33);
}

static BOOL command_instance_exists, command_open_denied, core_launch_failure, command_send_failure;
static int core_launch_count, command_send_count, command_wait_count;
static const wchar_t *test_command_line = L"test.exe";
static DWORD command_wait_timeout;
static AwakeCommand sent_command;
static wchar_t core_launch_path[32768], core_launch_arguments[32772];
static DWORD core_launch_flags;

static LPWSTR WINAPI test_get_command_line(void)
{
	return (LPWSTR)test_command_line;
}

static HANDLE WINAPI test_open_mutex(DWORD access, BOOL inherit, LPCWSTR name)
{
	(void)access; (void)inherit; (void)name;
	if (command_open_denied || !command_instance_exists) {
		SetLastError(command_open_denied ? ERROR_ACCESS_DENIED : ERROR_FILE_NOT_FOUND);
		return NULL;
	}
	return CreateEventW(NULL, FALSE, FALSE, NULL);
}

static BOOL WINAPI test_create_process(LPCWSTR path, LPWSTR arguments, LPSECURITY_ATTRIBUTES process_attributes,
	LPSECURITY_ATTRIBUTES thread_attributes, BOOL inherit, DWORD flags, LPVOID environment, LPCWSTR directory,
	LPSTARTUPINFOW startup, LPPROCESS_INFORMATION process)
{
	(void)process_attributes; (void)thread_attributes; (void)environment; (void)directory; (void)startup;
	++core_launch_count;
	lstrcpynW(core_launch_path, path, ARRAYSIZE(core_launch_path));
	lstrcpynW(core_launch_arguments, arguments, ARRAYSIZE(core_launch_arguments));
	core_launch_flags = flags;
	if (core_launch_failure || inherit) return FALSE;
	process->hProcess = CreateEventW(NULL, FALSE, FALSE, NULL);
	process->hThread = CreateEventW(NULL, FALSE, FALSE, NULL);
	return process->hProcess && process->hThread;
}

static BOOL test_command_send(const AwakeCommand *command)
{
	++command_send_count;
	sent_command = *command;
	return !command_send_failure;
}

static BOOL test_command_send_wait(const AwakeCommand *command, DWORD timeout)
{
	++command_wait_count;
	command_wait_timeout = timeout;
	sent_command = *command;
	return !command_send_failure;
}

/* Records a simulated sleep prevention request.
 * flags: Execution-state flags requested by the monitor.
 */
static EXECUTION_STATE WINAPI test_execution_state(EXECUTION_STATE flags)
{
	last_flags = flags;
	return flags;
}

/* Simulates a successful tray icon operation.
 * message: Requested notification-area operation, unused.
 * data: Tray icon data, unused.
 */
static int command_notifications;
static wchar_t command_notification_text[256];
static BOOL WINAPI test_notify_icon(DWORD message, PNOTIFYICONDATAW data)
{
	if (message == NIM_MODIFY && (data->uFlags & NIF_INFO)) {
		++command_notifications;
		lstrcpynW(command_notification_text, data->szInfo, ARRAYSIZE(command_notification_text));
	}
	return TRUE;
}

/* Counts simulated error dialogs without displaying them.
 * window: Dialog owner, unused.
 * message: Dialog text, unused.
 * title: Dialog title, unused.
 * type: Dialog style flags, unused.
 */
static int WINAPI test_message_box(HWND window, LPCWSTR message, LPCWSTR title, UINT type)
{
	(void)window;
	(void)message;
	(void)title;
	(void)type;
	++monitor_errors;
	return IDOK;
}

static UINT_PTR WINAPI test_set_timer(HWND window, UINT_PTR id, UINT interval, TIMERPROC callback);
static BOOL WINAPI test_kill_timer(HWND window, UINT_PTR id);
static DWORD WINAPI test_tick_count(void);
static BOOL WINAPI test_cursor_pos(LPPOINT point);
static BOOL WINAPI test_track_menu(HMENU menu, UINT flags, int x, int y, int reserved, HWND window, const RECT *rect);

#define SetTimer test_set_timer
#define KillTimer test_kill_timer
#define GetTickCount test_tick_count
#define GetCursorPos test_cursor_pos
#define TrackPopupMenu test_track_menu
#define update_init test_update_init
#define update_recover test_update_recover
#define update_set test_update_set
#define update_close test_update_close
#define OutputDebugStringW test_debug_output
#define SetThreadExecutionState test_execution_state
#define PowerCreateRequest test_power_create
#define PowerSetRequest test_power_set
#define PowerClearRequest test_power_clear
#define Shell_NotifyIconW test_notify_icon
#define MessageBoxW test_message_box
#define GetModuleFileNameW test_module_filename
#define ShellExecuteW test_shell_execute
#define CreateMutexW test_create_mutex
#define OpenMutexW test_open_mutex
#define CreateProcessW test_create_process
#define GetCommandLineW test_get_command_line
#define command_send test_command_send
#define command_send_wait test_command_send_wait
#define LoadStringW test_load_string
#include "..\main.c"
#undef update_init
#undef update_recover
#undef update_set
#undef update_close
#undef CreateMutexW
#undef OpenMutexW
#undef CreateProcessW
#undef GetCommandLineW
#undef command_send
#undef command_send_wait
#undef LoadStringW
#undef SetThreadExecutionState
#undef PowerCreateRequest
#undef PowerSetRequest
#undef PowerClearRequest
#undef Shell_NotifyIconW
#undef MessageBoxW
#undef GetModuleFileNameW
#undef ShellExecuteW
#undef SetTimer
#undef KillTimer
#undef GetTickCount
#undef GetCursorPos
#undef TrackPopupMenu

static DWORD fake_tick;
static UINT click_timer_interval;
static BOOL click_timer_failure;
static int menu_count;
static UINT menu_command;
static BOOL menu_layout_valid;
static POINT fake_cursor, menu_position;

static UINT_PTR WINAPI test_set_timer(HWND window, UINT_PTR id, UINT interval, TIMERPROC callback)
{
	if (id != ID_TRAY_CLICK_TIMER) return SetTimer(window, id, interval, callback);
	click_timer_interval = interval;
	return click_timer_failure ? 0 : id;
}

static BOOL WINAPI test_kill_timer(HWND window, UINT_PTR id)
{
	if (id == ID_TRAY_CLICK_TIMER) return TRUE;
	return KillTimer(window, id);
}

static DWORD WINAPI test_tick_count(void) { return fake_tick; }
static BOOL WINAPI test_cursor_pos(LPPOINT point) { *point = fake_cursor; return TRUE; }

static BOOL WINAPI test_track_menu(HMENU menu, UINT flags, int x, int y, int reserved, HWND window, const RECT *rect)
{
	MENUITEMINFOW item = { 0 };
	wchar_t label[64] = { 0 };
	(void)flags; (void)reserved; (void)window; (void)rect;
	menu_position.x = x; menu_position.y = y;
	++menu_count;
	item.cbSize = sizeof(item);
	item.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_STRING;
	item.dwTypeData = label;
	item.cch = ARRAYSIZE(label);
	menu_layout_valid = GetMenuItemCount(menu) == 9 &&
		GetMenuItemInfoW(menu, 6, TRUE, &item) && item.wID == ID_SETTINGS &&
		(item.fState & MFS_DEFAULT) && wcscmp(label, L"Settings") == 0;
	item.fMask = MIIM_FTYPE;
	menu_layout_valid = menu_layout_valid && GetMenuItemInfoW(menu, 7, TRUE, &item) &&
		(item.fType & MFT_SEPARATOR) && GetMenuItemID(menu, 0) == ID_BASELINE_AUTO &&
		GetMenuItemID(menu, 2) == ID_BASELINE_NO_SLEEP && GetMenuItemID(menu, 3) == ID_BASELINE_KEEP_DISPLAY &&
		GetMenuItemID(menu, 4) == ID_BASELINE_KEEP_UNLOCKED && GetMenuItemID(menu, 8) == ID_EXIT;
	return (BOOL)menu_command;
}

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); return 1; } } while (0)

/* Writes a UTF-16 test settings file.
 * path: Destination file path.
 * contents: Null-terminated contents, including any desired BOM.
 */
static BOOL write_settings(const wchar_t *path, const wchar_t *contents)
{
	HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	DWORD written;
	DWORD bytes = (DWORD)(wcslen(contents) * sizeof(wchar_t));
	BOOL ok;
	/* The test settings file could not be created or opened. */
	if (file == INVALID_HANDLE_VALUE) return FALSE;
	ok = WriteFile(file, contents, bytes, &written, NULL) && written == bytes;
	return CloseHandle(file) && ok;
}

/* Runs settings and monitoring tests, or acts as the short-lived child process.
 * argc: Argument count; more than one selects child mode.
 * argv: Argument values, unused.
 */
int main(int argc, char **argv)
{
	wchar_t directory[MAX_PATH], ini[MAX_PATH], child_path[MAX_PATH], executable[32768], contents[65536];
	AwakeSettings loaded = { 0 };
	AwakeSettings invalid = { 0 };
	STARTUPINFOW startup = { 0 };
	PROCESS_INFORMATION child = { 0 };
	wchar_t command[] = L"child.exe child";
	HANDLE file;
	HWND top_window, child_window;
	DWORD length, bytes;

	(void)argv;
	if (argc > 1) {
		/* An argument selects the short-lived child process used by the monitor test. */
		Sleep(3000);
		return 0;
	}
	lstrcpyW(strings[IDS_MENU_SETTINGS - IDS_TITLE], L"Settings");
	fake_tick = 100;
	fake_cursor.x = 10; fake_cursor.y = 20;
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDOWN);
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONUP);
	fake_cursor.x = 30; fake_cursor.y = 40;
	window_proc(NULL, WM_TRAY, ID_TRAY + 1, WM_LBUTTONDBLCLK);
	CHECK(tray_click_pending && click_timer_interval == GetDoubleClickTime());
	CHECK(launch_count == 0 && menu_count == 0 && monitor_errors == 0);
	fake_tick += click_timer_interval - 1;
	window_proc(NULL, WM_TIMER, ID_TRAY_CLICK_TIMER, 0);
	CHECK(menu_count == 0 && tray_click_pending);
	++fake_tick;
	window_proc(NULL, WM_TIMER, ID_TRAY_CLICK_TIMER, 0);
	CHECK(menu_count == 1 && menu_layout_valid && !tray_click_pending);
	CHECK(menu_position.x == 10 && menu_position.y == 20);
	window_proc(NULL, WM_TIMER, ID_TRAY_CLICK_TIMER, 0);
	CHECK(menu_count == 1);

	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDOWN);
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONUP);
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDBLCLK);
	CHECK(launch_count == 1 && monitor_errors == 0);
	CHECK(wcscmp(launched_path, L"C:\\Program Files\\AutoAwake\\AutoAwakeSettings.exe") == 0);
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONUP);
	fake_tick += click_timer_interval;
	window_proc(NULL, WM_TIMER, ID_TRAY_CLICK_TIMER, 0);
	CHECK(menu_count == 1 && !tray_click_pending);
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDOWN);
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONUP);
	menu_command = ID_SETTINGS;
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_RBUTTONUP);
	CHECK(menu_count == 2 && menu_layout_valid && launch_count == 2 && !tray_click_pending);
	CHECK(menu_position.x == 30 && menu_position.y == 40);
	window_proc(NULL, WM_TIMER, ID_TRAY_CLICK_TIMER, 0);
	CHECK(menu_count == 2);
	menu_command = 0;
	click_timer_failure = TRUE;
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONUP);
	CHECK(!tray_click_pending && monitor_errors == 1);
	click_timer_failure = FALSE;
	monitor_errors = 0;
	launch_count = 1;
	launch_failure = TRUE;
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDBLCLK);
	CHECK(launch_count == 2 && monitor_errors == 1);
	launch_failure = FALSE;
	module_path_failure = TRUE;
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDBLCLK);
	CHECK(launch_count == 2 && monitor_errors == 2);
	module_path_failure = FALSE;
	module_path = L"AutoAwakeCore.exe";
	window_proc(NULL, WM_TRAY, ID_TRAY, WM_LBUTTONDBLCLK);
	CHECK(launch_count == 2 && monitor_errors == 3);
	monitor_errors = 0;
	module_path = L"C:\\Program Files\\AutoAwake\\AutoAwakeCore.exe";
	CHECK(WinMain(NULL, NULL, NULL, 0) == 0);
	CHECK(launch_count == 3 && monitor_errors == 0);
	CHECK(wcscmp(launched_path, L"C:\\Program Files\\AutoAwake\\AutoAwakeSettings.exe") == 0);
	launch_failure = TRUE;
	CHECK(WinMain(NULL, NULL, NULL, 0) == 1);
	CHECK(launch_count == 4 && monitor_errors == 1);
	launch_failure = FALSE;
	mutex_failure = TRUE;
	CHECK(WinMain(NULL, NULL, NULL, 0) == 1);
	CHECK(launch_count == 4 && monitor_errors == 2);
	mutex_failure = FALSE;
	monitor_errors = 0;
	{
		AwakeCommand request = { 3, 1 };
		command_instance_exists = TRUE;
		CHECK(dispatch_command(&request));
		CHECK(core_launch_count == 0 && command_send_count == 1 && command_wait_count == 0);
		CHECK(sent_command.mode == 3 && sent_command.silent == 1);
		command_instance_exists = FALSE;
		CHECK(dispatch_command(&request));
		CHECK(core_launch_count == 1 && command_send_count == 1 && command_wait_count == 1);
		CHECK(wcscmp(core_launch_path, module_path) == 0);
		CHECK(wcscmp(core_launch_arguments, L"\"C:\\Program Files\\AutoAwake\\AutoAwakeCore.exe\"") == 0);
		CHECK(core_launch_flags == DETACHED_PROCESS && command_wait_timeout == 30000);
		command_open_denied = TRUE;
		CHECK(!dispatch_command(&request) && core_launch_count == 1 && command_wait_count == 1);
		command_open_denied = FALSE;
		core_launch_failure = TRUE;
		CHECK(!dispatch_command(&request) && core_launch_count == 2 && command_wait_count == 1);
		core_launch_failure = FALSE;
		command_send_failure = TRUE;
		CHECK(!dispatch_command(&request) && core_launch_count == 3 && command_wait_count == 2);
		command_send_failure = FALSE;
		request.mode = 0;
		request.silent = 0;
		CHECK(dispatch_command(&request) && sent_command.mode == 0 && sent_command.silent == 0);
		command_instance_exists = TRUE;
		test_command_line = L"test.exe /mode=KeepDisplay /silent";
		CHECK(WinMain(NULL, NULL, NULL, 0) == 0 && sent_command.mode == 3 && sent_command.silent == 1);
		CHECK(core_launch_count == 4 && command_send_count == 2 && launch_count == 4);
		test_command_line = L"test.exe /mode=NoSleep /silent /bad";
		CHECK(WinMain(NULL, NULL, NULL, 0) == 0 && sent_command.mode == 0 && sent_command.silent == 0);
		CHECK(core_launch_count == 4 && command_send_count == 3 && launch_count == 4);
		command_instance_exists = FALSE;
		test_command_line = L"test.exe /mode=auto";
		CHECK(WinMain(NULL, NULL, NULL, 0) == 0 && sent_command.mode == 1 && sent_command.silent == 0);
		CHECK(core_launch_count == 5 && command_wait_count == 4 && launch_count == 4);
		test_command_line = L"test.exe";
	}
	CHECK(GetCurrentDirectoryW(ARRAYSIZE(directory), directory) != 0);
	CHECK(GetTempFileNameW(directory, L"awk", 0, ini) != 0);
	CHECK(DeleteFileW(ini));
	CHECK(settings_load_file(ini, &loaded) == SETTINGS_OK);
	CHECK(loaded.interval_seconds == 30 && loaded.cpu_usage_enabled && loaded.cpu_usage_threshold == 80);
	CHECK(loaded.cpu_usage_action == CPU_USAGE_KEEP_SYSTEM_AWAKE && loaded.application_count == 0 && loaded.suppress_windows_update);
	settings_free(&loaded);
	file = CreateFileW(ini, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	CHECK(file != INVALID_HANDLE_VALUE);
	CHECK(ReadFile(file, contents, sizeof(contents) - sizeof(wchar_t), &bytes, NULL));
	CHECK(CloseHandle(file));
	CHECK(bytes % sizeof(wchar_t) == 0);
	contents[bytes / sizeof(wchar_t)] = L'\0';
	CHECK(wcscmp(contents, L"\xFEFF[General]\r\nInterval=30\r\nCpuUsageEnabled=1\r\nCpuUsageThreshold=80\r\nCpuUsageAction=NoSleep\r\nSuppressWindowsUpdate=1\r\n") == 0);
	length = GetModuleFileNameW(NULL, executable, ARRAYSIZE(executable));
	CHECK(length > 0 && length < ARRAYSIZE(executable));
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents),
		L"\xFEFF[General]\r\nCpuUsageAction=keepunlocked\r\n[App]\r\nPath=%s\r\nAction=KEEPUNLOCKED\r\n", executable)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &loaded) == SETTINGS_OK);
	CHECK(loaded.cpu_usage_action == CPU_USAGE_KEEP_UNLOCKED && loaded.application_count == 1);
	CHECK(loaded.applications[0].action == APPLICATION_KEEP_UNLOCKED);
	settings_free(&loaded);
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents),
		L"\xFEFF[General]\r\nCpuUsageEnabled=0\r\n[First]\r\nPath=%s\r\nAction=keepdisplay\r\nVisibleWindowOnly=1\r\n[Second]\r\nPath=%s\r\nAction=NoSleep\r\n", executable, executable)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &loaded) == SETTINGS_OK);
	CHECK(!loaded.cpu_usage_enabled && loaded.application_count == 2);
	CHECK(loaded.applications[0].action == APPLICATION_KEEP_DISPLAY_AWAKE && loaded.applications[0].visible_window_only);
	CHECK(loaded.applications[1].action == APPLICATION_KEEP_SYSTEM_AWAKE && !loaded.applications[1].visible_window_only);
	CHECK(CompareStringOrdinal(loaded.applications[0].path, -1, executable, -1, TRUE) == CSTR_EQUAL);

	settings = loaded;
	top_window = CreateWindowExW(0, L"STATIC", L"Awake test", WS_OVERLAPPEDWINDOW,
		0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
	CHECK(top_window != NULL);
	child_window = CreateWindowExW(0, L"STATIC", L"child", WS_CHILD | WS_VISIBLE,
		0, 0, 10, 10, top_window, NULL, GetModuleHandleW(NULL), NULL);
	CHECK(child_window != NULL);
	CHECK(scan_applications(NULL));
	CHECK(application_no_sleep && !application_keep_display && update_mock_enabled);
	settings.suppress_windows_update = FALSE;
	CHECK(update_prevention(NULL) && !update_mock_enabled);
	settings.suppress_windows_update = TRUE;
	CHECK(update_prevention(NULL) && update_mock_enabled);
	ShowWindow(top_window, SW_SHOWNOACTIVATE);
	CHECK(IsWindowVisible(top_window));
	CHECK(scan_applications(NULL));
	CHECK(application_no_sleep && application_keep_display);
	CHECK((last_flags & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == ES_SYSTEM_REQUIRED);
	ShowWindow(top_window, SW_MINIMIZE);
	CHECK(IsWindowVisible(top_window));
	CHECK(scan_applications(NULL) && application_keep_display);
	ShowWindow(top_window, SW_HIDE);
	CHECK(scan_applications(NULL) && !application_keep_display && application_no_sleep);
	settings.applications[1].visible_window_only = TRUE;
	CHECK(scan_applications(NULL) && !active);
	ShowWindow(top_window, SW_SHOWNOACTIVATE);
	settings.applications[1].action = APPLICATION_KEEP_DISPLAY_AWAKE;
	CHECK(scan_applications(NULL));
	CHECK(!application_no_sleep && application_keep_display);
	CHECK((last_flags & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED));
	settings.applications[1].action = APPLICATION_KEEP_UNLOCKED;
	CHECK(scan_applications(NULL) && application_keep_unlocked && application_keep_display && !display_request);
	settings.applications[0].action = APPLICATION_KEEP_UNLOCKED;
	CHECK(scan_applications(NULL) && application_keep_unlocked && !application_keep_display && display_request);
	settings.applications[1].action = APPLICATION_KEEP_SYSTEM_AWAKE;
	CHECK(scan_applications(NULL) && application_no_sleep && !display_request);
	settings.applications[0].action = APPLICATION_KEEP_DISPLAY_AWAKE;
	settings.applications[1].action = APPLICATION_KEEP_DISPLAY_AWAKE;
	CHECK(scan_applications(NULL) && !application_keep_unlocked && application_keep_display);
	power_creates = power_sets = power_clears = 0;
	settings.cpu_usage_enabled = TRUE;
	settings.cpu_usage_threshold = 80;
	settings.cpu_usage_action = CPU_USAGE_KEEP_SYSTEM_AWAKE;
	have_sample = TRUE;
	last_cpu_usage = 80;
	CHECK(update_prevention(NULL));
	CHECK((last_flags & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == ES_SYSTEM_REQUIRED);
	last_cpu_usage = 79;
	CHECK(update_prevention(NULL));
	CHECK((last_flags & ES_DISPLAY_REQUIRED) != 0);
	CHECK(DestroyWindow(top_window));
	CHECK(scan_applications(NULL) && !active);
	settings_free(&settings);
	CHECK(scan_applications(NULL));
	CHECK((last_flags & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == 0);
	CHECK(!active && monitor_errors == 0);

	settings.cpu_usage_enabled = TRUE;
	settings.cpu_usage_threshold = 80;
	settings.cpu_usage_action = CPU_USAGE_KEEP_UNLOCKED;
	have_sample = TRUE;
	last_cpu_usage = 80;
	CHECK(update_prevention(NULL));
	CHECK(active && display_request && power_creates == 1 && power_sets == 1);
	CHECK((last_flags & ES_SYSTEM_REQUIRED) != 0);
	CHECK(update_prevention(NULL) && power_creates == 1 && power_sets == 1);
	application_keep_display = TRUE;
	CHECK(update_prevention(NULL));
	CHECK(!display_request && power_clears == 1 && (last_flags & ES_DISPLAY_REQUIRED));
	application_keep_display = FALSE;
	CHECK(update_prevention(NULL) && display_request && power_creates == 2);
	application_no_sleep = TRUE;
	CHECK(update_prevention(NULL) && !display_request && power_clears == 2);
	CHECK((last_flags & (ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)) == ES_SYSTEM_REQUIRED);
	application_no_sleep = FALSE;
	CHECK(update_prevention(NULL) && display_request && power_creates == 3);
	window_proc(NULL, WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC, 0);
	CHECK(display_request && power_creates == 4 && power_clears == 2);
	last_cpu_usage = 79;
	CHECK(update_prevention(NULL) && !active && !display_request && power_clears == 3);
	power_create_failure = TRUE;
	last_cpu_usage = 80;
	CHECK(!update_prevention(NULL) && !active && !display_request && monitor_errors == 1);
	CHECK(last_flags == ES_CONTINUOUS);
	power_create_failure = FALSE;
	power_set_failure = TRUE;
	have_sample = TRUE;
	CHECK(!update_prevention(NULL) && !active && !display_request && monitor_errors == 2);
	CHECK(last_flags == ES_CONTINUOUS);
	power_set_failure = FALSE;
	have_sample = TRUE;
	CHECK(update_prevention(NULL) && display_request);
	power_clear_failure = TRUE;
	last_cpu_usage = 79;
	CHECK(!update_prevention(NULL) && !active && !display_request && monitor_errors == 3);
	power_clear_failure = FALSE;
	monitor_errors = 0;
	settings.cpu_usage_enabled = FALSE;
	have_sample = FALSE;

	CHECK(GetTempFileNameW(directory, L"awp", 0, child_path) != 0);
	CHECK(CopyFileW(executable, child_path, FALSE));
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents),
		L"\xFEFF[General]\r\nCpuUsageEnabled=0\r\n[Child]\r\nPath=%s\r\nAction=KeepDisplay\r\nVisibleWindowOnly=1\r\n", child_path)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &settings) == SETTINGS_OK);
	CHECK(scan_applications(NULL) && !active);
	top_window = CreateWindowExW(0, L"STATIC", L"Awake test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
		0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
	CHECK(top_window != NULL && IsWindowVisible(top_window));
	startup.cb = sizeof(startup);
	CHECK(CreateProcessW(child_path, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &child));
	CHECK(scan_applications(NULL) && !active);
	settings.applications[0].visible_window_only = FALSE;
	CHECK(scan_applications(NULL) && active && application_keep_display);
	CHECK(DestroyWindow(top_window));
	CHECK(WaitForSingleObject(child.hProcess, 10000) == WAIT_OBJECT_0);
	CloseHandle(child.hThread);
	CloseHandle(child.hProcess);
	CHECK(scan_applications(NULL) && !active);
	CHECK(write_settings(ini, L"\xFEFF[General]\r\n[Bad]\r\nPath=relative.exe\r\nAction=NoSleep\r\n"));
	CHECK(settings_load_file(ini, &settings) == SETTINGS_INVALID_APPLICATION_PATH);
	CHECK(settings.application_count == 1 && CompareStringOrdinal(settings.applications[0].path, -1, child_path, -1, TRUE) == CSTR_EQUAL);
	settings_free(&settings);
	CHECK(DeleteFileW(child_path));

	CHECK(write_settings(ini, L"\xFEFF[General]\r\n[Bad]\r\nPath=relative.exe\r\nAction=NoSleep\r\n"));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_INVALID_APPLICATION_PATH);
	CHECK(invalid.applications == NULL && invalid.application_count == 0);
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents), L"\xFEFF[General]\r\n[Bad]\r\nPath=%s\r\nAction=unknown\r\n", executable)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_INVALID_APPLICATION_ACTION);
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents), L"\xFEFF[General]\r\n[Bad]\r\nPath=%s\r\nAction=NoSleep\r\nVisibleWindowOnly=2\r\n", executable)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_INVALID_APPLICATION_VISIBLE_WINDOW);
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents), L"\xFEFF[General]\r\n[Bad]\r\nPath=%s\r\nAction=NoSleep\r\nVisibleWindowOnly=\r\n", executable)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_INVALID_APPLICATION_VISIBLE_WINDOW);
	CHECK(SUCCEEDED(StringCchPrintfW(contents, ARRAYSIZE(contents), L"\xFEFF[General]\r\n[App]\r\nPath=%s\r\nAction=NoSleep\r\nVisibleWindowOnly=0\r\n", executable)));
	CHECK(write_settings(ini, contents));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_OK);
	CHECK(invalid.application_count == 1 && !invalid.applications[0].visible_window_only);
	settings_free(&invalid);
	CHECK(write_settings(ini, L"\xFEFF[General]\r\nCpuUsageEnabled=0\r\n[Settings]\r\nWindowX=-100\r\nWindowY=50\r\nWindowWidth=800\r\nWindowHeight=600\r\n"));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_OK);
	CHECK(invalid.application_count == 0 && !invalid.cpu_usage_enabled);
	settings_free(&invalid);
	CHECK(write_settings(ini, L"\xFEFF[General]\r\nEnabled=0\r\n"));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_OK);
	CHECK(invalid.cpu_usage_enabled);
	settings_free(&invalid);
	CHECK(settings_directory(contents, ARRAYSIZE(contents)));
	CHECK(wcslen(contents) >= wcslen(L"\\AutoAwake"));
	CHECK(wcscmp(contents + wcslen(contents) - wcslen(L"\\AutoAwake"), L"\\AutoAwake") == 0);
	CHECK(write_settings(ini, L"\xFEFF[General]\r\nSuppressWindowsUpdate=0\r\n"));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_OK && !invalid.suppress_windows_update);
	settings_free(&invalid);
	CHECK(write_settings(ini, L"\xFEFF[General]\r\nSuppressWindowsUpdate=2\r\n"));
	CHECK(settings_load_file(ini, &invalid) == SETTINGS_INVALID_SUPPRESS_WINDOWS_UPDATE);
	update_init_failure = TRUE;
	initialize_update_suppression();
	CHECK(update_diagnostics == 1 && update_recover_calls == 0 && monitor_errors == 0);
	update_init_failure = FALSE;
	update_recover_failure = TRUE;
	initialize_update_suppression();
	CHECK(update_diagnostics == 2 && update_recover_calls == 1 && monitor_errors == 0);
	update_recover_failure = FALSE;
	update_mock_enabled = TRUE;
	update_mock_failure = TRUE;
	window_proc(NULL, WM_ENDSESSION, TRUE, 0);
	CHECK(update_mock_enabled && monitor_errors == 0 && update_diagnostics == 3);
	window_proc(NULL, WM_ENDSESSION, TRUE, 0);
	CHECK(!update_mock_enabled);
	update_mock_failure = TRUE;
	window_proc(NULL, WM_DESTROY, 0, 0);
	CHECK(monitor_errors == 0 && update_diagnostics == 4);
	settings.suppress_windows_update = TRUE;
	update_mock_failure = TRUE;
	update_mock_rollback_failure = TRUE;
	CHECK(set_prevention(NULL, TRUE, CPU_USAGE_KEEP_SYSTEM_AWAKE));
	CHECK(active && (last_flags & ES_SYSTEM_REQUIRED) && monitor_errors == 0 && update_diagnostics == 5);
	CHECK(set_prevention(NULL, TRUE, CPU_USAGE_KEEP_SYSTEM_AWAKE) && update_mock_enabled);
	update_mock_failure = TRUE;
	CHECK(set_prevention(NULL, FALSE, CPU_USAGE_KEEP_SYSTEM_AWAKE));
	CHECK(!active && last_flags == ES_CONTINUOUS && monitor_errors == 0 && update_diagnostics == 6);
	CHECK(set_prevention(NULL, FALSE, CPU_USAGE_KEEP_SYSTEM_AWAKE) && !update_mock_enabled);
	CHECK(DeleteFileW(ini));
	{
		AwakeCommand request = { 2, 0 };
		lstrcpyW(strings[IDS_COMMAND_INVALID - IDS_TITLE], L"invalid command");
		lstrcpyW(strings[IDS_COMMAND_MODE - IDS_TITLE], L"selected %1!s! (mode)");
		lstrcpyW(strings[IDS_MENU_NO_SLEEP - IDS_TITLE], L"no sleep");
		command_notifications = 0;
		CHECK(apply_command(NULL, &request) && baseline_enabled && baseline_action == CPU_USAGE_KEEP_SYSTEM_AWAKE);
		CHECK(command_notifications == 1 && wcscmp(command_notification_text, L"selected no sleep (mode)") == 0);
		CHECK(apply_command(NULL, &request) && command_notifications == 2);
		request.silent = 1;
		CHECK(apply_command(NULL, &request) && command_notifications == 2);
		request.mode = 0;
		CHECK(apply_command(NULL, &request) && command_notifications == 3);
		CHECK(baseline_enabled && baseline_action == CPU_USAGE_KEEP_SYSTEM_AWAKE);
		CHECK(wcscmp(command_notification_text, L"invalid command") == 0);
		request.mode = 1;
		CHECK(apply_command(NULL, &request) && !baseline_enabled && command_notifications == 3);
	}
	{
		Hotkey hotkey = { 0 };
		CHECK(settings_parse_hotkey(L"Ctrl+Alt+F9", &hotkey) && hotkey.modifiers == (MOD_CONTROL | MOD_ALT) && hotkey.virtual_key == VK_F9);
		CHECK(settings_parse_hotkey(L" shift + win + a ", &hotkey) && hotkey.modifiers == (MOD_SHIFT | MOD_WIN) && hotkey.virtual_key == 'A');
		CHECK(settings_parse_hotkey(L"Ctrl+Num5", &hotkey) && hotkey.virtual_key == VK_NUMPAD5);
		CHECK(settings_parse_hotkey(L"Ctrl+PageDown", &hotkey) && hotkey.virtual_key == VK_NEXT);
		CHECK(!settings_parse_hotkey(L"F9", &hotkey));
		CHECK(!settings_parse_hotkey(L"Ctrl", &hotkey));
		CHECK(!settings_parse_hotkey(L"Ctrl+Ctrl+A", &hotkey));
		CHECK(!settings_parse_hotkey(L"Ctrl+A+B", &hotkey));
		CHECK(!settings_parse_hotkey(L"Ctrl+F25", &hotkey));
		CHECK(!settings_parse_hotkey(L"Ctrl+Foo", &hotkey));
		CHECK(!settings_parse_hotkey(L"Ctrl+", &hotkey));
		CHECK(!settings_parse_hotkey(L"", &hotkey));
	}
	puts("settings and monitor tests passed");
	return 0;
}
