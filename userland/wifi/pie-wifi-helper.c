// SPDX-License-Identifier: BSD-2-Clause
// Copyright (c) 2027 The darwin-rpi4-port authors
//
// Lets the menu-bar app (userland/wifi/menu) use pie-wifi, which needs the administrator and, for a password, a terminal.
// Listens on a socket in the file system; answers only root and the person at the screen (the owner of /dev/console).
// A request: lines, the first one "scan", "status", "list", "forget" (then the name) or "join" (then the name, then the
// password; none for an open network). The answer: pie-wifi's exit status as a line, then what it wrote.
// The password goes to pie-wifi through a terminal of its own, never on a command line, and is not written anywhere here.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <util.h>

static const char *const kTool = "/usr/local/sbin/pie-wifi", *const kSocket = "/var/run/pie-wifi.sock";

static void wipe(void *p, size_t n) { volatile char *c = p; while (n--) { *c++ = 0; } }

// pie-wifi writes bytes that are not plain text as \xNN.
static int plain(char *s)
{
	char *to = s;
	for (; *s; to++) {
		unsigned v; int n = 0;
		if (*s == '\\') { if (sscanf(s, "\\x%2x%n", &v, &n) != 1 || n != 4 || !v) { return -1; } *to = (char)v; s += 4; } else { *to = *s++; }
	}
	*to = 0;
	return 0;
}

static int run(char *const args[], const char *password, char *out, size_t room)
{
	int master; struct termios t; size_t n = 0; int asked = 0, status = -1;
	memset(&t, 0, sizeof(t)); cfmakeraw(&t); cfsetspeed(&t, B9600); t.c_lflag |= ISIG;
	pid_t p = forkpty(&master, NULL, &t, NULL);
	if (p < 0) { return -1; }
	if (!p) {
		signal(SIGPIPE, SIG_DFL);
		execv(kTool, args); perror(kTool); _exit(127);
	}
	struct timeval end, now; gettimeofday(&end, NULL); end.tv_sec += 25;
	for (;;) {
		fd_set f; FD_ZERO(&f); FD_SET(master, &f); struct timeval wait = {1, 0};
		gettimeofday(&now, NULL);
		if (now.tv_sec > end.tv_sec) { kill(p, SIGKILL); break; }
		int r = select(master + 1, &f, NULL, NULL, &wait);
		if (r < 0 && errno != EINTR) { break; }
		if (r <= 0) { continue; }
		ssize_t got = read(master, out + n, room - 1 - n);
		if (got <= 0) { break; }
		n += (size_t)got; out[n] = 0;
		if (!asked && strstr(out, "Passphrase:")) {
			asked = 1; n = 0; out[0] = 0;
			usleep(100000);                         // it empties its input when it switches the echo off
			if (password) { (void)write(master, password, strlen(password)); }
			(void)write(master, "\n", 1);
		}
		if (n == room - 1) { break; }
	}
	close(master);
	while (waitpid(p, &status, 0) < 0 && errno == EINTR) {}
	return WIFEXITED(status) ? WEXITSTATUS(status) : 255;
}

static void serve(int s)
{
	char in[512], *line[3] = {0}, out[16384] = ""; size_t n = 0; uid_t who; gid_t group; struct stat console;
	struct timeval patience = {5, 0};
	if (getpeereid(s, &who, &group) || (who && (stat("/dev/console", &console) || console.st_uid != who))) { dprintf(s, "1\nnot the person at the screen\n"); return; }
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience)); setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof(patience));
	while (n < sizeof(in) - 1) { ssize_t r = read(s, in + n, sizeof(in) - 1 - n); if (r <= 0) { break; } n += (size_t)r; }
	in[n] = 0;
	char *rest = in; for (int i = 0; i < 3 && rest; i++) { line[i] = strsep(&rest, "\n"); }
	const char *what = line[0] ? line[0] : ""; char *name = line[1]; const char *password = line[2] && *line[2] ? line[2] : NULL;
	int status = 1, needs = !strcmp(what, "join") || !strcmp(what, "forget");
	if (needs && (!name || !*name || *name == '-' || plain(name))) {
		strcpy(out, "no such network\n");
	} else if (needs || !strcmp(what, "scan") || !strcmp(what, "status") || !strcmp(what, "list")) {
		char *args[5] = {(char *)"pie-wifi", (char *)what, needs ? name : NULL, NULL, NULL};
		if (!strcmp(what, "join") && !password) { args[3] = (char *)"--open"; }
		status = run(args, password, out, sizeof(out));
	} else {
		strcpy(out, "not understood\n");
	}
	wipe(in, sizeof(in));
	dprintf(s, "%d\n%s", status, out);
}

int main(void)
{
	struct sockaddr_un a = {.sun_family = AF_UNIX};
	signal(SIGPIPE, SIG_IGN);
	strlcpy(a.sun_path, kSocket, sizeof(a.sun_path)); unlink(kSocket);
	int l = socket(AF_UNIX, SOCK_STREAM, 0);
	if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof(a)) || chmod(kSocket, 0666) || listen(l, 4)) { perror(kSocket); return 1; }
	fcntl(l, F_SETFD, FD_CLOEXEC);
	for (;;) {
		int s = accept(l, NULL, NULL);
		if (s < 0) { if (errno == EINTR || errno == ECONNABORTED) { continue; } perror("accept"); return 1; }
		fcntl(s, F_SETFD, FD_CLOEXEC);
		serve(s); close(s);
	}
}
