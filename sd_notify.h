/* sd_notify.h - Minimal POSIX AF_UNIX systemd readiness helper (no libsystemd) */

#ifndef SOMEWM_SD_NOTIFY_H
#define SOMEWM_SD_NOTIFY_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/* Fits any POSIX/Linux sockaddr_un.sun_path plus trailing NUL. */
#define SD_NOTIFY_PATH_MAX 128

/* Copy NOTIFY_SOCKET into buf (valid '/' path or '@'-prefixed abstract socket)
 * and unset NOTIFY_SOCKET so child processes never inherit it. */
bool sd_notify_capture_env(char *buf, size_t buf_size);

/* Send state (for example "READY=1") to an AF_UNIX SOCK_DGRAM notify socket.
 * On failure, returns false with errno set. */
bool sd_notify_send(const char *socket_path, const char *state);

/* Wait for pid to exit, bounded by timeout_ms, waking on sigchld_read_fd.
 * If bytes are drained from sigchld_read_fd, writes one byte back to
 * sigchld_write_fd so the main loop still reaps any other exited children.
 * Returns 1 if pid exited (or was already reaped), 0 on timeout, -1 on error. */
int sd_notify_wait_child(pid_t pid, int sigchld_read_fd, int sigchld_write_fd,
                         int timeout_ms);

#endif /* SOMEWM_SD_NOTIFY_H */
