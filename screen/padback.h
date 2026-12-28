/*
 * padback.h - a pad that connected while this App ran works in AutoBleem's menu afterwards. (C) Cobain Lee.
 *
 * When an App ends, AutoBleem's launcher first registers the pads it knew before, then throws the waiting events away - the
 * news of a pad that was switched off and on meanwhile among them. That pad stayed dead in the menu until it was switched
 * off and on once more. Nothing of AutoBleem is changed here: the kernel is asked to tell the same news again, once the
 * launcher listens (the pad's uevent file, as "udevadm trigger" does it).
 *
 * pads_back_later() at the start of the App, before SDL: a process of its own waits for the App and the script that started
 * it to end, gives the launcher its moment, then has each pad that is newer than the App announced: gone, and there.
 * It writes to the App's log. The same file is in G-Drive Downloader.
 *
 * For trying it on a PC: AB_SYS (put before /sys), AB_PADS_BACK_MS.
 */
#ifndef PADBACK_H
#define PADBACK_H
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* the launcher is back about a second after the App: 0.3 s it waits, then its pads, then it draws */
#define PADS_BACK_MS 3000
#define PADS_BACK_BUTTON 0x130	/* BTN_GAMEPAD: a pad has it; its touchpad and its motion sensors do not */

static void pads_back_path(char *p, size_t n, const char *rest)
{
	const char *sys = getenv("AB_SYS");
	snprintf(p, n, "%s/sys/class/input/%s", sys ? sys : "", rest);
}

/* the kernel numbers input devices upwards and never uses a number twice: the highest one so far */
static int pads_back_newest(void)
{
	char p[300];
	DIR *d;
	struct dirent *e;
	int max = -1, n;
	pads_back_path(p, sizeof(p), "");
	d = opendir(p);
	while (d && (e = readdir(d)) != NULL)
		if (sscanf(e->d_name, "input%d", &n) == 1 && n > max)
			max = n;
	if (d)
		closedir(d);
	return max;
}

/* its buttons are words in hex, the last one the lowest */
static int pads_back_is_pad(int input)
{
	char p[300], rest[60], line[1000], *w;
	FILE *f;
	int word = PADS_BACK_BUTTON / (8 * (int)sizeof(long)), bit = PADS_BACK_BUTTON % (8 * (int)sizeof(long)), ok;
	snprintf(rest, sizeof(rest), "input%d/capabilities/key", input);
	pads_back_path(p, sizeof(p), rest);
	f = fopen(p, "r");
	if (!f)
		return 0;
	ok = fgets(line, sizeof(line), f) != NULL;
	fclose(f);
	if (!ok)
		return 0;
	line[strcspn(line, "\n")] = 0;
	for (; word > 0; word--) {
		w = strrchr(line, ' ');
		if (!w)
			return 0;
		*w = 0;
	}
	w = strrchr(line, ' ');
	return strtoul(w ? w + 1 : line, NULL, 16) >> bit & 1;
}

static int pads_back_say(const char *file, const char *what)
{
	int fd = open(file, O_WRONLY | O_CLOEXEC), ok;
	if (fd < 0)
		return 0;
	ok = write(fd, what, strlen(what)) == (ssize_t)strlen(what);
	return close(fd) == 0 && ok;
}

static void pads_back_tell(int newest)
{
	char p[300], rest[60];
	glob_t g;
	size_t i;
	int told = 0;

	pads_back_path(p, sizeof(p), "input*/event*/uevent");
	if (glob(p, 0, NULL, &g) == 0) {
		for (i = 0; i < g.gl_pathc; i++) {
			const char *s = strstr(g.gl_pathv[i], "/class/input/");
			int input, event, ok;
			if (!s || sscanf(s, "/class/input/input%d/event%d/", &input, &event) != 2 || input <= newest || !pads_back_is_pad(input))
				continue;
			snprintf(rest, sizeof(rest), "input%d/event%d/uevent", input, event);
			pads_back_path(p, sizeof(p), rest);
			ok = pads_back_say(p, "remove");
			usleep(100000);
			ok = pads_back_say(p, "add") && ok;
			fprintf(stderr, "pads: input%d (event%d) connected while the App ran: AutoBleem %s\n", input, event,
				ok ? "was told again" : "could NOT be told again");
			told++;
		}
		globfree(&g);
	}
	if (!told)
		fprintf(stderr, "pads: none connected while the App ran\n");
	fflush(stderr);
	fsync(2);
}

static void pads_back_later(void)
{
	const char *ms = getenv("AB_PADS_BACK_MS");
	pid_t app = getpid(), script = getppid(), pid;
	int newest = pads_back_newest(), i;

	pid = fork();
	if (pid > 0)
		waitpid(pid, NULL, 0);
	if (pid != 0)
		return;
	setsid();	/* it outlives the App, however that ends */
	if (fork() != 0)
		_exit(0);
	signal(SIGPIPE, SIG_IGN);
	if (chdir("/") != 0)
		_exit(1);
	i = open("/dev/null", O_RDWR);
	dup2(i, 0);
	dup2(i, 1);
	for (i = 3; i < 1024; i++)
		close(i);
	/* not there any more = its parent has taken note of it: for the script, that is the launcher */
	while (kill(app, 0) == 0 || errno == EPERM || (script > 1 && (kill(script, 0) == 0 || errno == EPERM)))
		usleep(100000);
	usleep((ms ? atoi(ms) : PADS_BACK_MS) * 1000);
	pads_back_tell(newest);
	_exit(0);
}
#endif
