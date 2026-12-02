#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sddl.h>
#include <strsafe.h>
#include <wchar.h>
#include "command_ipc.h"

#define COMMAND_TIMEOUT_MS 5000
#define SERVER_CONNECTING 1
#define SERVER_READING 2
#define SERVER_WRITING 3
#define SERVER_CONNECTED 4
#define SERVER_REPLY 5
#define SERVER_ACKNOWLEDGING 6

/* Parses the complete argument list; leaves command unchanged on invalid input.
 * argc: Number of arguments, including the executable name.
 * argv: Unicode argument list.
 * command: Receives the validated mode and notification flag.
 */
BOOL command_parse(int argc, wchar_t **argv, AwakeCommand *command)
{
	int i;
	BOOL have_mode = FALSE, have_silent = FALSE;
	AwakeCommand parsed = { 0, 0 };
	for (i = 1; i < argc; ++i) {
		if (_wcsnicmp(argv[i], L"/mode=", 6) == 0 && !have_mode) {
			const wchar_t *value = argv[i] + 6;
			have_mode = TRUE;
			if (_wcsicmp(value, L"auto") == 0) parsed.mode = 1;
			else if (_wcsicmp(value, L"NoSleep") == 0) parsed.mode = 2;
			else if (_wcsicmp(value, L"KeepDisplay") == 0) parsed.mode = 3;
			else if (_wcsicmp(value, L"KeepUnlocked") == 0) parsed.mode = 4;
			else return FALSE;
		} else if (_wcsicmp(argv[i], L"/silent") == 0 && !have_silent) {
			have_silent = TRUE;
			parsed.silent = 1;
		} else return FALSE;
	}
	if (!have_mode) return FALSE;
	*command = parsed;
	return TRUE;
}

/* Constructs the pipe name for the current Windows session.
 * name: Buffer receiving the name.
 * capacity: Buffer size in wide characters, including the terminator.
 */
static BOOL pipe_name(wchar_t *name, size_t capacity)
{
	DWORD session;
	if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return FALSE;
#ifdef COMMAND_IPC_TEST
	{
		wchar_t suffix[32];
		DWORD length = GetEnvironmentVariableW(L"AUTOAWAKE_TEST_PIPE", suffix, ARRAYSIZE(suffix));
		return length && length < ARRAYSIZE(suffix) &&
			SUCCEEDED(StringCchPrintfW(name, capacity, L"\\\\.\\pipe\\Kobachi.AutoAwake.Test.%lu.%s", session, suffix));
	}
#else
	return SUCCEEDED(StringCchPrintfW(name, capacity, L"\\\\.\\pipe\\Kobachi.AutoAwake.Command.%lu", session));
#endif
}

/* Builds pipe security attributes restricted to the current logon session.
 * attributes: Receives attributes referring to the allocated descriptor.
 * descriptor: Receives the descriptor; the caller must release it with LocalFree.
 * The access mask omits FILE_CREATE_PIPE_INSTANCE, which aliases FILE_APPEND_DATA.
 */
static BOOL pipe_security(SECURITY_ATTRIBUTES *attributes, PSECURITY_DESCRIPTOR *descriptor)
{
	HANDLE token = NULL;
	TOKEN_GROUPS *groups = NULL;
	DWORD size = 0, i;
	LPWSTR sid = NULL;
	wchar_t sddl[512];
	BOOL ok = FALSE;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) goto done;
	GetTokenInformation(token, TokenGroups, NULL, 0, &size);
	if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) goto done;
	groups = (TOKEN_GROUPS *)HeapAlloc(GetProcessHeap(), 0, size);
	if (!groups || !GetTokenInformation(token, TokenGroups, groups, size, &size)) goto done;
	for (i = 0; i < groups->GroupCount; ++i) {
		if ((groups->Groups[i].Attributes & SE_GROUP_LOGON_ID) == SE_GROUP_LOGON_ID) {
			if (!ConvertSidToStringSidW(groups->Groups[i].Sid, &sid)) goto done;
			break;
		}
	}
	if (!sid || FAILED(StringCchPrintfW(sddl, ARRAYSIZE(sddl), L"D:P(A;;0x00120183;;;%s)S:(ML;;NW;;;ME)", sid)) ||
		!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, descriptor, NULL)) goto done;
	attributes->nLength = sizeof(*attributes);
	attributes->lpSecurityDescriptor = *descriptor;
	attributes->bInheritHandle = FALSE;
	ok = TRUE;
done:
	if (sid) LocalFree(sid);
	if (groups) HeapFree(GetProcessHeap(), 0, groups);
	if (token) CloseHandle(token);
	return ok;
}

/* Starts an asynchronous pipe connection and signals already-connected clients.
 * server: Server containing the pipe, event and operation state.
 */
static BOOL start_connect(CommandServer *server)
{
	BOOL ok;
	ResetEvent(server->event);
	ZeroMemory(&server->operation, sizeof(server->operation));
	server->operation.hEvent = server->event;
	server->state = SERVER_CONNECTING;
	ok = ConnectNamedPipe(server->pipe, &server->operation);
	if (ok) return TRUE;
	if (GetLastError() == ERROR_PIPE_CONNECTED) {
		server->state = SERVER_CONNECTED;
		SetEvent(server->event);
		return TRUE;
	}
	if (GetLastError() == ERROR_IO_PENDING) return TRUE;
	server->state = 0;
	return FALSE;
}

/* Creates the secured pipe and begins accepting a client.
 * server: Receives the initialized server and its waitable event.
 */
BOOL command_server_start(CommandServer *server)
{
	wchar_t name[128];
	SECURITY_ATTRIBUTES attributes;
	PSECURITY_DESCRIPTOR descriptor = NULL;
	ZeroMemory(server, sizeof(*server));
	server->pipe = INVALID_HANDLE_VALUE;
	if (!pipe_name(name, ARRAYSIZE(name)) || !pipe_security(&attributes, &descriptor)) return FALSE;
	server->pipe = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
		1, sizeof(AwakeCommand), sizeof(AwakeCommand), 0, &attributes);
	LocalFree(descriptor);
	if (server->pipe == INVALID_HANDLE_VALUE) return FALSE;
	server->event = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!server->event || !start_connect(server)) {
		command_server_close(server);
		return FALSE;
	}
	return TRUE;
}

/* Disconnects the current client and begins accepting another.
 * server: Server to reset.
 */
static BOOL restart_connection(CommandServer *server)
{
	if (!DisconnectNamedPipe(server->pipe) && GetLastError() != ERROR_PIPE_NOT_CONNECTED) return FALSE;
	return start_connect(server);
}

/* Advances the server after its event is signaled.
 * server: Server whose asynchronous operation completed.
 * command: Receives a validated or invalid-command request when received is TRUE.
 * received: Receives whether a request is ready; reply after applying it.
 */
BOOL command_server_step(CommandServer *server, AwakeCommand *command, BOOL *received)
{
	DWORD bytes = 0;
	BOOL ok;
	*received = FALSE;
	ok = server->state == SERVER_CONNECTED || GetOverlappedResult(server->pipe, &server->operation, &bytes, FALSE);
	if ((server->state == SERVER_CONNECTED || server->state == SERVER_CONNECTING) && ok) {
		ResetEvent(server->event);
		ZeroMemory(&server->operation, sizeof(server->operation));
		server->operation.hEvent = server->event;
		server->state = SERVER_READING;
		server->deadline = GetTickCount64() + COMMAND_TIMEOUT_MS;
		ok = ReadFile(server->pipe, &server->command, sizeof(server->command), NULL, &server->operation);
		return ok || GetLastError() == ERROR_IO_PENDING || restart_connection(server);
	}
	if (server->state == SERVER_READING && ok && bytes == sizeof(server->command)) {
		*command = server->command;
		if (command->mode > 4 || command->silent > 1 || command->mode == 0) {
			command->mode = 0;
			command->silent = 0;
		}
		*received = TRUE;
		server->state = SERVER_REPLY;
		return TRUE;
	}
	if (server->state == SERVER_WRITING && ok && bytes == sizeof(server->command)) {
		ResetEvent(server->event);
		ZeroMemory(&server->operation, sizeof(server->operation));
		server->operation.hEvent = server->event;
		server->state = SERVER_ACKNOWLEDGING;
		server->deadline = GetTickCount64() + COMMAND_TIMEOUT_MS;
		ok = ReadFile(server->pipe, &server->acknowledgement, sizeof(server->acknowledgement), NULL, &server->operation);
		return ok || GetLastError() == ERROR_IO_PENDING || restart_connection(server);
	}
	return restart_connection(server);
}

/* Starts the response after the received request has been handled.
 * server: Server awaiting a response.
 */
BOOL command_server_reply(CommandServer *server)
{
	BOOL ok;
	ResetEvent(server->event);
	ZeroMemory(&server->operation, sizeof(server->operation));
	server->operation.hEvent = server->event;
	server->state = SERVER_WRITING;
	server->deadline = GetTickCount64() + COMMAND_TIMEOUT_MS;
	ok = WriteFile(server->pipe, &server->command, sizeof(server->command), NULL, &server->operation);
	return ok || GetLastError() == ERROR_IO_PENDING || restart_connection(server);
}

/* Cancels an expired client operation and resumes accepting connections.
 * server: Server whose deadline is checked.
 */
BOOL command_server_timeout(CommandServer *server)
{
	DWORD bytes;
	if ((server->state != SERVER_READING && server->state != SERVER_WRITING && server->state != SERVER_ACKNOWLEDGING) || GetTickCount64() < server->deadline) return TRUE;
	CancelIoEx(server->pipe, &server->operation);
	GetOverlappedResult(server->pipe, &server->operation, &bytes, TRUE);
	return restart_connection(server);
}

/* Cancels outstanding I/O and releases the server handles.
 * server: Server to close.
 */
void command_server_close(CommandServer *server)
{
	if (server->pipe != INVALID_HANDLE_VALUE) {
		DWORD bytes;
		if (server->event && (server->state == SERVER_CONNECTING || server->state == SERVER_READING ||
			server->state == SERVER_WRITING || server->state == SERVER_ACKNOWLEDGING)) {
			CancelIoEx(server->pipe, &server->operation);
			GetOverlappedResult(server->pipe, &server->operation, &bytes, TRUE);
		}
		CloseHandle(server->pipe);
		server->pipe = INVALID_HANDLE_VALUE;
	}
	if (server->event) {
		CloseHandle(server->event);
		server->event = NULL;
	}
}

/* Verifies that the pipe server runs the same executable in the same session.
 * pipe: Connected client pipe handle.
 */
static BOOL server_is_same_executable(HANDLE pipe)
{
	ULONG pid;
	DWORD session, own_session, length = 32768, own_length;
	wchar_t path[32768], own_path[32768];
	HANDLE process;
	BOOL ok;
	if (!GetNamedPipeServerProcessId(pipe, &pid) ||
		!ProcessIdToSessionId(pid, &session) || !ProcessIdToSessionId(GetCurrentProcessId(), &own_session) || session != own_session) return FALSE;
	process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!process) return FALSE;
	own_length = GetModuleFileNameW(NULL, own_path, ARRAYSIZE(own_path));
	ok = own_length && own_length < ARRAYSIZE(own_path) && QueryFullProcessImageNameW(process, 0, path, &length) &&
		CompareStringOrdinal(path, -1, own_path, -1, TRUE) == CSTR_EQUAL;
	CloseHandle(process);
	return ok;
}

/* Performs a bounded asynchronous read or write of the entire message.
 * pipe: Connected client pipe handle.
 * write: TRUE to write; FALSE to read.
 * buffer: Message data to write or buffer receiving the message.
 * size: Required message size in bytes.
 */
static BOOL client_io(HANDLE pipe, BOOL write, void *buffer, DWORD size)
{
	OVERLAPPED operation = { 0 };
	DWORD bytes = 0;
	BOOL ok;
	operation.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!operation.hEvent) return FALSE;
	ok = write ? WriteFile(pipe, buffer, size, NULL, &operation) : ReadFile(pipe, buffer, size, NULL, &operation);
	if (!ok && GetLastError() == ERROR_IO_PENDING) {
		if (WaitForSingleObject(operation.hEvent, COMMAND_TIMEOUT_MS) != WAIT_OBJECT_0) {
			CancelIoEx(pipe, &operation);
			WaitForSingleObject(operation.hEvent, INFINITE);
			CloseHandle(operation.hEvent);
			return FALSE;
		}
		ok = TRUE;
	}
	if (ok) ok = GetOverlappedResult(pipe, &operation, &bytes, FALSE) && bytes == size;
	CloseHandle(operation.hEvent);
	return ok;
}

/* Sends a request to the verified server and acknowledges its response.
 * command: Request to send, including invalid-command requests.
 * timeout_ms: Maximum wait for the pipe to become available.
 */
BOOL command_send_wait(const AwakeCommand *command, DWORD timeout_ms)
{
	wchar_t name[128];
	HANDLE pipe;
	DWORD mode = PIPE_READMODE_MESSAGE;
	AwakeCommand response;
	BYTE acknowledgement = 1;
	ULONGLONG deadline = GetTickCount64() + timeout_ms;
	if (!pipe_name(name, ARRAYSIZE(name))) return FALSE;
	for (;;) {
		pipe = CreateFileW(name, FILE_READ_DATA | FILE_WRITE_DATA | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES | SYNCHRONIZE,
			0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
		if (pipe != INVALID_HANDLE_VALUE) break;
		if ((GetLastError() != ERROR_PIPE_BUSY && GetLastError() != ERROR_FILE_NOT_FOUND) || GetTickCount64() >= deadline) return FALSE;
		Sleep(50);
	}
	if (!server_is_same_executable(pipe) || !SetNamedPipeHandleState(pipe, &mode, NULL, NULL) ||
		!client_io(pipe, TRUE, (void *)command, sizeof(*command)) ||
		!client_io(pipe, FALSE, &response, sizeof(response)) ||
		response.mode != command->mode || response.silent != command->silent ||
		!client_io(pipe, TRUE, &acknowledgement, sizeof(acknowledgement))) {
		CloseHandle(pipe);
		return FALSE;
	}
	CloseHandle(pipe);
	return TRUE;
}

/* Sends a request using the normal connection timeout.
 * command: Request to send, including invalid-command requests.
 */
BOOL command_send(const AwakeCommand *command)
{
	return command_send_wait(command, COMMAND_TIMEOUT_MS);
}
