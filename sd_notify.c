/* sd_notify.c - Minimal POSIX AF_UNIX systemd readiness helper (no libsystemd) */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "sd_notify.h"

static bool
fill_sockaddr(const char *path, struct sockaddr_un *addr, socklen_t *addr_len)
{
	if (!path || !path[0])
		return false;

	memset(addr, 0, sizeof(*addr));
	addr->sun_family = AF_UNIX;
	size_t len = strlen(path);

	if (path[0] == '@') {
		if (len < 2 || len > sizeof(addr->sun_path))
			return false;
		memcpy(addr->sun_path, path, len);
		addr->sun_path[0] = '\0';
		*addr_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len);
		return true;
	}
	if (path[0] == '/') {
		if (len >= sizeof(addr->sun_path))
			return false;
		memcpy(addr->sun_path, path, len + 1);
		*addr_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len + 1);
		return true;
	}
	return false;
}

bool
sd_notify_capture_env(char *buf, size_t buf_size)
{
	if (buf && buf_size > 0)
		buf[0] = '\0';

	const char *env = getenv("NOTIFY_SOCKET");
	if (!env)
		return false;

	struct sockaddr_un addr;
	socklen_t addr_len;
	size_t len = strlen(env);
	bool valid = buf && len < buf_size && fill_sockaddr(env, &addr, &addr_len);

	if (valid)
		memcpy(buf, env, len + 1);
	else if (len > 0)
		fprintf(stderr, "somewm: ignoring unsupported NOTIFY_SOCKET value\n");

	unsetenv("NOTIFY_SOCKET");
	return valid;
}

bool
sd_notify_send(const char *socket_path, const char *state)
{
	struct sockaddr_un addr;
	socklen_t addr_len;
	if (!state || !state[0] || !fill_sockaddr(socket_path, &addr, &addr_len)) {
		errno = EINVAL;
		return false;
	}

	int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return false;

	size_t state_len = strlen(state);
	ssize_t n;
	do {
		n = sendto(fd, state, state_len, MSG_NOSIGNAL,
		           (const struct sockaddr *)&addr, addr_len);
	} while (n < 0 && errno == EINTR);

	int saved_errno = errno;
	close(fd);
	if (n < 0) {
		errno = saved_errno;
		return false;
	}
	if ((size_t)n != state_len) {
		errno = EMSGSIZE;
		return false;
	}
	return true;
}

static int64_t
monotonic_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
		return -1;
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int
sd_notify_wait_child(pid_t pid, int sigchld_read_fd, int sigchld_write_fd,
                     int timeout_ms)
{
	if (pid <= 0)
		return 1;

	int64_t start_ms = monotonic_ms();
	if (start_ms < 0)
		return -1;

	int64_t deadline_ms = start_ms + (timeout_ms > 0 ? timeout_ms : 0);
	bool drained_pipe = false;
	int result = 0;

	for (;;) {
		int status;
		pid_t r = waitpid(pid, &status, WNOHANG);
		if (r == pid || (r < 0 && errno == ECHILD)) {
			result = 1;
			break;
		}
		if (r < 0) {
			if (errno == EINTR)
				continue;
			result = -1;
			break;
		}

		int64_t now_ms = monotonic_ms();
		if (now_ms < 0) {
			result = -1;
			break;
		}
		int64_t remaining_ms = deadline_ms - now_ms;
		if (remaining_ms <= 0) {
			result = 0;
			break;
		}
		int wait_ms = remaining_ms > INT_MAX ? INT_MAX : (int)remaining_ms;

		if (sigchld_read_fd >= 0) {
			struct pollfd pfd = { .fd = sigchld_read_fd, .events = POLLIN };
			int pr = poll(&pfd, 1, wait_ms);
			if (pr < 0) {
				if (errno == EINTR)
					continue;
				result = -1;
				break;
			}
			if (pr == 0)
				continue;
			if (pfd.revents & POLLIN) {
				char buf[256];
				ssize_t rd;
				do {
					rd = read(sigchld_read_fd, buf, sizeof(buf));
				} while (rd < 0 && errno == EINTR);
				if (rd > 0)
					drained_pipe = true;
				else if (rd == 0)
					sigchld_read_fd = -1;
			} else if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
				sigchld_read_fd = -1;
			}
		} else {
			int step_ms = wait_ms < 10 ? wait_ms : 10;
			struct timespec ts = {
				.tv_sec = step_ms / 1000,
				.tv_nsec = (step_ms % 1000) * 1000000L,
			};
			nanosleep(&ts, NULL);
		}
	}

	int saved_errno = errno;
	if (drained_pipe && sigchld_write_fd >= 0) {
		ssize_t wr;
		do {
			wr = write(sigchld_write_fd, " ", 1);
		} while (wr < 0 && errno == EINTR);
		(void)wr;
	}
	if (result < 0)
		errno = saved_errno;
	return result;
}
