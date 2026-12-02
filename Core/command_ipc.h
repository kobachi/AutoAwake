#ifndef AWAKE_COMMAND_IPC_H
#define AWAKE_COMMAND_IPC_H

#include <windows.h>

typedef struct AwakeCommand {
	DWORD mode; /* 0 is invalid; 1-4 select Auto through KeepUnlocked. */
	DWORD silent;
} AwakeCommand;

typedef struct CommandServer {
	HANDLE pipe;
	HANDLE event;
	OVERLAPPED operation;
	AwakeCommand command;
	DWORD state;
	BYTE acknowledgement;
	ULONGLONG deadline;
} CommandServer;

/* Parses arguments including the executable name; leaves command unchanged on failure. */
BOOL command_parse(int argc, wchar_t **argv, AwakeCommand *command);

/* Starts the secured pipe server; server->event signals completed operations. */
BOOL command_server_start(CommandServer *server);

/* Advances a signaled operation; when received is TRUE, handle command and call reply. */
BOOL command_server_step(CommandServer *server, AwakeCommand *command, BOOL *received);

/* Starts a response after the received command has been handled. */
BOOL command_server_reply(CommandServer *server);

/* Periodically cancels expired client operations and resumes accepting connections. */
BOOL command_server_timeout(CommandServer *server);

/* Cancels outstanding operations and releases the server handles. */
void command_server_close(CommandServer *server);

/* Sends a request to the verified server and waits for its response. */
BOOL command_send(const AwakeCommand *command);

/* Sends a request, waiting up to timeout_ms for the server to accept a connection. */
BOOL command_send_wait(const AwakeCommand *command, DWORD timeout_ms);

#endif
