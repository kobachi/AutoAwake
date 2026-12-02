#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <strsafe.h>
#include "..\command_ipc.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s (error %lu)\n", __LINE__, #x, GetLastError()); return 1; } } while (0)

static CommandServer server;
static volatile LONG received_count;
static AwakeCommand received_commands[8];
static volatile LONG stop_server;
static volatile LONG server_error;

/* Drives the test pipe server until asked to stop.
 * unused: Thread parameter, unused.
 */
static DWORD WINAPI serve(void *unused)
{
	(void)unused;
	while (!InterlockedCompareExchange(&stop_server, 0, 0)) {
		DWORD result = WaitForSingleObject(server.event, 50);
		if (result == WAIT_OBJECT_0) {
			AwakeCommand command;
			BOOL received;
			if (!command_server_step(&server, &command, &received)) break;
			if (received) {
				LONG index = InterlockedCompareExchange(&received_count, 0, 0);
				if (index >= ARRAYSIZE(received_commands)) break;
				received_commands[index] = command;
				InterlockedIncrement(&received_count);
				if (!command_server_reply(&server)) break;
			}
		} else if (result != WAIT_TIMEOUT) break;
		if (!command_server_timeout(&server)) break;
	}
	if (!InterlockedCompareExchange(&stop_server, 0, 0)) InterlockedExchange(&server_error, 1);
	return 0;
}

/* Creates the test pipe after a delay to exercise client startup waiting. */
static DWORD WINAPI serve_delayed(void *unused)
{
	Sleep(500);
	if (!command_server_start(&server)) {
		InterlockedExchange(&server_error, 1);
		return 1;
	}
	return serve(unused);
}

/* Runs command and pipe tests, or sends a request as a child process.
 * argc: Argument count; more than one selects child mode.
 * argv: Argument values, unused.
 */
int main(int argc, char **argv)
{
	wchar_t *valid[] = { L"AutoAwakeCore.exe", L"/MoDe=keepDISPLAY", L"/SILENT" };
	wchar_t *auto_mode[] = { L"exe", L"/mode=AUTO" };
	wchar_t *no_sleep[] = { L"exe", L"/mode=nosleep" };
	wchar_t *unlocked[] = { L"exe", L"/mode=KeepUnlocked" };
	wchar_t *missing[] = { L"exe", L"/silent" };
	wchar_t *unknown[] = { L"exe", L"/mode=auto", L"/silent", L"/bad" };
	wchar_t *duplicate[] = { L"exe", L"/mode=auto", L"/mode=NoSleep" };
	wchar_t *duplicate_silent[] = { L"exe", L"/mode=auto", L"/silent", L"/silent" };
	wchar_t *bad_value[] = { L"exe", L"/mode=" };
	AwakeCommand command = { 99, 99 };
	HANDLE thread, stalled, denied;
	wchar_t name[128], suffix[32], executable[32768], child_command[32780];
	wchar_t temp_directory[MAX_PATH], copied_executable[MAX_PATH];
	DWORD session, exit_code;
	STARTUPINFOW startup = { 0 };
	PROCESS_INFORMATION child = { 0 };
	int i;
	if (argc > 1) {
		(void)argv;
		command.mode = 2;
		command.silent = 1;
		return command_send(&command) ? 0 : 1;
	}
	CHECK(SUCCEEDED(StringCchPrintfW(suffix, ARRAYSIZE(suffix), L"%lu", GetCurrentProcessId())));
	CHECK(SetEnvironmentVariableW(L"AUTOAWAKE_TEST_PIPE", suffix));
	CHECK(command_parse(3, valid, &command) && command.mode == 3 && command.silent == 1);
	CHECK(command_parse(2, auto_mode, &command) && command.mode == 1 && command.silent == 0);
	CHECK(command_parse(2, no_sleep, &command) && command.mode == 2);
	CHECK(command_parse(2, unlocked, &command) && command.mode == 4);
	CHECK(!command_parse(2, missing, &command));
	CHECK(!command_parse(4, unknown, &command));
	CHECK(!command_parse(3, duplicate, &command));
	CHECK(!command_parse(4, duplicate_silent, &command));
	CHECK(!command_parse(2, bad_value, &command));
	CHECK(command_server_start(&server));
	CHECK(ProcessIdToSessionId(GetCurrentProcessId(), &session));
	CHECK(SUCCEEDED(StringCchPrintfW(name, ARRAYSIZE(name), L"\\\\.\\pipe\\Kobachi.AutoAwake.Test.%lu.%lu", session, GetCurrentProcessId())));
	denied = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_MESSAGE, 1, 0, 0, 0, NULL);
	CHECK(denied == INVALID_HANDLE_VALUE);
	denied = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
	CHECK(denied == INVALID_HANDLE_VALUE && GetLastError() == ERROR_ACCESS_DENIED);
	thread = CreateThread(NULL, 0, serve, NULL, 0, NULL);
	CHECK(thread != NULL);
	for (i = 0; i < 6; ++i) {
		command.mode = i < 4 ? (DWORD)i + 1 : 0;
		command.silent = i == 4 ? 1 : (DWORD)(i % 2);
		CHECK(command_send(&command));
		CHECK(InterlockedCompareExchange(&received_count, 0, 0) == i + 1);
		CHECK(received_commands[i].mode == command.mode);
		CHECK(received_commands[i].silent == (command.mode ? command.silent : 0));
	}
	CHECK(GetModuleFileNameW(NULL, executable, ARRAYSIZE(executable)) > 0);
	CHECK(GetTempPathW(ARRAYSIZE(temp_directory), temp_directory) > 0);
	CHECK(GetTempFileNameW(temp_directory, L"awc", 0, copied_executable) != 0);
	CHECK(CopyFileW(executable, copied_executable, FALSE));
	CHECK(SUCCEEDED(StringCchPrintfW(child_command, ARRAYSIZE(child_command), L"\"%s\" child", copied_executable)));
	startup.cb = sizeof(startup);
	CHECK(CreateProcessW(copied_executable, child_command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &child));
	CHECK(WaitForSingleObject(child.hProcess, 10000) == WAIT_OBJECT_0);
	CHECK(GetExitCodeProcess(child.hProcess, &exit_code) && exit_code == 1);
	CloseHandle(child.hThread);
	CloseHandle(child.hProcess);
	CHECK(DeleteFileW(copied_executable));
	CHECK(InterlockedCompareExchange(&received_count, 0, 0) == 6);
	CHECK(SUCCEEDED(StringCchPrintfW(child_command, ARRAYSIZE(child_command), L"\"%s\" child", executable)));
	CHECK(CreateProcessW(executable, child_command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &startup, &child));
	CHECK(WaitForSingleObject(child.hProcess, 10000) == WAIT_OBJECT_0);
	CHECK(GetExitCodeProcess(child.hProcess, &exit_code) && exit_code == 0);
	CloseHandle(child.hThread);
	CloseHandle(child.hProcess);
	CHECK(InterlockedCompareExchange(&received_count, 0, 0) == 7);
	CHECK(received_commands[6].mode == 2 && received_commands[6].silent == 1);
	Sleep(100);
	stalled = CreateFileW(name, FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | SYNCHRONIZE,
		0, NULL, OPEN_EXISTING, 0, NULL);
	CHECK(stalled != INVALID_HANDLE_VALUE);
	Sleep(6500);
	command.mode = 4;
	command.silent = 0;
	CHECK(command_send(&command));
	CHECK(InterlockedCompareExchange(&received_count, 0, 0) == 8);
	CHECK(received_commands[7].mode == 4 && received_commands[7].silent == 0);
	CloseHandle(stalled);
	InterlockedExchange(&stop_server, 1);
	CHECK(WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0);
	CHECK(!server_error);
	CloseHandle(thread);
	command_server_close(&server);
	InterlockedExchange(&stop_server, 0);
	InterlockedExchange(&received_count, 0);
	CHECK(!command_send_wait(&command, 100));
	thread = CreateThread(NULL, 0, serve_delayed, NULL, 0, NULL);
	CHECK(thread != NULL);
	CHECK(command_send_wait(&command, 3000));
	CHECK(InterlockedCompareExchange(&received_count, 0, 0) == 1);
	CHECK(received_commands[0].mode == 4 && received_commands[0].silent == 0);
	InterlockedExchange(&stop_server, 1);
	CHECK(WaitForSingleObject(thread, 3000) == WAIT_OBJECT_0 && !server_error);
	CloseHandle(thread);
	command_server_close(&server);
	puts("command IPC tests passed");
	return 0;
}
