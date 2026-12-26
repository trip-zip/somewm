/**
 * somewm-client - CLI tool for controlling somewm compositor
 *
 * Connects to the somewm IPC socket and sends commands.
 *
 * Usage:
 *   somewm-client tag view 2
 *   somewm-client client list
 *   somewm-client --subscribe client_focus tag_switch
 */

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "client_commands.h"
#include "test_orchestrator.h"

#define BUFFER_SIZE 65536
#define SOCKET_NAME "somewm-socket"

static volatile sig_atomic_t running = 1;

static void
signal_handler(int sig)
{
	(void)sig;
	running = 0;
}

static int
is_help_flag(const char *arg)
{
	return strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0;
}

static int
args_contain_help(int argc, char *argv[], int start)
{
	for (int i = start; i < argc; i++) {
		if (strcmp(argv[i], "--") == 0)
			break;
		if (is_help_flag(argv[i]))
			return 1;
	}
	return 0;
}

static int
connect_to_socket(int quiet)
{
	struct sockaddr_un addr = {0};
	const char *runtime_dir;
	int sock;

	runtime_dir = getenv("XDG_RUNTIME_DIR");
	if (!runtime_dir) {
		if (!quiet)
			fprintf(stderr, "Error: XDG_RUNTIME_DIR not set\n");
		return -1;
	}

	sock = socket(AF_UNIX, SOCK_STREAM, 0);
	if (sock < 0) {
		if (!quiet)
			perror("socket");
		return -1;
	}

	addr.sun_family = AF_UNIX;
	const char *socket_override = getenv("SOMEWM_SOCKET");
	if (socket_override && socket_override[0]) {
		snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", socket_override);
	} else {
		snprintf(addr.sun_path, sizeof(addr.sun_path),
		         "%s/%s", runtime_dir, SOCKET_NAME);
	}

	if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		if (!quiet) {
			fprintf(stderr, "Error: Failed to connect to %s\n", addr.sun_path);
			fprintf(stderr, "Is somewm running?\n");
			perror("connect");
		}
		close(sock);
		return -1;
	}

	return sock;
}

static int
query_live_help(const char *arg1, const char *arg2)
{
	int sock = connect_to_socket(1);
	if (sock < 0)
		return -1;

	char command[BUFFER_SIZE];
	int len;
	if (arg2)
		len = snprintf(command, sizeof(command), "help %s %s\n", arg1, arg2);
	else
		len = snprintf(command, sizeof(command), "help %s\n", arg1);

	if (len <= 0 || (size_t)len >= sizeof(command)) {
		close(sock);
		return -1;
	}

	if (write(sock, command, (size_t)len) != len) {
		close(sock);
		return -1;
	}

	char buffer[BUFFER_SIZE];
	size_t used = 0;
	while (used < sizeof(buffer) - 1) {
		ssize_t n = read(sock, buffer + used, sizeof(buffer) - 1 - used);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			close(sock);
			return -1;
		}
		if (n == 0)
			break;
		used += (size_t)n;
		buffer[used] = '\0';
		if (strstr(buffer, "\n\n"))
			break;
	}
	close(sock);

	if (strncmp(buffer, "OK\n", 3) != 0)
		return -1;

	const char *body = buffer + 3;
	size_t body_len = strlen(body);
	while (body_len > 0 && body[body_len - 1] == '\n')
		body_len--;

	if (body_len > 0) {
		fwrite(body, 1, body_len, stdout);
		putchar('\n');
	}
	return 0;
}

static int
handle_help_request(const char *progname, const char *arg1, const char *arg2)
{
	if (!arg1) {
		client_print_top_help(stdout, progname);
		return 0;
	}

	if (!arg2) {
		const struct client_group_info *g = client_find_group(arg1);
		if (g) {
			client_print_group_help(stdout, progname, g);
			return 0;
		}
		const struct client_cmd_info *c = client_find_standalone(arg1);
		if (c) {
			client_print_cmd_help(stdout, progname, c);
			return 0;
		}
		if (query_live_help(arg1, NULL) == 0)
			return 0;
		fprintf(stderr, "Error: unknown command '%s'\n", arg1);
		fprintf(stderr, "Run '%s --help' for usage.\n", progname);
		return 1;
	}

	const struct client_cmd_info *sub = client_find_subcommand(arg1, arg2);
	if (sub) {
		client_print_cmd_help(stdout, progname, sub);
		return 0;
	}
	if (query_live_help(arg1, arg2) == 0)
		return 0;
	if (client_find_group(arg1)) {
		fprintf(stderr, "Error: unknown subcommand '%s %s'\n", arg1, arg2);
		fprintf(stderr, "Run '%s %s --help' for usage.\n", progname, arg1);
	} else {
		fprintf(stderr, "Error: unknown command '%s %s'\n", arg1, arg2);
		fprintf(stderr, "Run '%s --help' for usage.\n", progname);
	}
	return 1;
}

static int
dispatch_help_flag(const char *progname, int argc, char *argv[], int start_arg)
{
	const char *cmd = argv[start_arg];
	const struct client_cmd_info *standalone = client_find_standalone(cmd);
	if (standalone) {
		int has_help = standalone->payload_after_first
			? (start_arg + 1 < argc && is_help_flag(argv[start_arg + 1]))
			: args_contain_help(argc, argv, start_arg + 1);
		if (has_help) {
			client_print_cmd_help(stdout, progname, standalone);
			return 0;
		}
		return -1;
	}

	const struct client_group_info *group = client_find_group(cmd);
	if (group) {
		if (start_arg + 1 >= argc) {
			client_print_group_help(stderr, progname, group);
			return 1;
		}
		if (is_help_flag(argv[start_arg + 1])) {
			client_print_group_help(stdout, progname, group);
			return 0;
		}
		if (args_contain_help(argc, argv, start_arg + 2))
			return handle_help_request(progname, cmd, argv[start_arg + 1]);
		return -1;
	}

	if (start_arg + 1 < argc && is_help_flag(argv[start_arg + 1]))
		return handle_help_request(progname, cmd, NULL);
	if (start_arg + 2 < argc && args_contain_help(argc, argv, start_arg + 2))
		return handle_help_request(progname, cmd, argv[start_arg + 1]);
	return -1;
}

static int
send_command(int sock, int argc, char *argv[], int json_mode, int start_arg)
{
	char command[BUFFER_SIZE];
	int offset = 0;
	int i;

	if (json_mode) {
		offset = snprintf(command, BUFFER_SIZE, "--json ");
	}

	for (i = start_arg; i < argc; i++) {
		if (offset > 0 && offset < BUFFER_SIZE - 1 && command[offset - 1] != ' ') {
			command[offset++] = ' ';
		}
		offset += snprintf(command + offset, BUFFER_SIZE - offset - 1,
		                   "%s", argv[i]);
		if (offset >= BUFFER_SIZE - 1) {
			fprintf(stderr, "Error: Command too long\n");
			return -1;
		}
	}

	if (offset < BUFFER_SIZE - 1) {
		command[offset++] = '\n';
		command[offset] = '\0';
	}

	if (write(sock, command, offset) != offset) {
		perror("write");
		return -1;
	}

	return 0;
}

int
read_response(int sock)
{
	char buffer[BUFFER_SIZE];
	ssize_t n;
	int found_end = 0;
	int is_error = 0;

	while (!found_end) {
		n = read(sock, buffer, sizeof(buffer) - 1);
		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			perror("read");
			return -1;
		}

		if (n == 0) {
			break;
		}

		buffer[n] = '\0';

		printf("%s", buffer);

		if (strncmp(buffer, "ERROR", 5) == 0) {
			is_error = 1;
		}

		if (strstr(buffer, "\n\n")) {
			found_end = 1;
		}
	}

	return is_error ? 1 : 0;
}

/**
 * Subscribe mode: read initial response, then continuously read events
 * until the connection is closed or SIGINT is received.
 */
static int
subscribe_mode(int sock)
{
	char buffer[BUFFER_SIZE];
	ssize_t n;

	signal(SIGINT, signal_handler);
	signal(SIGTERM, signal_handler);

	int got_initial = 0;
	while (!got_initial && running) {
		n = read(sock, buffer, sizeof(buffer) - 1);
		if (n <= 0) {
			if (n < 0 && errno == EINTR)
				continue;
			break;
		}
		buffer[n] = '\0';

		if (strncmp(buffer, "ERROR", 5) == 0) {
			fprintf(stderr, "%s", buffer);
			return 1;
		}

		if (strstr(buffer, "\n\n")) {
			got_initial = 1;
			char *after = strstr(buffer, "\n\n") + 2;
			if (*after) {
				printf("%s", after);
				fflush(stdout);
			}
		}
	}

	while (running) {
		n = read(sock, buffer, sizeof(buffer) - 1);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (n == 0) {
			break;
		}
		buffer[n] = '\0';
		printf("%s", buffer);
		fflush(stdout);
	}

	return 0;
}

int
main(int argc, char *argv[])
{
	int sock;
	int exit_code;
	int json_mode = 0;
	int start_arg = 1;

	if (argc < 2) {
		client_print_top_help(stderr, argv[0]);
		return 1;
	}

	if (strcmp(argv[1], "--completions") == 0) {
		if (argc < 3) {
			fprintf(stderr, "Error: --completions requires a shell name (bash, zsh, fish)\n");
			return 1;
		}
		if (is_help_flag(argv[2])) {
			printf("Usage: %s --completions <bash|zsh|fish>\n", argv[0]);
			printf("Print shell completion script to stdout.\n");
			return 0;
		}
		return client_print_completions(argv[2]);
	}

	if (strcmp(argv[1], "--json") == 0) {
		json_mode = 1;
		start_arg = 2;
		if (argc < 3) {
			fprintf(stderr, "Error: --json requires a command\n");
			fprintf(stderr, "Run '%s --help' for usage.\n", argv[0]);
			return 1;
		}
	}

	const char *cmd = argv[start_arg];

	if (is_help_flag(cmd)) {
		client_print_top_help(stdout, argv[0]);
		return 0;
	}

	if (strcmp(cmd, "--help-all") == 0) {
		client_print_all_help(stdout, argv[0]);
		return 0;
	}

	if (strcmp(cmd, "help") == 0) {
		if (start_arg + 1 >= argc) {
			client_print_top_help(stdout, argv[0]);
			return 0;
		}
		if (strcmp(argv[start_arg + 1], "--all") == 0) {
			client_print_all_help(stdout, argv[0]);
			return 0;
		}
		if (is_help_flag(argv[start_arg + 1])) {
			return handle_help_request(argv[0], "help", NULL);
		}
		return handle_help_request(argv[0], argv[start_arg + 1],
		                           (start_arg + 2 < argc) ? argv[start_arg + 2] : NULL);
	}

	if (strcmp(cmd, "--subscribe") == 0 || strcmp(cmd, "subscribe") == 0) {
		if (args_contain_help(argc, argv, start_arg + 1)) {
			return handle_help_request(argv[0], "subscribe", NULL);
		}

		sock = connect_to_socket(0);
		if (sock < 0)
			return 2;

		char command[BUFFER_SIZE];
		int offset = 0;

		if (json_mode) {
			offset = snprintf(command, BUFFER_SIZE, "--json ");
		}

		offset += snprintf(command + offset, BUFFER_SIZE - offset, "subscribe");

		for (int i = start_arg + 1; i < argc; i++) {
			offset += snprintf(command + offset, BUFFER_SIZE - offset,
			                   " %s", argv[i]);
		}

		offset += snprintf(command + offset, BUFFER_SIZE - offset, "\n");
		if (write(sock, command, offset) != offset) {
			perror("write");
			close(sock);
			return 1;
		}

		exit_code = subscribe_mode(sock);
		close(sock);
		return exit_code;
	}

	int help_rc = dispatch_help_flag(argv[0], argc, argv, start_arg);
	if (help_rc >= 0)
		return help_rc;

	/* `test` subcommand handles its own lifecycle (no IPC to a single
	 * default compositor; it spawns nested instances and addresses them
	 * by --name). Dispatch before connect_to_socket(). */
	if (strcmp(cmd, "test") == 0) {
		return test_orchestrator_run(argc - start_arg - 1,
		                             argv + start_arg + 1,
		                             json_mode);
	}

	sock = connect_to_socket(0);
	if (sock < 0) {
		return 2;
	}

	if (send_command(sock, argc, argv, json_mode, start_arg) < 0) {
		close(sock);
		return 1;
	}

	exit_code = read_response(sock);

	close(sock);
	return exit_code;
}
