/* Unit tests for sd_notify.c: environment capture, AF_UNIX filesystem and
 * abstract datagram notification, and bounded SIGCHLD-aware child waiting. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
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

static int test_sigchld_pipe[2] = { -1, -1 };

static void
on_sigchld(int signo)
{
	(void)signo;
	if (test_sigchld_pipe[1] >= 0) {
		ssize_t wr = write(test_sigchld_pipe[1], " ", 1);
		(void)wr;
	}
}

static int64_t
now_ms(void)
{
	struct timespec ts;
	assert(clock_gettime(CLOCK_MONOTONIC, &ts) == 0);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void
drain_pipe(int fd)
{
	char buf[64];
	while (read(fd, buf, sizeof(buf)) > 0) {
	}
}

static int
bind_dgram(const char *path)
{
	int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	assert(fd >= 0);

	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	size_t len = strlen(path);
	socklen_t addr_len;
	if (path[0] == '@') {
		assert(len >= 2 && len <= sizeof(addr.sun_path));
		memcpy(addr.sun_path, path, len);
		addr.sun_path[0] = '\0';
		addr_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len);
	} else {
		assert(len < sizeof(addr.sun_path));
		memcpy(addr.sun_path, path, len + 1);
		addr_len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len + 1);
	}
	assert(bind(fd, (const struct sockaddr *)&addr, addr_len) == 0);
	return fd;
}

static void
assert_recv_ready(int fd)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	int pr;
	do {
		pr = poll(&pfd, 1, 2000);
	} while (pr < 0 && errno == EINTR);
	assert(pr == 1);

	char msg[64];
	ssize_t n = recv(fd, msg, sizeof(msg) - 1, 0);
	assert(n == 7);
	msg[n] = '\0';
	assert(strcmp(msg, "READY=1") == 0);
}

static void
test_capture_env(void)
{
	char buf[SD_NOTIFY_PATH_MAX];

	unsetenv("NOTIFY_SOCKET");
	assert(!sd_notify_capture_env(buf, sizeof(buf)));
	assert(buf[0] == '\0');

	const char *valid[] = { "/tmp/somewm-unit-notify.sock", "@somewm-unit-notify" };
	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		assert(setenv("NOTIFY_SOCKET", valid[i], 1) == 0);
		assert(sd_notify_capture_env(buf, sizeof(buf)));
		assert(strcmp(buf, valid[i]) == 0);
		assert(getenv("NOTIFY_SOCKET") == NULL);
	}

	char too_long[256];
	too_long[0] = '/';
	memset(too_long + 1, 'a', sizeof(too_long) - 2);
	too_long[sizeof(too_long) - 1] = '\0';

	const char *invalid[] = { "", "relative/path.sock", "@", "vsock:1:2", too_long };
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		assert(setenv("NOTIFY_SOCKET", invalid[i], 1) == 0);
		assert(!sd_notify_capture_env(buf, sizeof(buf)));
		assert(buf[0] == '\0');
		assert(getenv("NOTIFY_SOCKET") == NULL);
	}
}

static void
test_send_filesystem_and_abstract(void)
{
	char tmpdir[] = "/tmp/somewm-sd-notify-XXXXXX";
	assert(mkdtemp(tmpdir) != NULL);

	char sock_path[SD_NOTIFY_PATH_MAX];
	int written = snprintf(sock_path, sizeof(sock_path), "%s/notify.sock", tmpdir);
	assert(written > 0 && (size_t)written < sizeof(sock_path));

	int fs_fd = bind_dgram(sock_path);
	assert(sd_notify_send(sock_path, "READY=1"));
	assert_recv_ready(fs_fd);
	close(fs_fd);
	unlink(sock_path);
	rmdir(tmpdir);

	char abs_name[SD_NOTIFY_PATH_MAX];
	written = snprintf(abs_name, sizeof(abs_name),
	                   "@somewm-sd-notify-test-%ld", (long)getpid());
	assert(written > 0 && (size_t)written < sizeof(abs_name));

	int abs_fd = bind_dgram(abs_name);
	assert(sd_notify_send(abs_name, "READY=1"));
	assert_recv_ready(abs_fd);
	close(abs_fd);

	assert(!sd_notify_send("/tmp/somewm-definitely-missing-notify.sock", "READY=1"));
}

static void
test_wait_child_already_exited(void)
{
	drain_pipe(test_sigchld_pipe[0]);

	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0)
		_exit(0);

	/* Wait until SIGCHLD wakes the pipe so the child is already a zombie. */
	struct pollfd pfd = { .fd = test_sigchld_pipe[0], .events = POLLIN };
	int pr;
	do {
		pr = poll(&pfd, 1, 2000);
	} while (pr < 0 && errno == EINTR);
	assert(pr == 1);

	int64_t t0 = now_ms();
	assert(sd_notify_wait_child(pid, test_sigchld_pipe[0],
	                            test_sigchld_pipe[1], 2000) == 1);
	assert(now_ms() - t0 < 500);

	int status;
	assert(waitpid(pid, &status, WNOHANG) < 0 && errno == ECHILD);
}

static void
test_wait_child_ordering_and_pipe_preservation(void)
{
	char tmpdir[] = "/tmp/somewm-sd-order-XXXXXX";
	assert(mkdtemp(tmpdir) != NULL);

	char marker_path[256];
	char sock_path[SD_NOTIFY_PATH_MAX];
	snprintf(marker_path, sizeof(marker_path), "%s/exported", tmpdir);
	snprintf(sock_path, sizeof(sock_path), "%s/notify.sock", tmpdir);

	int sock_fd = bind_dgram(sock_path);
	drain_pipe(test_sigchld_pipe[0]);

	/* Seed an unrelated wakeup byte to verify draining does not drop it. */
	assert(write(test_sigchld_pipe[1], " ", 1) == 1);

	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		struct timespec ts = { .tv_sec = 0, .tv_nsec = 80 * 1000000L };
		nanosleep(&ts, NULL);
		int mfd = open(marker_path, O_CREAT | O_WRONLY | O_TRUNC, 0600);
		if (mfd >= 0) {
			ssize_t wr = write(mfd, "ok", 2);
			(void)wr;
			close(mfd);
		}
		_exit(0);
	}

	assert(sd_notify_wait_child(pid, test_sigchld_pipe[0],
	                            test_sigchld_pipe[1], 2000) == 1);
	assert(access(marker_path, R_OK) == 0);
	assert(sd_notify_send(sock_path, "READY=1"));
	assert_recv_ready(sock_fd);

	struct pollfd pfd = { .fd = test_sigchld_pipe[0], .events = POLLIN };
	assert(poll(&pfd, 1, 0) == 1);
	drain_pipe(test_sigchld_pipe[0]);

	close(sock_fd);
	unlink(marker_path);
	unlink(sock_path);
	rmdir(tmpdir);
}

static void
test_wait_child_bounded_timeout(void)
{
	drain_pipe(test_sigchld_pipe[0]);

	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		struct timespec ts = { .tv_sec = 10, .tv_nsec = 0 };
		nanosleep(&ts, NULL);
		_exit(0);
	}

	int64_t t0 = now_ms();
	int ret = sd_notify_wait_child(pid, test_sigchld_pipe[0],
	                               test_sigchld_pipe[1], 150);
	int64_t elapsed = now_ms() - t0;

	assert(ret == 0);
	assert(elapsed >= 120 && elapsed < 1000);

	kill(pid, SIGKILL);
	int status;
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
	}
	drain_pipe(test_sigchld_pipe[0]);
}

int
main(void)
{
	assert(pipe2(test_sigchld_pipe, O_NONBLOCK | O_CLOEXEC) == 0);

	struct sigaction sa = { .sa_flags = SA_RESTART, .sa_handler = on_sigchld };
	sigemptyset(&sa.sa_mask);
	assert(sigaction(SIGCHLD, &sa, NULL) == 0);

	test_capture_env();
	test_send_filesystem_and_abstract();
	test_wait_child_already_exited();
	test_wait_child_ordering_and_pipe_preservation();
	test_wait_child_bounded_timeout();

	close(test_sigchld_pipe[0]);
	close(test_sigchld_pipe[1]);
	printf("test-sd-notify: all checks passed\n");
	return 0;
}
