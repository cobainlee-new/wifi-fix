/*
 * abwifi - Wi-Fi Fix's screen: the Wi-Fi settings of an AutoBleem 2 console, and the driver's install and undo.
 * (C) 2026 Cobain Lee. GNU General Public License 3.0 or later, see LICENSE.
 *
 *   - the Wi-Fi on and off, restarted; networks around, saved ones (connect, password changed or shown, automatic or not,
 *     which comes first, forget), a hidden one typed in; what the connection is like, and a test of it
 *   - Wi-Fi fix: install the driver and the background part, put the original AutoBleem back, a report. That work is
 *     system.sh's, in a session of its own, so leaving the App cannot stop it half way
 * AutoBleem's own wpa_supplicant and dhcpcd do the Wi-Fi; this program only talks to them (the control socket, its text
 * protocol) and the networks are kept where AutoBleem keeps them (/etc/wpa_supplicant.conf), so its Network screen sees
 * the same ones. A network is saved only once it connected.
 *
 *   abwifi <font.ttf>     (environment: AB_APP_DIR, with system.sh in it; the log goes to stderr)
 *
 * Text is drawn with stb_truetype (public domain). For trying it on a PC: AB_WIFI_TEST=1 with MW_ROOT (a folder in place
 * of /), AB_WIFI_CTRL, AB_WIFI_RUN; AB_KEYS="ms:button,..." presses buttons, AB_SHOTS="ms:file.bmp,..." saves frames,
 * AB_QUIT_MS ends it.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <SDL.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

#define W 1280
#define H 720
#define VERSION "1.1"

/* colours */
#define C_BG 0x0a1226
#define C_BAND 0x13204a
#define C_PANEL 0x101c3c
#define C_ACCENT 0x00c8ff
#define C_TEXT 0xe6ecf8
#define C_DIM 0x8a9cc4
#define C_DARK 0x4a5a80
#define C_OK 0x6fe08a
#define C_ERR 0xff6a6a
#define C_WARN 0xffd36a

/* ------------------------------------------------------------------------------------------------ paths */
static const char *sysfs_net = "/sys/class/net";
static const char *ctrl_dir = "/var/run/wpa_supplicant";
static const char *conf_path = "/etc/wpa_supplicant.conf";
static const char *run_dir = "/tmp/wifi-fix";
static const char *ssid_cfg = "/etc/autobleem/ssid.cfg";
static const char *app_dir = ".";
static const char *root = "";	/* MW_ROOT, the tests' */
static int test_mode;

static void logmsg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void logmsg(const char *fmt, ...)
{
	va_list ap;
	fprintf(stderr, "[%6.1f] ", SDL_GetTicks() / 1000.0);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	fflush(stderr);
}

static const char *env_or(const char *name, const char *def)
{
	const char *v = getenv(name);
	return v && *v ? v : def;
}

/* ------------------------------------------------------------------------------------------------ SDL, text */
static SDL_Window *win;
static SDL_Renderer *ren;
static stbtt_fontinfo font;
static unsigned char *font_data;
static SDL_Texture *tex_circle;
static int quit_requested;

struct cached { char text[160]; int px; SDL_Texture *tex; int w, h; unsigned int used; };
#define CACHE_SIZE 192
static struct cached cache[CACHE_SIZE];
static unsigned int cache_clock;

static unsigned char *read_file(const char *path, long *size)
{
	FILE *f = fopen(path, "rb");
	unsigned char *buf;
	long n;

	if (f == NULL)
		return NULL;
	if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0) {
		fclose(f);
		return NULL;
	}
	fseek(f, 0, SEEK_SET);
	buf = malloc(n + 1);
	if (buf != NULL && fread(buf, 1, n, f) != (size_t)n) {
		free(buf);
		buf = NULL;
	}
	fclose(f);
	if (buf != NULL) {
		buf[n] = 0;
		if (size)
			*size = n;
	}
	return buf;
}

/* one UTF-8 character (a stray byte is taken as Latin-1) */
static int utf8_next(const unsigned char **p)
{
	const unsigned char *s = *p;
	int c = s[0], n = 0, i;

	if (c < 0x80) {
		*p = s + 1;
		return c;
	}
	if ((c & 0xe0) == 0xc0)
		n = 1, c &= 0x1f;
	else if ((c & 0xf0) == 0xe0)
		n = 2, c &= 0x0f;
	else if ((c & 0xf8) == 0xf0)
		n = 3, c &= 0x07;
	else {
		*p = s + 1;
		return c;
	}
	for (i = 1; i <= n; i++) {
		if ((s[i] & 0xc0) != 0x80) {
			*p = s + 1;
			return s[0];
		}
		c = (c << 6) | (s[i] & 0x3f);
	}
	*p = s + n + 1;
	return c;
}

static int text_width(const char *s, int px)
{
	float scale = stbtt_ScaleForPixelHeight(&font, (float)px);
	const unsigned char *p = (const unsigned char *)s;
	int x = 0;

	while (*p) {
		int c = utf8_next(&p), adv, lsb;
		stbtt_GetCodepointHMetrics(&font, c, &adv, &lsb);
		x += (int)(adv * scale + 0.5f);
		if (*p) {
			const unsigned char *q = p;
			x += (int)(stbtt_GetCodepointKernAdvance(&font, c, utf8_next(&q)) * scale);
		}
	}
	return x;
}

/* letters reach out of their own box: "/" and an i with an accent to the left, a capital with a ring upwards. So the picture of a text has room around it */
#define PAD_X 6
#define PAD_Y 4

/* the text as w x h bytes of grey, PAD_X and PAD_Y around it; left_out: the letters that did not fit (none, or a key has no letter on it) */
static unsigned char *text_bits(const char *s, int px, int *tw, int *th, int *left_out)
{
	float scale = stbtt_ScaleForPixelHeight(&font, (float)px);
	int ascent, descent, gap, x = PAD_X, w, h, base;
	const unsigned char *p = (const unsigned char *)s;
	unsigned char *gray;

	stbtt_GetFontVMetrics(&font, &ascent, &descent, &gap);
	h = (int)((ascent - descent) * scale) + 2 + 2 * PAD_Y;
	w = text_width(s, px) + 2 * PAD_X;
	base = PAD_Y + (int)(ascent * scale);
	*left_out = 0;
	gray = calloc(w * h, 1);
	if (gray == NULL)
		return NULL;
	while (*p) {
		int c = utf8_next(&p), adv, lsb, gw, gh, x0, y0, i, j;
		unsigned char *g = stbtt_GetCodepointBitmap(&font, scale, scale, c, &gw, &gh, &x0, &y0);
		stbtt_GetCodepointHMetrics(&font, c, &adv, &lsb);
		if (g != NULL && (x + x0 < 0 || x + x0 + gw > w || base + y0 < 0 || base + y0 + gh > h))
			++*left_out;
		for (j = 0; g != NULL && j < gh; j++)
			for (i = 0; i < gw; i++) {	/* what is there already stays: the boxes of two letters may overlap, as in "//" */
				int tx = x + x0 + i, ty = base + y0 + j;
				if (tx >= 0 && tx < w && ty >= 0 && ty < h && g[j * gw + i] > gray[ty * w + tx])
					gray[ty * w + tx] = g[j * gw + i];
			}
		stbtt_FreeBitmap(g, NULL);
		x += (int)(adv * scale + 0.5f);
		if (*p) {
			const unsigned char *q = p;
			x += (int)(stbtt_GetCodepointKernAdvance(&font, c, utf8_next(&q)) * scale);
		}
	}
	*tw = w;
	*th = h;
	return gray;
}

static SDL_Texture *make_text(const char *s, int px, int *tw, int *th)
{
	int i, w, h, left_out;
	unsigned char *gray = text_bits(s, px, &w, &h, &left_out);
	Uint32 *argb;
	SDL_Texture *tex;

	if (gray == NULL)
		return NULL;
	argb = malloc(w * h * 4);
	if (argb == NULL) {
		free(gray);
		return NULL;
	}
	for (i = 0; i < w * h; i++)
		argb[i] = ((Uint32)gray[i] << 24) | 0x00ffffff;
	free(gray);
	tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
	if (tex != NULL) {
		SDL_UpdateTexture(tex, NULL, argb, w * 4);
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
	}
	free(argb);
	*tw = w;
	*th = h;
	return tex;
}

/* align: 0 left, 1 centre, 2 right (x is the right edge) */
static void draw_text(const char *s, int px, int x, int y, Uint32 rgb, int align)
{
	struct cached *c = NULL, *oldest = &cache[0];
	SDL_Rect dst;
	int i;

	if (s == NULL || s[0] == 0)
		return;
	for (i = 0; i < CACHE_SIZE; i++) {
		if (cache[i].tex != NULL && cache[i].px == px && strcmp(cache[i].text, s) == 0) {
			c = &cache[i];
			break;
		}
		if (cache[i].used < oldest->used)
			oldest = &cache[i];
	}
	if (c == NULL) {
		c = oldest;
		if (c->tex != NULL)
			SDL_DestroyTexture(c->tex);
		snprintf(c->text, sizeof(c->text), "%s", s);
		c->px = px;
		c->tex = make_text(c->text, px, &c->w, &c->h);
		if (c->tex == NULL)
			return;
	}
	c->used = ++cache_clock;
	SDL_SetTextureColorMod(c->tex, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
	i = c->w - 2 * PAD_X;	/* the text's own width; a little air on its right as well */
	dst.x = (align == 1 ? x - i / 2 - 2 : align == 2 ? x - i - 5 : x + 1) - PAD_X;
	dst.y = y - PAD_Y;
	dst.w = c->w;
	dst.h = c->h;
	SDL_RenderCopy(ren, c->tex, NULL, &dst);
}

/* the text cut with "..." to fit maxw (tail: keep the end instead, for a long typed text) */
static void fit_text(const char *s, int px, int maxw, char *out, size_t n, int tail)
{
	size_t len;

	snprintf(out, n, "%s", s);
	if (text_width(out, px) <= maxw)
		return;
	len = strlen(out);
	if (tail) {
		const char *p = s;
		while (*p) {
			char tmp[512];
			snprintf(tmp, sizeof(tmp), "...%s", p);
			if (text_width(tmp, px) <= maxw) {
				snprintf(out, n, "%s", tmp);
				return;
			}
			p++;
			while ((*p & 0xc0) == 0x80)
				p++;
		}
		snprintf(out, n, "...");
		return;
	}
	while (len > 0) {
		len--;
		while (len > 0 && (out[len] & 0xc0) == 0x80)
			len--;
		out[len] = 0;
		if (len + 4 < n) {
			char tmp[512];
			snprintf(tmp, sizeof(tmp), "%s...", out);
			if (text_width(tmp, px) <= maxw) {
				snprintf(out, n, "%s", tmp);
				return;
			}
		}
	}
	snprintf(out, n, "...");
}

static void draw_text_fit(const char *s, int px, int x, int y, int maxw, Uint32 rgb, int align)
{
	char buf[512];
	fit_text(s, px, maxw, buf, sizeof(buf), 0);
	draw_text(buf, px, x, y, rgb, align);
}

static void fill(int x, int y, int w, int h, Uint32 rgb, Uint8 a)
{
	SDL_Rect rc = { x, y, w, h };
	SDL_SetRenderDrawColor(ren, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, a);
	SDL_RenderFillRect(ren, &rc);
}

static void outline(int x, int y, int w, int h, int t, Uint32 rgb, Uint8 a)
{
	fill(x, y, w, t, rgb, a);
	fill(x, y + h - t, w, t, rgb, a);
	fill(x, y + t, t, h - 2 * t, rgb, a);
	fill(x + w - t, y + t, t, h - 2 * t, rgb, a);
}

static void line(int x1, int y1, int x2, int y2, int t, Uint32 rgb)
{
	int i, j;
	SDL_SetRenderDrawColor(ren, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, 255);
	for (i = -t / 2; i <= t / 2; i++)
		for (j = -t / 2; j <= t / 2; j++)
			SDL_RenderDrawLine(ren, x1 + i, y1 + j, x2 + i, y2 + j);
}

static void make_circle(void)
{
	Uint32 px[64 * 64];
	int x, y;
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++) {
			float dx = x - 31.5f, dy = y - 31.5f, d = SDL_sqrtf(dx * dx + dy * dy);
			float a = 32.0f - d;
			if (a < 0)
				a = 0;
			if (a > 1)
				a = 1;
			px[y * 64 + x] = ((Uint32)(a * 255) << 24) | 0x00ffffff;
		}
	tex_circle = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 64, 64);
	if (tex_circle) {
		SDL_UpdateTexture(tex_circle, NULL, px, 64 * 4);
		SDL_SetTextureBlendMode(tex_circle, SDL_BLENDMODE_BLEND);
	}
}

static void circle(int cx, int cy, int r, Uint32 rgb, Uint8 a)
{
	SDL_Rect d = { cx - r, cy - r, 2 * r, 2 * r };
	if (!tex_circle)
		return;
	SDL_SetTextureColorMod(tex_circle, (rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
	SDL_SetTextureAlphaMod(tex_circle, a);
	SDL_RenderCopy(ren, tex_circle, NULL, &d);
}

/* the PlayStation buttons of the footer: buttons.bmp beside the font, one picture after another (buttons/make_buttons.c) */
enum { G_CROSS, G_CIRCLE, G_SQUARE, G_TRIANGLE, G_START, G_L1, G_R1, G_L2R2 };
#define BUTTON_CELL 54
#define BUTTON_H 40
static const int button_widths[] = { 38, 38, 38, 38, 48, 54, 54, 46, 46 };	/* L2 and R2 are two pictures */
static SDL_Texture *tex_buttons;

static void load_buttons(const char *font_file)
{
	char p[400];
	const char *slash = strrchr(font_file, '/');
	SDL_Surface *s;
	snprintf(p, sizeof(p), "%.*sbuttons.bmp", slash ? (int)(slash - font_file + 1) : 0, font_file);
	s = SDL_LoadBMP(p);
	if (s && s->w == BUTTON_CELL * 9 && s->h == BUTTON_H)
		tex_buttons = SDL_CreateTextureFromSurface(ren, s);
	if (tex_buttons)
		SDL_SetTextureBlendMode(tex_buttons, SDL_BLENDMODE_BLEND);
	else
		logmsg("buttons: %s not used: %s", p, SDL_GetError());
	SDL_FreeSurface(s);
}

static int button_picture(int cell, int x, int y)
{
	SDL_Rect from = { cell * BUTTON_CELL, 0, button_widths[cell], BUTTON_H }, to = { x, y, button_widths[cell], BUTTON_H };
	SDL_RenderCopy(ren, tex_buttons, &from, &to);
	return button_widths[cell];
}

static int glyph(int kind, int x, int y)
{
	int cx = x + 15, cy = y + 15;
	const char *word = kind == G_START ? "START" : kind == G_L1 ? "L1" : kind == G_R1 ? "R1" : kind == G_L2R2 ? "L2/R2" : NULL;

	if (tex_buttons) {
		int w = button_picture(kind, x, y - 7);
		if (kind == G_L2R2)
			w += 2 + button_picture(kind + 1, x + w + 2, y - 7);
		return w;
	}
	/* without the pictures: plain ones */
	if (word) {
		int w = text_width(word, 18) + 18;
		fill(x, y + 3, w, 24, 0x2a3a66, 255);
		draw_text(word, 18, x + w / 2, y + 3, C_TEXT, 1);
		return w;
	}
	circle(cx, cy, 15, 0x2a3a66, 255);
	switch (kind) {
	case G_CROSS:
		line(cx - 6, cy - 6, cx + 6, cy + 6, 3, 0x8fb8ff);
		line(cx - 6, cy + 6, cx + 6, cy - 6, 3, 0x8fb8ff);
		break;
	case G_CIRCLE:
		circle(cx, cy, 8, 0xff7a7a, 255);
		circle(cx, cy, 5, 0x2a3a66, 255);
		break;
	case G_SQUARE:
		outline(cx - 6, cy - 6, 13, 13, 2, 0xf2a0d8, 255);
		break;
	case G_TRIANGLE:
		line(cx, cy - 7, cx - 7, cy + 5, 2, 0x6fe0a0);
		line(cx, cy - 7, cx + 7, cy + 5, 2, 0x6fe0a0);
		line(cx - 7, cy + 5, cx + 7, cy + 5, 2, 0x6fe0a0);
		break;
	}
	return 30;
}

/* "X:Select|O:Back|S:Delete|T:Shift|P:Done|L:..|R:.." */
static void draw_hints(const char *spec)
{
	char buf[256], *tok, *save = NULL;
	int x = 62;

	snprintf(buf, sizeof(buf), "%s", spec);
	for (tok = strtok_r(buf, "|", &save); tok; tok = strtok_r(NULL, "|", &save)) {
		int kind;
		switch (tok[0]) {
		case 'X': kind = G_CROSS; break;
		case 'O': kind = G_CIRCLE; break;
		case 'S': kind = G_SQUARE; break;
		case 'T': kind = G_TRIANGLE; break;
		case 'P': kind = G_START; break;
		case 'L': kind = G_L1; break;
		case 'R': kind = G_R1; break;
		case '2': kind = G_L2R2; break;
		default: continue;
		}
		x += glyph(kind, x, 668) + 8;
		draw_text(tok + 2, 22, x, 670, C_DIM, 0);
		x += text_width(tok + 2, 22) + 26;
	}
}

static void draw_lock(int x, int y, Uint32 rgb)
{
	outline(x + 4, y + 2, 12, 14, 3, rgb, 255);
	fill(x, y + 12, 20, 14, rgb, 255);
}

static void draw_header(void)
{
	fill(0, 0, W, H, C_BG, 255);
	fill(0, 0, W, 104, C_BAND, 255);
	fill(0, 104, W, 3, C_ACCENT, 255);
	draw_text("Wi-Fi Fix", 46, 64, 16, C_ACCENT, 0);
	draw_text("Wi-Fi settings and the driver for RTL8188EU sticks  -  by Cobain Lee", 22, 66, 70, C_DIM, 0);
	draw_text("v" VERSION, 22, W - 64, 70, C_DIM, 2);
}

/* ------------------------------------------------------------------------------------------------ test script */
struct scripted { Uint32 at; int value; char file[200]; };
static struct scripted keys[64], shots[32];
static int nkeys, nshots, next_key, next_shot;
static Uint32 quit_at;

/* buttons */
enum { BN_NONE, BN_UP, BN_DOWN, BN_LEFT, BN_RIGHT, BN_OK, BN_BACK, BN_SQUARE, BN_TRIANGLE, BN_START, BN_L1, BN_R1, BN_L2, BN_R2 };

static int button_of_name(const char *s)
{
	static const char *names[] = { "", "up", "down", "left", "right", "ok", "back", "square", "triangle", "start",
				       "l1", "r1", "l2", "r2" };
	int i;
	for (i = 1; i < (int)(sizeof(names) / sizeof(names[0])); i++)
		if (strcmp(s, names[i]) == 0)
			return i;
	return BN_NONE;
}

static int parse_script(const char *spec, struct scripted *out, int max, int is_key)
{
	char buf[4096], *tok, *save = NULL;
	int n = 0;

	if (spec == NULL)
		return 0;
	snprintf(buf, sizeof(buf), "%s", spec);
	for (tok = strtok_r(buf, ",", &save); tok && n < max; tok = strtok_r(NULL, ",", &save)) {
		char *colon = strchr(tok, ':');
		if (colon == NULL)
			continue;
		*colon = 0;
		out[n].at = (Uint32)atoi(tok);
		if (is_key)
			out[n].value = button_of_name(colon + 1);
		else
			snprintf(out[n].file, sizeof(out[n].file), "%s", colon + 1);
		n++;
	}
	return n;
}

/* ------------------------------------------------------------------------------------------------ input */
static int queue[32], qhead, qtail;
static int dpad[5];		/* by BN_UP..BN_RIGHT */
static int stick_x, stick_y;
static int trigger_down[2];
static int held_dir;
static Uint32 held_next;

static void push_button(int b)
{
	int next = (qtail + 1) % 32;
	if (next != qhead) {
		queue[qtail] = b;
		qtail = next;
	}
}

static int dpad_of_controller(int b)
{
	switch (b) {
	case SDL_CONTROLLER_BUTTON_DPAD_UP: return BN_UP;
	case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return BN_DOWN;
	case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return BN_LEFT;
	case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return BN_RIGHT;
	}
	return BN_NONE;
}

static int dpad_of_key(SDL_Keycode k)
{
	switch (k) {
	case SDLK_UP: return BN_UP;
	case SDLK_DOWN: return BN_DOWN;
	case SDLK_LEFT: return BN_LEFT;
	case SDLK_RIGHT: return BN_RIGHT;
	}
	return BN_NONE;
}

static void update_held(Uint32 now)
{
	int dir = BN_NONE, i;
	for (i = BN_UP; i <= BN_RIGHT; i++)
		if (dpad[i])
			dir = i;
	if (dir == BN_NONE) {
		if (stick_y < -16000)
			dir = BN_UP;
		else if (stick_y > 16000)
			dir = BN_DOWN;
		else if (stick_x < -16000)
			dir = BN_LEFT;
		else if (stick_x > 16000)
			dir = BN_RIGHT;
	}
	if (dir != held_dir) {
		held_dir = dir;
		if (dir != BN_NONE) {
			push_button(dir);
			held_next = now + 380;
		}
	} else if (dir != BN_NONE && (Sint32)(now - held_next) >= 0) {
		push_button(dir);
		held_next = now + 85;
	}
}

/* ------------------------------------------------------------------------------------------------ wpa_supplicant control */
struct wpa { int fd; char local[108]; };
static struct wpa ctl = { -1, "" }, mon = { -1, "" };
static int wpa_up;		/* both sockets open */
static void (*event_sink)(const char *event);

static char iface[32], driver[48];
static int have_iface, wext_only;

static void wpa_close(struct wpa *w)
{
	if (w->fd >= 0)
		close(w->fd);
	w->fd = -1;
	if (w->local[0])
		unlink(w->local);
	w->local[0] = 0;
}

static int wpa_open(struct wpa *w)
{
	static int counter;
	struct sockaddr_un a;

	wpa_close(w);
	w->fd = socket(AF_UNIX, SOCK_DGRAM, 0);
	if (w->fd < 0)
		return 0;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	snprintf(w->local, sizeof(w->local), "%s/abwifi-%d-%d", run_dir, (int)getpid(), counter++);
	unlink(w->local);
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", w->local);
	if (bind(w->fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		goto fail;
	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	snprintf(a.sun_path, sizeof(a.sun_path), "%s/%s", ctrl_dir, iface);
	if (connect(w->fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		goto fail;
	return 1;
fail:
	wpa_close(w);
	return 0;
}

/* a request and its reply; events (a "<" message) are skipped. -1: no answer */
static int wpa_request(struct wpa *w, const char *cmd, char *reply, size_t n, int timeout_ms)
{
	char junk[256];
	Uint32 end;

	if (w->fd < 0)
		return -1;
	while (recv(w->fd, junk, sizeof(junk), MSG_DONTWAIT) > 0)
		;		/* a late reply to an earlier request that timed out */
	if (send(w->fd, cmd, strlen(cmd), 0) < 0)
		return -1;
	end = SDL_GetTicks() + timeout_ms;
	for (;;) {
		struct pollfd p = { w->fd, POLLIN, 0 };
		int left = (int)(end - SDL_GetTicks()), r;
		ssize_t k;
		if (left <= 0)
			return -1;
		r = poll(&p, 1, left);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		k = recv(w->fd, reply, n - 1, 0);
		if (k < 0)
			return -1;
		reply[k] = 0;
		if (k > 0 && reply[0] == '<')
			continue;
		return (int)k;
	}
}

static int socket_exists(void)
{
	char path[256];
	struct stat st;
	snprintf(path, sizeof(path), "%s/%s", ctrl_dir, iface);
	return stat(path, &st) == 0 && S_ISSOCK(st.st_mode);
}

static void wpa_disconnect(void)
{
	wpa_close(&ctl);
	wpa_close(&mon);
	wpa_up = 0;
}

static int wpa_connect(void)
{
	char r[64];

	if (!have_iface || !socket_exists())
		return 0;
	if (!wpa_open(&ctl) || wpa_request(&ctl, "PING", r, sizeof(r), 1000) < 0 || strncmp(r, "PONG", 4) != 0) {
		wpa_disconnect();
		return 0;
	}
	if (!wpa_open(&mon) || wpa_request(&mon, "ATTACH", r, sizeof(r), 1000) < 0 || strncmp(r, "OK", 2) != 0) {
		wpa_disconnect();
		return 0;
	}
	wpa_up = 1;
	return 1;
}

static int wpa_cmd(const char *cmd, char *reply, size_t n)
{
	int r;
	if (!wpa_up && !wpa_connect())
		return -1;
	r = wpa_request(&ctl, cmd, reply, n, 2500);
	if (r < 0) {
		logmsg("wpa_supplicant did not answer %s", cmd);
		wpa_disconnect();
	}
	return r;
}

static int wpa_ok(const char *cmd)
{
	char r[128];
	int ok = wpa_cmd(cmd, r, sizeof(r)) >= 0 && strncmp(r, "OK", 2) == 0;
	if (!ok)
		logmsg("%s: %s", cmd, wpa_up ? r : "(no answer)");
	return ok;
}

/* the monitor's events, to whoever listens (the scan, the connection) */
static void drain_events(void)
{
	char buf[2048];
	ssize_t k;

	if (mon.fd < 0)
		return;
	while ((k = recv(mon.fd, buf, sizeof(buf) - 1, MSG_DONTWAIT)) > 0) {
		char *text = buf;
		buf[k] = 0;
		if (text[0] == '<') {
			char *e = strchr(text, '>');
			if (e)
				text = e + 1;
		}
		if (event_sink)
			event_sink(text);
	}
	if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
		wpa_disconnect();
}

/* "key=value" lines */
static int kv(const char *text, const char *key, char *out, size_t n)
{
	size_t kl = strlen(key);
	const char *p = text;

	while (p && *p) {
		if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
			const char *v = p + kl + 1, *e = strchr(v, '\n');
			size_t l = e ? (size_t)(e - v) : strlen(v);
			if (l >= n)
				l = n - 1;
			memcpy(out, v, l);
			out[l] = 0;
			return 1;
		}
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	out[0] = 0;
	return 0;
}

/* wpa_supplicant's SSIDs come escaped (\xNN, \\, \"): the bytes */
static int unescape(const char *in, char *out, size_t n)
{
	size_t o = 0;
	while (*in && o + 1 < n) {
		if (in[0] == '\\' && in[1]) {
			in++;
			switch (*in) {
			case 'x':
				if (isxdigit((unsigned char)in[1]) && isxdigit((unsigned char)in[2])) {
					char hex[3] = { in[1], in[2], 0 };
					out[o++] = (char)strtol(hex, NULL, 16);
					in += 3;
					continue;
				}
				out[o++] = 'x';
				break;
			case 'n': out[o++] = '\n'; break;
			case 'r': out[o++] = '\r'; break;
			case 't': out[o++] = '\t'; break;
			case 'e': out[o++] = 27; break;
			default: out[o++] = *in; break;
			}
			in++;
		} else {
			out[o++] = *in++;
		}
	}
	out[o] = 0;
	return (int)o;
}

static void hex_of(const char *bytes, int len, char *out, size_t n)
{
	int i;
	out[0] = 0;
	for (i = 0; i < len && (size_t)(i * 2 + 2) < n; i++)
		sprintf(out + i * 2, "%02x", (unsigned char)bytes[i]);
}

/* ------------------------------------------------------------------------------------------------ programs */
static pid_t bg_pids[8];

static pid_t spawn(char *const argv[], const char *out_file)
{
	pid_t pid = fork();
	if (pid == 0) {
		int fd = open(out_file ? out_file : "/dev/null", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) {
			dup2(fd, 1);
			dup2(fd, 2);
			close(fd);
		}
		execvp(argv[0], argv);
		_exit(127);
	}
	return pid;
}

static void spawn_background(char *const argv[])
{
	int i;
	pid_t pid = spawn(argv, NULL);
	for (i = 0; i < 8 && pid > 0; i++)
		if (bg_pids[i] == 0) {
			bg_pids[i] = pid;
			break;
		}
}

static void reap_background(void)
{
	int i, st;
	for (i = 0; i < 8; i++)
		if (bg_pids[i] > 0 && waitpid(bg_pids[i], &st, WNOHANG) == bg_pids[i])
			bg_pids[i] = 0;
}

static void dhcp_rebind(void)
{
	char *argv[] = { "dhcpcd", "-n", iface, NULL };
	logmsg("dhcpcd -n %s", iface);
	spawn_background(argv);
}

/* ------------------------------------------------------------------------------------------------ the frame */
static void (*cur_draw)(void);
static Uint32 t0;
static Uint32 script_now, script_step = 40;	/* the scripts' clock: at most 40 ms a frame (AB_STEP_MS), so a slow PC skips nothing */

static void present(void)
{
	static Uint32 last;
	Uint32 t = SDL_GetTicks();
	script_now += last && t - last > script_step ? script_step : last ? t - last : 0;
	last = t;
	if (next_shot < nshots && script_now >= shots[next_shot].at) {
		SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
		if (s && SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0)
			SDL_SaveBMP(s, shots[next_shot].file);
		SDL_FreeSurface(s);
		next_shot++;
	}
	SDL_RenderPresent(ren);
	SDL_Delay(12);
}

/* everything that comes in: the pads, the keys, the script, the events. One button, or BN_NONE */
static int pump(void)
{
	SDL_Event ev;
	Uint32 now = SDL_GetTicks();
	int b;

	while (SDL_PollEvent(&ev)) {
		switch (ev.type) {
		case SDL_QUIT:
			quit_requested = 1;
			break;
		case SDL_CONTROLLERDEVICEADDED:
			if (SDL_GameControllerOpen(ev.cdevice.which))
				logmsg("pad: %s", SDL_GameControllerNameForIndex(ev.cdevice.which));
			break;
		case SDL_CONTROLLERDEVICEREMOVED:
			logmsg("pad: gone");
			break;
		case SDL_CONTROLLERBUTTONDOWN:
		case SDL_CONTROLLERBUTTONUP: {
			int down = ev.type == SDL_CONTROLLERBUTTONDOWN, d = dpad_of_controller(ev.cbutton.button);
			if (d != BN_NONE) {
				dpad[d] = down;
				break;
			}
			if (!down)
				break;
			switch (ev.cbutton.button) {
			case SDL_CONTROLLER_BUTTON_A: push_button(BN_OK); break;
			case SDL_CONTROLLER_BUTTON_B: push_button(BN_BACK); break;
			case SDL_CONTROLLER_BUTTON_X: push_button(BN_SQUARE); break;
			case SDL_CONTROLLER_BUTTON_Y: push_button(BN_TRIANGLE); break;
			case SDL_CONTROLLER_BUTTON_START: push_button(BN_START); break;
			case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: push_button(BN_L1); break;
			case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: push_button(BN_R1); break;
			}
			break;
		}
		case SDL_CONTROLLERAXISMOTION:
			if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX)
				stick_x = ev.caxis.value;
			else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY)
				stick_y = ev.caxis.value;
			else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
				int t = ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT, down = ev.caxis.value > 16000;
				if (down && !trigger_down[t])
					push_button(t ? BN_R2 : BN_L2);
				trigger_down[t] = down;
			}
			break;
		case SDL_KEYDOWN:
		case SDL_KEYUP: {
			int down = ev.type == SDL_KEYDOWN, d = dpad_of_key(ev.key.keysym.sym);
			if (d != BN_NONE) {
				dpad[d] = down;
				break;
			}
			if (!down || ev.key.repeat)
				break;
			switch (ev.key.keysym.sym) {
			case SDLK_RETURN: case SDLK_KP_ENTER: push_button(BN_OK); break;
			case SDLK_ESCAPE: push_button(BN_BACK); break;
			case SDLK_BACKSPACE: push_button(BN_SQUARE); break;
			case SDLK_TAB: push_button(BN_TRIANGLE); break;
			case SDLK_F1: push_button(BN_START); break;
			case SDLK_PAGEUP: push_button(BN_L1); break;
			case SDLK_PAGEDOWN: push_button(BN_R1); break;
			case SDLK_HOME: push_button(BN_L2); break;
			case SDLK_END: push_button(BN_R2); break;
			}
			break;
		}
		}
	}
	update_held(now);
	while (next_key < nkeys && script_now >= keys[next_key].at)
		push_button(keys[next_key++].value);
	if (quit_at && script_now >= quit_at)
		quit_requested = 1;
	drain_events();
	reap_background();
	if (qhead == qtail)
		return BN_NONE;
	b = queue[qhead];
	qhead = (qhead + 1) % 32;
	return b;
}

/* ------------------------------------------------------------------------------------------------ busy */
static char busy_msg[200];
static int busy_cancellable;

static void draw_busy_overlay(void)
{
	Uint32 now = SDL_GetTicks();
	int i, bw = 720, bx = (W - bw) / 2, by = 270;

	fill(0, 0, W, H, 0x000000, 150);
	fill(bx, by, bw, 180, C_PANEL, 255);
	outline(bx, by, bw, 180, 2, C_ACCENT, 255);
	for (i = 0; i < 12; i++) {
		float a = i * 6.2831853f / 12;
		int phase = (int)((now / 80 + 12 - i) % 12);
		Uint8 alpha = (Uint8)(255 - phase * 18);
		circle(bx + 70 + (int)(SDL_cosf(a) * 26), by + 90 + (int)(SDL_sinf(a) * 26), 5, C_ACCENT, alpha);
	}
	draw_text_fit(busy_msg, 28, bx + 130, by + 56, bw - 160, C_TEXT, 0);
	if (busy_cancellable) {
		int x = bx + 130;
		x += glyph(G_CIRCLE, x, by + 108) + 10;
		draw_text("Stop", 22, x, by + 110, C_DIM, 0);
	} else {
		draw_text("Please wait", 22, bx + 130, by + 110, C_DIM, 0);
	}
}

/* one frame of a wait: 0 once Circle stopped it (cancellable only) */
static int busy_frame(const char *msg, int cancellable)
{
	int b;
	snprintf(busy_msg, sizeof(busy_msg), "%s", msg);
	busy_cancellable = cancellable;
	if (cur_draw)
		cur_draw();
	else
		draw_header();
	draw_busy_overlay();
	present();
	b = pump();
	if (quit_requested)
		return 0;
	return !(cancellable && b == BN_BACK);
}

static void busy_wait_ms(const char *msg, int ms)
{
	Uint32 end = SDL_GetTicks() + ms;
	while ((Sint32)(SDL_GetTicks() - end) < 0 && busy_frame(msg, 0))
		;
}

/* ------------------------------------------------------------------------------------------------ popups */
#define WRAP_MAX 8
static char wrapped[WRAP_MAX][200];

/* the text in lines of at most maxw, broken at spaces and at \n: how many */
static int wrap(const char *s, int px, int maxw)
{
	int n = 0;

	while (*s && n < WRAP_MAX) {
		char *out = wrapped[n];
		size_t used = 0;
		out[0] = 0;
		while (*s && *s != '\n') {
			size_t word = strcspn(s, " \n"), was = used;
			if (used + word + 2 > sizeof(wrapped[0]))
				break;
			if (used)
				out[used++] = ' ';
			memcpy(out + used, s, word);
			out[used += word] = 0;
			if (was && text_width(out, px) > maxw) {
				out[was] = 0;	/* it starts the next line */
				break;
			}
			s += word;
			while (*s == ' ')
				s++;
		}
		if (*s == '\n')
			s++;
		n++;
	}
	return n;
}

static const char *pop_title;
static const char **pop_items;
static int pop_n, pop_sel;
static Uint32 pop_color = C_TEXT;
static void (*pop_under)(void);
static int pop_secret;	/* the next one shows a password: not for the log */

static void draw_popup(void)
{
	int i, bw = 640, bh, bx, by, lines;

	if (pop_under)
		pop_under();
	lines = wrap(pop_title, 28, 820);
	for (i = 0; i < lines; i++)
		if (text_width(wrapped[i], 28) + 64 > bw)
			bw = text_width(wrapped[i], 28) + 64;
	if (bw > W - 80)
		bw = W - 80;
	bh = 60 + lines * 36 + pop_n * 56, bx = (W - bw) / 2, by = (H - bh) / 2 - 20;
	fill(0, 0, W, H, 0x000000, 150);
	fill(bx, by, bw, bh, C_PANEL, 255);
	outline(bx, by, bw, bh, 2, C_ACCENT, 255);
	for (i = 0; i < lines; i++)
		draw_text_fit(wrapped[i], 28, bx + 32, by + 22 + i * 36, bw - 64, pop_color, 0);
	for (i = 0; i < pop_n; i++) {
		int y = by + 44 + lines * 36 + i * 56;
		if (i == pop_sel) {
			fill(bx + 20, y, bw - 40, 48, C_ACCENT, 60);
			fill(bx + 20, y, 5, 48, C_ACCENT, 255);
		}
		draw_text(pop_items[i], 28, bx + 44, y + 8, i == pop_sel ? 0xffffff : C_DIM, 0);
	}
	/* the screen underneath's own hints out of the way: its bar, dimmed like the rest, then the popup's */
	fill(0, H - 72, W, 72, C_BG, 255);
	fill(0, H - 72, W, 72, 0x000000, 150);
	draw_hints("X:Select|O:Back");
}

/* a choice over the current screen: its index, -1 for Back */
static int popup(const char *title, const char **items, int n, int sel)
{
	void (*under)(void) = cur_draw;
	int result = -2;

	pop_title = title;
	pop_items = items;
	pop_n = n;
	pop_sel = sel;
	pop_under = under;
	cur_draw = draw_popup;
	logmsg("asked: %s", pop_secret ? "(a password shown)" : title);
	pop_secret = 0;
	while (result == -2 && !quit_requested) {
		int b;
		draw_popup();
		present();
		b = pump();
		if (b == BN_UP)
			pop_sel = (pop_sel + n - 1) % n;
		else if (b == BN_DOWN)
			pop_sel = (pop_sel + 1) % n;
		else if (b == BN_OK)
			result = pop_sel;
		else if (b == BN_BACK)
			result = -1;
	}
	cur_draw = under;
	pop_color = C_TEXT;
	return result < 0 ? -1 : result;
}

static int confirm(const char *title)
{
	static const char *yes_no[] = { "Yes", "No" };
	return popup(title, yes_no, 2, 1) == 0;
}

/* ------------------------------------------------------------------------------------------------ on-screen keyboard */
/* AutoBleem 2's keyboard, the same layout and buttons: four pages of four rows of ten keys - letters (digits,
 * qwerty), symbols, two pages of accented letters - and a function row under them: Shift (2 columns; once for
 * a capital, twice for caps lock), the page key (2), Space (3), Backspace (1), Done (2).
 *   Pad: Cross types the key, Triangle deletes, Square is a space, L1 is Shift, R1 the next page, L2/R2 move
 *        the text cursor, Start is Done, Circle cancels. The selection wraps round the grid both ways. */
#define KB_COLS 10
#define KB_ROWS 4
#define KB_PAGES 4

static const char *const kb_pages[KB_PAGES][2][KB_ROWS][KB_COLS] = {
	/* letters */
	{ { { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
	    { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p" },
	    { "a", "s", "d", "f", "g", "h", "j", "k", "l", "'" },
	    { "z", "x", "c", "v", "b", "n", "m", ",", ".", "-" } },
	  { { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" },
	    { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P" },
	    { "A", "S", "D", "F", "G", "H", "J", "K", "L", "\"" },
	    { "Z", "X", "C", "V", "B", "N", "M", ";", ":", "_" } } },
	/* symbols: what URLs, paths and passwords need */
	{ { { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")" },
	    { "/", "\\", ":", ";", "?", "=", "+", "-", "_", "~" },
	    { "\"", "'", "`", "|", "<", ">", "[", "]", "{", "}" },
	    { ".", ",", "€", "£", "¥", "¢", "§", "°", "¿", "¡" } },
	  { { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")" },
	    { "/", "\\", ":", ";", "?", "=", "+", "-", "_", "~" },
	    { "\"", "'", "`", "|", "<", ">", "[", "]", "{", "}" },
	    { ".", ",", "€", "£", "¥", "¢", "§", "°", "¿", "¡" } } },
	/* accents: the Western and Central European letters */
	{ { { "à", "á", "â", "ä", "ã", "å", "æ", "ç", "è", "é" },
	    { "ê", "ë", "ì", "í", "î", "ï", "ñ", "ò", "ó", "ô" },
	    { "ö", "õ", "ø", "ù", "ú", "û", "ü", "ý", "ÿ", "ß" },
	    { "ą", "ć", "ę", "ł", "ń", "ś", "ź", "ż", "œ", "ð" } },
	  { { "À", "Á", "Â", "Ä", "Ã", "Å", "Æ", "Ç", "È", "É" },
	    { "Ê", "Ë", "Ì", "Í", "Î", "Ï", "Ñ", "Ò", "Ó", "Ô" },
	    { "Ö", "Õ", "Ø", "Ù", "Ú", "Û", "Ü", "Ý", "Ÿ", "ß" },
	    { "Ą", "Ć", "Ę", "Ł", "Ń", "Ś", "Ź", "Ż", "Œ", "Ð" } } },
	/* more: Czech/Slovak, Turkish, Romanian, Hungarian, Nordic */
	{ { { "č", "ď", "ě", "ň", "ř", "š", "ť", "ů", "ž", "ľ" },
	    { "ĺ", "ŕ", "ş", "ğ", "ı", "ș", "ț", "ă", "ő", "ű" },
	    { "þ", "ā", "ē", "ī", "ō", "ū", "ė", "į", "ų", "ģ" },
	    { "ķ", "ļ", "ņ", "«", "»", "„", "“", "”", "…", "·" } },
	  { { "Č", "Ď", "Ě", "Ň", "Ř", "Š", "Ť", "Ů", "Ž", "Ľ" },
	    { "Ĺ", "Ŕ", "Ş", "Ğ", "I", "Ș", "Ț", "Ă", "Ő", "Ű" },
	    { "Þ", "Ā", "Ē", "Ī", "Ō", "Ū", "Ė", "Į", "Ų", "Ģ" },
	    { "Ķ", "Ļ", "Ņ", "«", "»", "„", "“", "”", "…", "·" } } },
};
static const char *const kb_page_key[KB_PAGES] = { "?123", "àé", "čş", "abc" };
static const char *const kb_page_name[KB_PAGES] = { "Symbols", "Accented letters", "More accents", "Letters" };

enum { K_CHAR, K_SHIFT, K_PAGE, K_SPACE, K_BACKSPACE, K_DONE };
enum { SHIFT_OFF, SHIFT_ONCE, SHIFT_LOCK };
struct keycap { int kind; const char *text; int first, span; };

static int kb_page, kb_row, kb_col, kb_shift;
static char kb_text[160], kb_title[160], kb_note[160];
static size_t kb_cursor, kb_max;
static Uint32 kb_note_color;

/* the key under (row, column): row 4 is the function row - Shift 0-1, Page 2-3, Space 4-6, Backspace 7, Done 8-9 */
static struct keycap kb_key_at(int row, int col)
{
	static const struct { int kind, first, span; } fn[] = {
		{ K_SHIFT, 0, 2 }, { K_PAGE, 2, 2 }, { K_SPACE, 4, 3 }, { K_BACKSPACE, 7, 1 }, { K_DONE, 8, 2 },
	};
	struct keycap cap = { K_CHAR, "", col, 1 };
	int i;
	if (row < KB_ROWS) {
		cap.text = kb_pages[kb_page][kb_shift != SHIFT_OFF][row][col];
		return cap;
	}
	for (i = 0; i < 5; i++)
		if (col >= fn[i].first && col < fn[i].first + fn[i].span) {
			cap.kind = fn[i].kind;
			cap.first = fn[i].first;
			cap.span = fn[i].span;
			cap.text = fn[i].kind == K_SPACE ? " " : "";
		}
	return cap;
}

/* UTF-8: the start of the character before / after a byte offset */
static size_t kb_prev(size_t at)
{
	if (at == 0)
		return 0;
	at--;
	while (at > 0 && ((unsigned char)kb_text[at] & 0xc0) == 0x80)
		at--;
	return at;
}

static size_t kb_next(size_t at)
{
	size_t l = strlen(kb_text);
	if (at >= l)
		return l;
	at++;
	while (at < l && ((unsigned char)kb_text[at] & 0xc0) == 0x80)
		at++;
	return at;
}

static void kb_type(const char *s)
{
	size_t l = strlen(kb_text), n = strlen(s);
	if (n == 0)
		return;
	if (l + n > kb_max || l + n + 1 > sizeof(kb_text)) {
		kb_note_color = C_WARN;
		snprintf(kb_note, sizeof(kb_note), "That is as long as it can be");
		return;
	}
	memmove(kb_text + kb_cursor + n, kb_text + kb_cursor, l - kb_cursor + 1);
	memcpy(kb_text + kb_cursor, s, n);
	kb_cursor += n;
	if (kb_shift == SHIFT_ONCE)
		kb_shift = SHIFT_OFF;
	kb_note[0] = 0;
}

static void kb_backspace(void)
{
	size_t from = kb_prev(kb_cursor);
	if (kb_cursor == 0)
		return;
	memmove(kb_text + from, kb_text + kb_cursor, strlen(kb_text) - kb_cursor + 1);
	kb_cursor = from;
	kb_note[0] = 0;
}

/* round the grid both ways; on the function row a step is a key, going up or down keeps the column */
static void kb_move(int dx, int dy)
{
	if (dy) {
		kb_row = (kb_row + dy + KB_ROWS + 1) % (KB_ROWS + 1);
		if (kb_row == KB_ROWS)
			kb_col = kb_key_at(kb_row, kb_col).first;
	}
	if (dx) {
		if (kb_row == KB_ROWS) {
			struct keycap cap = kb_key_at(kb_row, kb_col);
			kb_col = dx > 0 ? cap.first + cap.span : cap.first - 1;
			kb_col = (kb_col + KB_COLS) % KB_COLS;
			kb_col = kb_key_at(kb_row, kb_col).first;
		} else {
			kb_col = (kb_col + dx + KB_COLS) % KB_COLS;
		}
	}
}

#define KB_FIELD_X 124
#define KB_FIELD_W 1032
#define KB_FIELD_Y 170
#define KB_KEY_W 96
#define KB_KEY_H 64
#define KB_GAP 8
#define KB_GRID_Y 260

static void kb_draw_key(SDL_Rect r, struct keycap cap, int selected)
{
	int lit = cap.kind == K_SHIFT && kb_shift != SHIFT_OFF, cx = r.x + r.w / 2, cy = r.y + r.h / 2, i;

	if (selected) {
		fill(r.x, r.y, r.w, r.h, C_TEXT, 60);
		outline(r.x, r.y, r.w, r.h, 1, C_TEXT, 255);
	} else {
		fill(r.x, r.y, r.w, r.h, 0xffffff, lit ? 50 : cap.kind != K_CHAR ? 8 : 18);
		outline(r.x, r.y, r.w, r.h, 1, C_DIM, 110);
	}
	switch (cap.kind) {
	case K_CHAR:
		draw_text(cap.text, 30, cx, cy - 20, C_TEXT, 1);
		break;
	case K_SPACE:
		draw_text("Space", 22, cx, cy - 15, C_TEXT, 1);
		break;
	case K_DONE:
		draw_text("Confirm", 22, cx, cy - 15, C_TEXT, 1);
		break;
	case K_PAGE:
		draw_text(kb_page_key[kb_page], 22, cx, cy - 15, C_TEXT, 1);
		break;
	case K_SHIFT:	/* an arrow up; a bar under it for caps lock */
		for (i = 0; i < 9; i++)
			fill(cx - i, cy - 12 + i, 2 * i + 1, 1, C_TEXT, 255);
		fill(cx - 4, cy - 3, 9, 9, C_TEXT, 255);
		if (kb_shift == SHIFT_LOCK)
			fill(cx - 8, cy + 9, 17, 3, C_TEXT, 255);
		break;
	case K_BACKSPACE:	/* an arrow left */
		for (i = 0; i < 9; i++)
			fill(cx - 12 + i, cy - i, 1, 2 * i + 1, C_TEXT, 255);
		fill(cx - 3, cy - 3, 15, 7, C_TEXT, 255);
		break;
	}
}

static void draw_keyboard(void)
{
	SDL_Rect clip = { KB_FIELD_X + 2, KB_FIELD_Y + 2, KB_FIELD_W - 4, 52 };
	char before[sizeof(kb_text)];
	int r, c, bw, scroll, tx;

	draw_header();
	draw_text_fit(kb_title, 28, KB_FIELD_X, 124, KB_FIELD_W, C_TEXT, 0);
	/* the field: the text scrolled so the caret stays in view */
	fill(KB_FIELD_X, KB_FIELD_Y, KB_FIELD_W, 56, 0xffffff, 14);
	outline(KB_FIELD_X, KB_FIELD_Y, KB_FIELD_W, 56, 1, C_DIM, 160);
	memcpy(before, kb_text, kb_cursor);
	before[kb_cursor] = 0;
	bw = text_width(before, 30);
	scroll = bw - (KB_FIELD_W - 40) > 0 ? bw - (KB_FIELD_W - 40) : 0;
	tx = KB_FIELD_X + 16 - scroll;
	SDL_RenderSetClipRect(ren, &clip);
	draw_text(kb_text, 30, tx, KB_FIELD_Y + 8, C_TEXT, 0);
	if ((SDL_GetTicks() / 500) % 2 == 0)
		fill(tx + 1 + bw, KB_FIELD_Y + 12, 2, 32, C_TEXT, 255);
	SDL_RenderSetClipRect(ren, NULL);
	if (kb_note[0])
		draw_text(kb_note, 20, KB_FIELD_X, KB_FIELD_Y + 60, kb_note_color, 0);
	/* the keys */
	for (r = 0; r <= KB_ROWS; r++)
		for (c = 0; c < KB_COLS;) {
			struct keycap cap = kb_key_at(r, c);
			SDL_Rect k = { KB_FIELD_X + c * (KB_KEY_W + KB_GAP), KB_GRID_Y + r * (KB_KEY_H + KB_GAP),
				       KB_KEY_W * cap.span + KB_GAP * (cap.span - 1), KB_KEY_H };
			kb_draw_key(k, cap, r == kb_row && kb_key_at(kb_row, kb_col).first == cap.first);
			c += cap.span;
		}
	{
		char hints[256];
		snprintf(hints, sizeof(hints), "X:Select|T:Backspace|S:Space|L:Shift|R:%s|2:Move cursor|P:Confirm|O:Cancel",
			 kb_page_name[kb_page]);
		draw_hints(hints);
	}
}

/* validate: 0 text, 1 a WPA password (8-63 characters, or 64 hex digits), 2 a WEP key */
static int kb_valid(int kind)
{
	size_t l = strlen(kb_text), i;
	int hex = 1;
	for (i = 0; i < l; i++)
		if (!isxdigit((unsigned char)kb_text[i]))
			hex = 0;
	if (kind == 0)
		return l > 0;
	if (kind == 1)
		return (l >= 8 && l <= 63) || (l == 64 && hex);
	return l == 5 || l == 13 || ((l == 10 || l == 26) && hex);
}

static int kb_confirm(int kind)
{
	if (kb_valid(kind))
		return 1;
	kb_note_color = C_ERR;
	if (kind == 1)
		snprintf(kb_note, sizeof(kb_note), "The password needs 8 to 63 characters");
	else if (kind == 2)
		snprintf(kb_note, sizeof(kb_note), "Not a WEP key: 5 or 13 characters, or 10 or 26 hex digits");
	else
		snprintf(kb_note, sizeof(kb_note), "Type something first");
	return 0;
}

/* the text typed; 1 when confirmed, 0 cancelled */
static int keyboard(const char *title, char *buf, size_t maxlen, int kind)
{
	void (*under)(void) = cur_draw;
	int result = -1;

	snprintf(kb_title, sizeof(kb_title), "%s", title);
	snprintf(kb_text, sizeof(kb_text), "%s", buf);
	kb_max = maxlen < sizeof(kb_text) - 1 ? maxlen : sizeof(kb_text) - 1;
	kb_cursor = strlen(kb_text);	/* the cursor starts at the end of the text */
	kb_page = 0;
	kb_row = 1;
	kb_col = 0;
	kb_shift = SHIFT_OFF;
	if (kind == 1)
		snprintf(kb_note, sizeof(kb_note), "8 to 63 characters - upper and lower case are different");
	else if (kind == 2)
		snprintf(kb_note, sizeof(kb_note), "A WEP key: 5 or 13 characters, or 10 or 26 hexadecimal digits");
	else
		kb_note[0] = 0;
	kb_note_color = C_DIM;
	cur_draw = draw_keyboard;
	while (result < 0 && !quit_requested) {
		int b;
		draw_keyboard();
		present();
		b = pump();
		switch (b) {
		case BN_UP: kb_move(0, -1); break;
		case BN_DOWN: kb_move(0, 1); break;
		case BN_LEFT: kb_move(-1, 0); break;
		case BN_RIGHT: kb_move(1, 0); break;
		case BN_TRIANGLE: kb_backspace(); break;
		case BN_SQUARE: kb_type(" "); break;
		case BN_L1: kb_shift = (kb_shift + 1) % 3; break;
		case BN_R1: kb_page = (kb_page + 1) % KB_PAGES; break;
		case BN_L2: kb_cursor = kb_prev(kb_cursor); break;
		case BN_R2: kb_cursor = kb_next(kb_cursor); break;
		case BN_START:
			if (kb_confirm(kind))
				result = 1;
			break;
		case BN_BACK:
			result = 0;
			break;
		case BN_OK: {
			struct keycap cap = kb_key_at(kb_row, kb_col);
			switch (cap.kind) {
			case K_CHAR: case K_SPACE: kb_type(cap.text); break;
			case K_SHIFT: kb_shift = (kb_shift + 1) % 3; break;
			case K_PAGE: kb_page = (kb_page + 1) % KB_PAGES; break;
			case K_BACKSPACE: kb_backspace(); break;
			case K_DONE:
				if (kb_confirm(kind))
					result = 1;
				break;
			}
			break;
		}
		}
	}
	cur_draw = under;
	if (result == 1) {
		snprintf(buf, maxlen + 1, "%s", kb_text);
		return 1;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ lists */
struct row {
	char left[128];
	char tag[72];
	char right[40];
	Uint32 color, tag_color;
	int lock;
};

static const char *ls_title, *ls_hints, *ls_empty;
static struct row *ls_rows;
static int ls_n, ls_sel, ls_top;
#define LS_VISIBLE 9

static void draw_list(void)
{
	int i;
	char count[32];

	draw_header();
	draw_text(ls_title, 32, 64, 122, C_TEXT, 0);
	if (ls_n > LS_VISIBLE) {
		snprintf(count, sizeof(count), "%d of %d", ls_sel + 1, ls_n);
		draw_text(count, 22, W - 64, 130, C_DIM, 2);
	}
	fill(48, 170, W - 96, LS_VISIBLE * 52 + 12, C_PANEL, 255);
	if (ls_n == 0)
		draw_text(ls_empty, 28, W / 2, 380, C_DIM, 1);
	for (i = ls_top; i < ls_n && i < ls_top + LS_VISIBLE; i++) {
		struct row *r = &ls_rows[i];
		int y = 176 + (i - ls_top) * 52, x = 80, right = W - 80;
		if (i == ls_sel) {
			fill(54, y, W - 108, 50, C_ACCENT, 50);
			fill(54, y, 5, 50, C_ACCENT, 255);
		}
		if (r->lock >= 0) {
			if (r->lock)
				draw_lock(x, y + 12, C_DIM);
			x += 36;
		}
		if (r->right[0]) {
			draw_text(r->right, 22, right, y + 13, C_DIM, 2);
			right -= 110;
		}
		if (r->tag[0]) {
			draw_text(r->tag, 22, right, y + 13, r->tag_color, 2);
			right -= text_width(r->tag, 22) + 20;
		}
		draw_text_fit(r->left, 28, x, y + 9, right - x - 10, i == ls_sel ? 0xffffff : r->color, 0);
	}
	if (ls_top > 0)
		draw_text("more above", 18, W / 2, 150, C_DARK, 1);
	if (ls_top + LS_VISIBLE < ls_n)
		draw_text("more below", 18, W / 2, 182 + LS_VISIBLE * 52, C_DARK, 1);
	draw_hints(ls_hints);
}

/* the list until a choice: the row (with *button OK, TRIANGLE or SQUARE) or -1 (Back) */
static int list_screen(const char *title, struct row *rows, int n, int sel, const char *hints, const char *empty,
		       int *button)
{
	void (*under)(void) = cur_draw;
	int result = -2;

	ls_title = title;
	ls_rows = rows;
	ls_n = n;
	ls_sel = sel < n ? sel : 0;
	ls_hints = hints;
	ls_empty = empty;
	ls_top = ls_sel - LS_VISIBLE / 2;
	if (ls_top > n - LS_VISIBLE)
		ls_top = n - LS_VISIBLE;
	if (ls_top < 0)
		ls_top = 0;
	cur_draw = draw_list;
	*button = BN_NONE;
	while (result == -2 && !quit_requested) {
		int b;
		draw_list();
		present();
		b = pump();
		if (n > 0 && b == BN_UP)
			ls_sel = (ls_sel + n - 1) % n;
		else if (n > 0 && b == BN_DOWN)
			ls_sel = (ls_sel + 1) % n;
		else if (n > 0 && b == BN_L1)
			ls_sel = ls_sel >= LS_VISIBLE ? ls_sel - LS_VISIBLE : 0;
		else if (n > 0 && b == BN_R1)
			ls_sel = ls_sel + LS_VISIBLE < n ? ls_sel + LS_VISIBLE : n - 1;
		else if (b == BN_OK && n > 0)
			*button = BN_OK, result = ls_sel;
		else if (b == BN_TRIANGLE || b == BN_SQUARE)
			*button = b, result = ls_sel;
		else if (b == BN_BACK)
			result = -1;
		if (ls_sel < ls_top)
			ls_top = ls_sel;
		if (ls_sel >= ls_top + LS_VISIBLE)
			ls_top = ls_sel - LS_VISIBLE + 1;
	}
	/* a choice keeps the list behind what comes next (its options, the keyboard, a scan, a connection);
	 * Back leaves it. The caller's rows stay put meanwhile (static), and the main screen takes the screen
	 * back once the caller returns. */
	cur_draw = result >= 0 ? draw_list : under;
	return result == -2 ? -1 : result;
}

/* ------------------------------------------------------------------------------------------------ the Wi-Fi itself */
struct status { char state[32], ssid[128], ip[48]; };
static struct status st;
static char msg[256];
static Uint32 msg_color;

static void set_msg(Uint32 color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void set_msg(Uint32 color, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	msg_color = color;
	logmsg("screen: %s", msg);
}

/* an outcome: told over the screen it belongs to, which stays */
static void tell(Uint32 color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void tell(Uint32 color, const char *fmt, ...)
{
	static const char *ok[] = { "OK" };
	char text[600];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	pop_color = color;
	popup(text, ok, 1, 0);
}

static int read_line_file(const char *path, char *out, size_t n)
{
	FILE *f = fopen(path, "r");
	out[0] = 0;
	if (!f)
		return 0;
	if (!fgets(out, (int)n, f))
		out[0] = 0;
	fclose(f);
	out[strcspn(out, "\r\n")] = 0;
	return out[0] != 0;
}

/* a program run to its end behind a busy frame: its exit code, -1 when it could not be run or took too long */
static int run_wait(char *const argv[], const char *out_file, const char *busy, int limit_ms)
{
	pid_t pid = spawn(argv, out_file);
	Uint32 end = SDL_GetTicks() + limit_ms;
	int status = -1;

	while (pid > 0 && waitpid(pid, &status, WNOHANG) == 0) {
		if ((Sint32)(SDL_GetTicks() - end) >= 0) {
			kill(pid, SIGKILL);
			waitpid(pid, &status, 0);
			logmsg("%s: stopped after %d s", argv[0], limit_ms / 1000);
			return -1;
		}
		busy_frame(busy, 0);
		if (quit_requested)	/* no frames any more */
			SDL_Delay(20);
	}
	return pid > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* the first wireless interface: a "wireless" or "phy80211" entry. wext only = no phy80211 */
static int find_iface(void)
{
	DIR *d = opendir(sysfs_net);
	struct dirent *e;
	int found = 0;

	if (!d)
		return 0;
	while ((e = readdir(d)) != NULL && !found) {
		char p[512], link[512];
		struct stat s;
		ssize_t l;
		int wireless, phy;
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "%s/%s/wireless", sysfs_net, e->d_name);
		wireless = stat(p, &s) == 0;
		snprintf(p, sizeof(p), "%s/%s/phy80211", sysfs_net, e->d_name);
		phy = stat(p, &s) == 0;
		if (!wireless && !phy)
			continue;
		snprintf(iface, sizeof(iface), "%s", e->d_name);
		wext_only = !phy;
		snprintf(p, sizeof(p), "%s/%s/device/driver", sysfs_net, e->d_name);
		l = readlink(p, link, sizeof(link) - 1);
		if (l > 0) {
			char *slash;
			link[l] = 0;
			slash = strrchr(link, '/');
			snprintf(driver, sizeof(driver), "%s", slash ? slash + 1 : link);
		} else {
			snprintf(driver, sizeof(driver), "?");
		}
		found = 1;
	}
	closedir(d);
	return found;
}

static int group_exists(const char *name)
{
	FILE *f = fopen("/etc/group", "r");
	char buf[512];
	size_t l = strlen(name);
	int found = 0;
	if (!f)
		return 0;
	while (!found && fgets(buf, sizeof(buf), f))
		if (strncmp(buf, name, l) == 0 && buf[l] == ':')
			found = 1;
	fclose(f);
	return found;
}

/* a configuration wpa_supplicant can start with and save to (what AutoBleem's Network screen writes) */
static void ensure_conf(void)
{
	struct stat s;
	FILE *f;
	if (stat(conf_path, &s) == 0 && s.st_size > 0)
		return;
	f = fopen(conf_path, "w");
	if (!f) {
		logmsg("cannot write %s: %s", conf_path, strerror(errno));
		return;
	}
	fprintf(f, "ctrl_interface=DIR=%s%s\nupdate_config=1\n", ctrl_dir, group_exists("netdev") ? " GROUP=netdev" : "");
	fclose(f);
	chmod(conf_path, 0600);
	logmsg("wrote an empty %s", conf_path);
}

static int supplicant_running(void)
{
	char r[16];
	struct wpa w = { -1, "" };
	int ok;
	if (!socket_exists())
		return 0;
	ok = wpa_open(&w) && wpa_request(&w, "PING", r, sizeof(r), 800) >= 0 && strncmp(r, "PONG", 4) == 0;
	wpa_close(&w);
	return ok;
}


/* the radio turned off (system.sh off): blocked, or its driver kept from loading */
static int wifi_off(void)
{
	char p[600], t[64];
	struct dirent *e;
	struct stat s;
	int off = 0;
	DIR *d;

	snprintf(p, sizeof(p), "%s/sys/class/rfkill", root);
	d = opendir(p);
	while (d && !off && (e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "%s/sys/class/rfkill/%s/type", root, e->d_name);
		if (!read_line_file(p, t, sizeof(t)) || strcmp(t, "wlan") != 0)
			continue;
		snprintf(p, sizeof(p), "%s/sys/class/rfkill/%s/soft", root, e->d_name);
		off = read_line_file(p, t, sizeof(t)) && t[0] == '1';
	}
	if (d)
		closedir(d);
	snprintf(p, sizeof(p), "%s/etc/modprobe.d/wifi-fix-off.conf", root);
	return off || (!find_iface() && stat(p, &s) == 0);
}

static int wait_supplicant(int ms)
{
	Uint32 end = SDL_GetTicks() + ms;
	while (!supplicant_running() && (Sint32)(SDL_GetTicks() - end) < 0 && busy_frame("Starting the Wi-Fi...", 0))
		;
	return wpa_connect();
}

/* wpa_supplicant as AutoBleem starts it: its network service (dhcpcd) again, whose hook does it; else by hand */
static int start_supplicant(void)
{
	char *service[] = { "systemctl", "restart", "dhclient.service", NULL };
	char out[300], dash_i[48], dash_c[300], path[256];
	char *by_hand[] = { "wpa_supplicant", "-B", dash_c, dash_i, "-Dnl80211,wext", NULL };
	char *text;

	if (supplicant_running())
		return wpa_connect();
	ensure_conf();
	snprintf(path, sizeof(path), "%s/%s", ctrl_dir, iface);
	unlink(path);	/* a dead one's socket */
	snprintf(out, sizeof(out), "%s/start.txt", run_dir);
	logmsg("dhclient.service restarted: exit %d", run_wait(service, out, "Starting the Wi-Fi...", 15000));
	if (wait_supplicant(8000))
		return 1;
	snprintf(dash_i, sizeof(dash_i), "-i%s", iface);
	snprintf(dash_c, sizeof(dash_c), "-c%s", conf_path);
	logmsg("no wpa_supplicant from it; by hand: exit %d", run_wait(by_hand, out, "Starting the Wi-Fi...", 6000));
	text = (char *)read_file(out, NULL);
	if (text) {
		char *p, *save = NULL;
		for (p = strtok_r(text, "\n", &save); p; p = strtok_r(NULL, "\n", &save))
			logmsg("  | %s", p);
		free(text);
	}
	if (!wait_supplicant(6000))
		return 0;
	dhcp_rebind();
	return 1;
}

static int radio_off;

static void read_status(void)
{
	char r[2048];

	memset(&st, 0, sizeof(st));
	if (!have_iface || radio_off || wext_only || wpa_cmd("STATUS", r, sizeof(r)) < 0)
		return;
	kv(r, "wpa_state", st.state, sizeof(st.state));
	kv(r, "ssid", st.ssid, sizeof(st.ssid));
	kv(r, "ip_address", st.ip, sizeof(st.ip));
	if (st.ip[0] == 0 && strcmp(st.state, "COMPLETED") == 0) {
		struct ifaddrs *ifa, *a;
		if (getifaddrs(&ifa) == 0) {
			for (a = ifa; a; a = a->ifa_next)
				if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET && strcmp(a->ifa_name, iface) == 0)
					inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, st.ip, sizeof(st.ip));
			freeifaddrs(ifa);
		}
	}
}

static void state_text(const struct status *s, const char **text, Uint32 *color)
{
	const char *w = s->state;
	*color = C_WARN;
	if (radio_off)
		*text = "Off", *color = C_DIM;
	else if (!have_iface)
		*text = "No Wi-Fi stick", *color = C_ERR;
	else if (wext_only)
		*text = "Needs the Wi-Fi fix", *color = C_WARN;
	else if (!wpa_up)
		*text = "Wi-Fi not running", *color = C_ERR;
	else if (strcmp(w, "COMPLETED") == 0)
		*text = s->ip[0] ? "Connected" : "Getting an address", *color = s->ip[0] ? C_OK : C_WARN;
	else if (strcmp(w, "SCANNING") == 0)
		*text = "Looking for networks";
	else if (strcmp(w, "AUTHENTICATING") == 0 || strcmp(w, "ASSOCIATING") == 0 || strcmp(w, "ASSOCIATED") == 0)
		*text = "Connecting";
	else if (strcmp(w, "4WAY_HANDSHAKE") == 0 || strcmp(w, "GROUP_HANDSHAKE") == 0)
		*text = "Checking the password";
	else if (strcmp(w, "INTERFACE_DISABLED") == 0)
		*text = "Wi-Fi is off", *color = C_ERR;
	else
		*text = "Not connected", *color = C_DIM;
}

/* --- saved networks */
struct saved { int id; char ssid[128]; char flags[64]; };

static int list_saved(struct saved *out, int max)
{
	char r[8192], *p, *save = NULL;
	int n = 0, first = 1;

	if (wpa_cmd("LIST_NETWORKS", r, sizeof(r)) < 0)
		return -1;
	for (p = strtok_r(r, "\n", &save); p && n < max; p = strtok_r(NULL, "\n", &save)) {
		char *f[4] = { 0 };
		int i = 0;
		char *q = p;
		if (first) {	/* the header */
			first = 0;
			continue;
		}
		f[i++] = q;
		while (*q && i < 4) {
			if (*q == '\t') {
				*q = 0;
				f[i++] = q + 1;
			}
			q++;
		}
		if (i < 2)
			continue;
		out[n].id = atoi(f[0]);
		snprintf(out[n].ssid, sizeof(out[n].ssid), "%s", f[1]);
		snprintf(out[n].flags, sizeof(out[n].flags), "%s", i > 3 ? f[3] : "");
		n++;
	}
	return n;
}

static int saved_id_of(const char *ssid_esc)
{
	struct saved s[32];
	int n = list_saved(s, 32), i;
	for (i = 0; i < n; i++)
		if (strcmp(s[i].ssid, ssid_esc) == 0)
			return s[i].id;
	return -1;
}

static int is_connected_to(const char *ssid_esc)
{
	return strcmp(st.state, "COMPLETED") == 0 && strcmp(st.ssid, ssid_esc) == 0;
}

/* off for good: not one that failed a moment ago ("[TEMP-DISABLED]") */
static int is_disabled(const struct saved *s)
{
	return strstr(s->flags, "[DISABLED]") != NULL;
}

/* --- what the file has of a network: wpa_supplicant tells no password */
/* a value of the file, "text" or hex, as bytes */
static int conf_bytes(const char *v, char *out, size_t n)
{
	size_t l = strlen(v), i;

	if (l >= 2 && v[0] == '"' && v[l - 1] == '"') {
		snprintf(out, n, "%.*s", (int)(l - 2), v + 1);
		return 1;
	}
	for (i = 0; i + 1 < l && i / 2 + 1 < n; i += 2) {
		char h[3] = { v[i], v[i + 1], 0 };
		if (!isxdigit((unsigned char)h[0]) || !isxdigit((unsigned char)h[1]))
			break;
		out[i / 2] = (char)strtol(h, NULL, 16);
	}
	out[i / 2] = 0;
	return i > 0 && i >= l;
}

enum { SECRET_NONE, SECRET_TEXT, SECRET_HASH };

/* the password kept for a network: as typed, or only the 64 digits made of it */
static int conf_secret(const char *ssid, char *out, size_t n)
{
	FILE *f = fopen(conf_path, "r");
	char line[400], name[200] = "", key[200] = "";
	int inside = 0, kind = SECRET_NONE;

	out[0] = 0;
	while (f && kind == SECRET_NONE && fgets(line, sizeof(line), f)) {
		char *p = line, *v;
		line[strcspn(line, "\r\n")] = 0;
		while (*p == ' ' || *p == '\t')
			p++;
		if (strncmp(p, "network={", 9) == 0) {
			inside = 1;
			name[0] = key[0] = 0;
		} else if (inside && *p == '}') {
			inside = 0;
			if (strcmp(name, ssid) == 0 && key[0]) {
				kind = key[0] == '"' ? SECRET_TEXT : SECRET_HASH;
				if (kind == SECRET_TEXT)
					conf_bytes(key, out, n);
				else
					snprintf(out, n, "%s", key);
			}
		} else if (inside && (v = strchr(p, '=')) != NULL) {
			*v++ = 0;
			if (strcmp(p, "ssid") == 0)
				conf_bytes(v, name, sizeof(name));
			else if (strcmp(p, "psk") == 0 || strcmp(p, "wep_key0") == 0)
				snprintf(key, sizeof(key), "%s", v);
		}
	}
	if (f)
		fclose(f);
	return kind;
}

/* AutoBleem's Network screen keeps the last network it was given (ssid.cfg: name, password); it is shown there again */
static int ssid_cfg_is(const char *ssid)
{
	char a[160];
	return read_line_file(ssid_cfg, a, sizeof(a)) && strcmp(a, ssid) == 0;
}

static void ssid_cfg_save(const char *ssid, const char *password)
{
	FILE *f = fopen(ssid_cfg, "w");
	if (!f)
		return;
	fprintf(f, "%s\n%s\n", ssid, password);
	fclose(f);
}

/* --- the connection, followed */
static int fw_failure;		/* 0 none */
static const char *fw_reason;
static int fw_notfound;
static const char *fw_reject;

static void follow_sink(const char *e)
{
	logmsg("event: %s", e);
	if (strstr(e, "CTRL-EVENT-SSID-TEMP-DISABLED")) {
		if (strstr(e, "reason=WRONG_KEY"))
			fw_failure = 1, fw_reason = "wrong password";
		else if (strstr(e, "reason=AUTH_FAILED"))
			fw_failure = 1, fw_reason = "the access point refused the authentication";
		else if (strstr(e, "reason=CONN_FAILED"))
			fw_failure = 1, fw_reason = "the access point refused the connection";
	} else if (strstr(e, "pre-shared key may be incorrect")) {
		fw_failure = 1, fw_reason = "wrong password";
	} else if (strstr(e, "CTRL-EVENT-NETWORK-NOT-FOUND")) {
		if (++fw_notfound >= 4)
			fw_failure = 1, fw_reason = "the network was not found";
	} else if (strstr(e, "CTRL-EVENT-ASSOC-REJECT")) {
		fw_reject = "the access point refused the connection";
	} else if (strstr(e, "CTRL-EVENT-AUTH-REJECT")) {
		fw_reject = "the access point refused the authentication";
	}
}

/* 1 connected (st filled), 0 failed (why), -1 stopped */
static int follow_connection(const char *ssid_esc, const char *shown, const char **why)
{
	Uint32 start = SDL_GetTicks(), last = 0, completed_at = 0;
	const char *stage = "Starting";
	int kicked = 0;
	char text[256];

	fw_failure = 0;
	fw_reason = NULL;
	fw_notfound = 0;
	fw_reject = NULL;
	event_sink = follow_sink;
	for (;;) {
		Uint32 now = SDL_GetTicks();
		if (now - last >= 500) {
			last = now;
			read_status();
			if (!wpa_up) {
				*why = "wpa_supplicant stopped";
				break;
			}
			if (strcmp(st.state, "COMPLETED") == 0 && strcmp(st.ssid, ssid_esc) == 0) {
				if (st.ip[0]) {
					event_sink = NULL;
					return 1;
				}
				stage = "Getting an address";
				if (!completed_at)
					completed_at = now;
				if (!kicked && now - completed_at > 7000) {
					kicked = 1;
					dhcp_rebind();
				}
			} else if (strcmp(st.state, "SCANNING") == 0) {
				stage = "Looking for the network";
			} else if (strstr(st.state, "HANDSHAKE")) {
				stage = "Checking the password";
			} else if (strstr(st.state, "ASSOC") || strstr(st.state, "AUTHENTICATING")) {
				stage = "Connecting";
			}
		}
		if (fw_failure) {
			*why = fw_reason;
			break;
		}
		if (now - start > (Uint32)(completed_at ? 40000 : 30000)) {
			if (completed_at)
				*why = "no address from the network (DHCP)";
			else if (strcmp(stage, "Checking the password") == 0)
				*why = "wrong password";
			else if (fw_reject)
				*why = fw_reject;
			else if (strcmp(stage, "Looking for the network") == 0 || strcmp(stage, "Starting") == 0)
				*why = "the network was not found";
			else
				*why = "the connection timed out";
			break;
		}
		snprintf(text, sizeof(text), "%s: %s...", shown, stage);
		if (!busy_frame(text, 1)) {
			event_sink = NULL;
			*why = "stopped";
			return -1;
		}
	}
	event_sink = NULL;
	return 0;
}

/* --- scanning */
struct net { char ssid[128]; char flags[160]; int rank; };
static struct net nets[64];
static int nnets;
static int scan_done;

static void scan_sink(const char *e)
{
	if (strstr(e, "CTRL-EVENT-SCAN-RESULTS") || strstr(e, "CTRL-EVENT-SCAN-FAILED"))
		scan_done = 1;
}

/* the connected one first, then the saved ones, then by name */
static int net_cmp(const void *a, const void *b)
{
	const struct net *x = a, *y = b;
	if (x->rank != y->rank)
		return y->rank - x->rank;
	return strcasecmp(x->ssid, y->ssid);
}

static void rank_networks(void)
{
	struct saved s[32];
	int n, i, j;

	read_status();
	n = list_saved(s, 32);
	for (i = 0; i < nnets; i++) {
		nets[i].rank = 0;
		for (j = 0; j < n; j++)
			if (strcmp(s[j].ssid, nets[i].ssid) == 0)
				nets[i].rank = 1;
		if (strcmp(st.state, "COMPLETED") == 0 && strcmp(st.ssid, nets[i].ssid) == 0)
			nets[i].rank = 2;
	}
	qsort(nets, nnets, sizeof(nets[0]), net_cmp);
}

/* 1 scanned (nets), 0 failed, -1 stopped */
static int scan_networks(void)
{
	char r[16384], *p, *save = NULL;
	Uint32 end;
	int first = 1;

	scan_done = 0;
	event_sink = scan_sink;
	if (wpa_cmd("SCAN", r, sizeof(r)) < 0) {
		event_sink = NULL;
		return 0;
	}
	if (strncmp(r, "OK", 2) != 0 && strncmp(r, "FAIL-BUSY", 9) != 0)
		logmsg("SCAN: %s", r);
	end = SDL_GetTicks() + 12000;
	while (!scan_done && (Sint32)(SDL_GetTicks() - end) < 0) {
		if (!busy_frame("Scanning for networks...", 1)) {
			event_sink = NULL;
			return -1;
		}
		if (!wpa_up)
			break;
	}
	event_sink = NULL;
	if (wpa_cmd("SCAN_RESULTS", r, sizeof(r)) < 0)
		return 0;
	nnets = 0;
	for (p = strtok_r(r, "\n", &save); p; p = strtok_r(NULL, "\n", &save)) {
		char *f[5] = { 0 }, *q = p;
		int i = 0, j, dup = -1;
		if (first) {
			first = 0;
			continue;
		}
		f[i++] = q;
		while (*q && i < 5) {
			if (*q == '\t') {
				*q = 0;
				f[i++] = q + 1;
			}
			q++;
		}
		if (i < 5 || f[4][0] == 0 || strncmp(f[4], "\\x00", 4) == 0)
			continue;	/* a hidden network */
		for (j = 0; j < nnets; j++)
			if (strcmp(nets[j].ssid, f[4]) == 0)
				dup = j;
		if (dup >= 0)
			continue;	/* the same network from another access point */
		if (nnets == 64)
			continue;
		snprintf(nets[nnets].ssid, sizeof(nets[nnets].ssid), "%s", f[4]);
		snprintf(nets[nnets].flags, sizeof(nets[nnets].flags), "%s", f[3]);
		nnets++;
	}
	rank_networks();
	logmsg("scan: %d networks", nnets);
	return 1;
}

/* --- connecting */
enum { SEC_OPEN, SEC_WPA, SEC_WEP };

/* connect to a network: a saved one with what it has (unless ask is set), else typed. Saved only once it
 * connected; anything else is undone (RECONFIGURE: the saved file again) */
static int connect_to(const char *ssid_esc, int security, int hidden, int ask, const char *preset)
{
	char shown[128], bytes[128], hex[300], pass[80] = "", cmd[400], r[64];
	struct saved others[32];
	int blen = unescape(ssid_esc, bytes, sizeof(bytes)), id, typed = 0, tries = 0, n_others, i, by_hand = 0;
	Uint32 end;

	if (preset) {	/* the password is typed already (the Hidden network form) */
		snprintf(pass, sizeof(pass), "%s", preset);
		typed = 1;
		ask = 1;
	}

	snprintf(shown, sizeof(shown), "%s", bytes);
	for (;;) {
		const char *why = NULL;
		int result, created = 0;

		id = saved_id_of(ssid_esc);
		if (security != SEC_OPEN && (id < 0 || ask) && !(preset && tries == 0)) {
			char title[200];
			if (!typed && conf_secret(shown, pass, sizeof(pass)) != SECRET_TEXT)
				pass[0] = 0;
			snprintf(title, sizeof(title), "%s for \"%s\"", security == SEC_WEP ? "WEP key" : "Password", shown);
			if (!keyboard(title, pass, 64, security == SEC_WEP ? 2 : 1))
				return 0;
			typed = 1;
		}
		n_others = list_saved(others, 32);	/* which are off: selecting one turns the others off, and it on */
		for (i = 0; i < n_others; i++)
			if (others[i].id == id)
				by_hand = is_disabled(&others[i]);
		read_status();
		if (typed && is_connected_to(ssid_esc)) {
			/* left first: the connection there is would look like the new password's */
			wpa_ok("DISCONNECT");
			end = SDL_GetTicks() + 4000;
			while (is_connected_to(ssid_esc) && (Sint32)(SDL_GetTicks() - end) < 0 && busy_frame("Disconnecting...", 0))
				read_status();
		}
		if (id < 0) {
			if (wpa_cmd("ADD_NETWORK", r, sizeof(r)) < 0 || !isdigit((unsigned char)r[0])) {
				tell(C_ERR, "Could not add the network");
				return 0;
			}
			id = atoi(r);
			created = 1;
			hex_of(bytes, blen, hex, sizeof(hex));
			snprintf(cmd, sizeof(cmd), "SET_NETWORK %d ssid %s", id, hex);
			wpa_ok(cmd);
			if (hidden) {
				snprintf(cmd, sizeof(cmd), "SET_NETWORK %d scan_ssid 1", id);
				wpa_ok(cmd);
			}
		}
		if (typed || created) {
			int ok = 1;
			size_t l = strlen(pass), k;
			int is_hex = 1;
			for (k = 0; k < l; k++)
				if (!isxdigit((unsigned char)pass[k]))
					is_hex = 0;
			if (security == SEC_OPEN) {
				snprintf(cmd, sizeof(cmd), "SET_NETWORK %d key_mgmt NONE", id);
				ok = wpa_ok(cmd);
			} else if (security == SEC_WEP) {
				snprintf(cmd, sizeof(cmd), "SET_NETWORK %d key_mgmt NONE", id);
				ok = wpa_ok(cmd);
				if (is_hex && (l == 10 || l == 26))
					snprintf(cmd, sizeof(cmd), "SET_NETWORK %d wep_key0 %s", id, pass);
				else
					snprintf(cmd, sizeof(cmd), "SET_NETWORK %d wep_key0 \"%s\"", id, pass);
				ok = ok && wpa_ok(cmd);
				snprintf(cmd, sizeof(cmd), "SET_NETWORK %d wep_tx_keyidx 0", id);
				ok = ok && wpa_ok(cmd);
			} else {
				if (is_hex && l == 64)
					snprintf(cmd, sizeof(cmd), "SET_NETWORK %d psk %s", id, pass);
				else
					snprintf(cmd, sizeof(cmd), "SET_NETWORK %d psk \"%s\"", id, pass);
				ok = wpa_ok(cmd);
			}
			if (!ok) {
				tell(C_ERR, "The password was not accepted");
				wpa_ok("RECONFIGURE");
				return 0;
			}
		}
		snprintf(cmd, sizeof(cmd), "SELECT_NETWORK %d", id);
		if (!wpa_ok(cmd)) {
			tell(C_ERR, "Could not select the network");
			wpa_ok("RECONFIGURE");
			return 0;
		}
		logmsg("connecting to \"%s\" (network %d%s)", shown, id, created ? ", new" : "");
		result = follow_connection(ssid_esc, shown, &why);
		if (result == 1) {
			if (by_hand) {	/* the setting only: it stays connected */
				snprintf(cmd, sizeof(cmd), "SET_NETWORK %d disabled 1", id);
				wpa_ok(cmd);
			}
			for (i = 0; i < n_others; i++)	/* the others as they were */
				if (others[i].id != id && !is_disabled(&others[i])) {
					snprintf(cmd, sizeof(cmd), "ENABLE_NETWORK %d no-connect", others[i].id);
					wpa_ok(cmd);
				}
			set_msg(C_OK, "Connected to \"%s\"", shown);
			if ((typed || created) && !wpa_ok("SAVE_CONFIG"))
				tell(C_WARN, "Connected to \"%s\", but it could not be saved.\nIP address: %s", shown, st.ip);
			else
				tell(C_OK, "Connected to \"%s\"\nIP address: %s", shown, st.ip);
			if (typed && security == SEC_WPA)
				ssid_cfg_save(shown, pass);
			return 1;
		}
		wpa_ok("RECONFIGURE");	/* the saved networks again, as they were */
		if (result < 0) {
			set_msg(C_DIM, "Stopped - nothing was changed");
			return 0;
		}
		set_msg(C_ERR, "Could not connect to \"%s\": %s", shown, why);
		if (why && strcmp(why, "wrong password") == 0 && security != SEC_OPEN && tries++ < 5) {
			static const char *again[] = { "Type it again", "Cancel" };
			if (popup("Wrong password", again, 2, 0) != 0)
				return 0;
			ask = 1;
			continue;
		}
		tell(C_ERR, "Could not connect to \"%s\": %s", shown, why);
		return 0;
	}
}

static int security_of(const char *flags, const char **unsupported)
{
	*unsupported = NULL;
	if (strstr(flags, "EAP"))
		*unsupported = "Enterprise (802.1X) networks are not supported";
	else if (strstr(flags, "SAE") && !strstr(flags, "PSK"))
		*unsupported = "WPA3-only networks are not supported (the stick's driver cannot do WPA3)";
	if (strstr(flags, "WPA") || strstr(flags, "RSN") || strstr(flags, "PSK"))
		return SEC_WPA;
	if (strstr(flags, "WEP"))
		return SEC_WEP;
	return SEC_OPEN;
}

/* --- the screens behind the menu */

/* --- one saved network: what can be done with it. 1 when it is gone */
static int saved_field(int id, const char *key, char *out, size_t n)
{
	char cmd[80];
	snprintf(cmd, sizeof(cmd), "GET_NETWORK %d %s", id, key);
	if (wpa_cmd(cmd, out, n) < 0 || strncmp(out, "FAIL", 4) == 0) {
		out[0] = 0;
		return 0;
	}
	out[strcspn(out, "\r\n")] = 0;
	return 1;
}

static int saved_security(int id)
{
	char r[256];
	if (!saved_field(id, "key_mgmt", r, sizeof(r)) || strncmp(r, "NONE", 4) != 0)
		return SEC_WPA;
	return saved_field(id, "wep_key0", r, sizeof(r)) ? SEC_WEP : SEC_OPEN;
}

static int saved_first(int id)
{
	char r[32];
	return saved_field(id, "priority", r, sizeof(r)) && atoi(r) > 0;
}


static void save_networks(const char *done)
{
	if (wpa_ok("SAVE_CONFIG"))
		set_msg(C_OK, "%s", done);
	else
		tell(C_ERR, "It could not be saved");
}

static int saved_options(const struct saved *s)
{
	enum { A_CONNECT, A_DISCONNECT, A_CHANGE, A_SHOW, A_AUTO, A_FIRST, A_FORGET };
	const char *items[8];
	int act[8], n, c = 0, k;
	char name[128], title[200], cmd[80], secret[200];

	unescape(s->ssid, name, sizeof(name));
	snprintf(title, sizeof(title), "\"%s\"", name);
	for (;;) {
		struct saved all[32];
		int count, sec = saved_security(s->id), automatic = 1, first = saved_first(s->id);

		read_status();
		count = list_saved(all, 32);
		for (k = 0; k < count; k++)
			if (all[k].id == s->id)
				automatic = !is_disabled(&all[k]);
		n = 0;
		if (is_connected_to(s->ssid))
			items[n] = "Disconnect", act[n++] = A_DISCONNECT;
		else
			items[n] = "Connect", act[n++] = A_CONNECT;
		if (sec != SEC_OPEN) {
			items[n] = "Change the password", act[n++] = A_CHANGE;
			items[n] = "Show the password", act[n++] = A_SHOW;
		}
		items[n] = automatic ? "Connect automatically: Yes" : "Connect automatically: No", act[n++] = A_AUTO;
		items[n] = first ? "Prefer this network: Yes" : "Prefer this network: No", act[n++] = A_FIRST;
		items[n] = "Forget this network", act[n++] = A_FORGET;
		c = popup(title, items, n, c < n ? c : 0);
		if (c < 0 || quit_requested)
			return 0;
		switch (act[c]) {
		case A_CONNECT:
			connect_to(s->ssid, sec, 0, 0, NULL);
			return 0;
		case A_CHANGE:
			connect_to(s->ssid, sec, 0, 1, NULL);
			return 0;
		case A_DISCONNECT:
			if (wpa_ok("DISCONNECT")) {
				set_msg(C_DIM, "Disconnected from \"%s\"", name);
				busy_wait_ms("Disconnecting...", 600);
			}
			return 0;
		case A_SHOW:
			switch (conf_secret(name, secret, sizeof(secret))) {
			case SECRET_TEXT:
				pop_secret = 1;
				tell(C_TEXT, "The password of \"%s\":\n%s", name, secret);
				break;
			case SECRET_HASH:
				tell(C_DIM, "The password of \"%s\" is kept in a coded form: it cannot be shown", name);
				break;
			default:
				tell(C_WARN, "No password was found for \"%s\"", name);
			}
			break;
		case A_AUTO:
			/* DISABLE_NETWORK would disconnect it too; this is the setting alone */
			snprintf(cmd, sizeof(cmd), automatic ? "SET_NETWORK %d disabled 1" : "ENABLE_NETWORK %d", s->id);
			if (wpa_ok(cmd))
				save_networks(automatic ? "It is only used when you connect to it" : "It is used automatically again");
			break;
		case A_FIRST:
			for (k = 0; k < count; k++) {
				snprintf(cmd, sizeof(cmd), "SET_NETWORK %d priority %d", all[k].id, all[k].id == s->id && !first);
				wpa_ok(cmd);
			}
			save_networks(first ? "No network is preferred now" : "It is tried first when several are around");
			break;
		case A_FORGET:
			snprintf(cmd, sizeof(cmd), "Forget \"%.60s\"?", name);
			if (!confirm(cmd))
				break;
			snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", s->id);
			if (!wpa_ok(cmd) || !wpa_ok("SAVE_CONFIG")) {
				tell(C_ERR, "Could not forget \"%s\"", name);
				return 0;
			}
			if (ssid_cfg_is(name))
				unlink(ssid_cfg);
			set_msg(C_OK, "\"%s\" is forgotten", name);
			return 1;
		}
	}
}

/* --- the screens behind the menu */
static void screen_networks(void)
{
	static struct row rows[64];
	int sel = 0, button, i, result;

	result = scan_networks();
	if (result == 0)
		tell(C_ERR, "The scan did not work - try Restart Wi-Fi");
	if (result != 1)
		return;
	for (;;) {
		struct saved s[32];
		int ns, sec;
		const char *unsupported;
		read_status();
		ns = list_saved(s, 32);
		for (i = 0; i < nnets; i++) {
			struct row *r = &rows[i];
			char bytes[128];
			int j, saved = 0;
			memset(r, 0, sizeof(*r));
			unescape(nets[i].ssid, bytes, sizeof(bytes));
			snprintf(r->left, sizeof(r->left), "%s", bytes);
			for (j = 0; j < ns; j++)
				if (strcmp(s[j].ssid, nets[i].ssid) == 0)
					saved = 1;
			r->color = C_TEXT;
			r->lock = security_of(nets[i].flags, &unsupported) != SEC_OPEN;
			if (unsupported) {
				snprintf(r->tag, sizeof(r->tag), "not supported");
				r->tag_color = C_DARK;
				r->color = C_DARK;
			} else if (is_connected_to(nets[i].ssid)) {
				snprintf(r->tag, sizeof(r->tag), "connected");
				r->tag_color = C_OK;
			} else if (saved) {
				snprintf(r->tag, sizeof(r->tag), "saved");
				r->tag_color = C_ACCENT;
			}
		}
		i = list_screen("Networks around", rows, nnets, sel, "X:Connect|S:Options|T:Scan again|O:Back",
				"No networks found - press Triangle to scan again", &button);
		if (i < 0 || quit_requested)
			return;
		sel = i;
		if (button == BN_TRIANGLE) {
			/* a scan again from the list: stopped or failed, the list it had stays */
			int again = scan_networks();
			if (again == 0)
				tell(C_ERR, "The scan did not work - try Restart Wi-Fi");
			if (again == 1)
				sel = 0;
			continue;
		}
		if (nnets == 0)
			continue;
		for (ns--; ns >= 0 && strcmp(s[ns].ssid, nets[i].ssid) != 0; ns--)
			;
		if (button == BN_SQUARE && ns < 0) {
			tell(C_DIM, "This network is not saved yet: Cross connects to it and saves it");
		} else if (button == BN_SQUARE || is_connected_to(nets[i].ssid)) {
			saved_options(&s[ns]);
		} else {
			sec = security_of(nets[i].flags, &unsupported);
			if (unsupported)
				tell(C_ERR, "%s", unsupported);
			else
				connect_to(nets[i].ssid, sec, 0, 0, NULL);
		}
		/* the list again, its tags brought up to date: Circle leaves it */
	}
}

static void screen_saved(void)
{
	static struct row rows[32];
	struct saved s[32];
	int sel = 0;

	for (;;) {
		int n, i, button;
		read_status();
		n = list_saved(s, 32);
		if (n < 0) {
			tell(C_ERR, "The Wi-Fi did not answer - try Restart Wi-Fi");
			return;
		}
		for (i = 0; i < n; i++) {
			char bytes[128];
			struct row *r = &rows[i];
			memset(r, 0, sizeof(*r));
			unescape(s[i].ssid, bytes, sizeof(bytes));
			snprintf(r->left, sizeof(r->left), "%s", bytes);
			r->color = C_TEXT;
			r->lock = saved_security(s[i].id) != SEC_OPEN;
			if (is_connected_to(s[i].ssid)) {
				snprintf(r->tag, sizeof(r->tag), "connected");
				r->tag_color = C_OK;
			} else if (is_disabled(&s[i])) {
				snprintf(r->tag, sizeof(r->tag), "not automatic");
				r->tag_color = C_DARK;
			} else if (saved_first(s[i].id)) {
				snprintf(r->tag, sizeof(r->tag), "preferred");
				r->tag_color = C_ACCENT;
			}
		}
		i = list_screen("Saved networks", rows, n, sel, "X:Options|O:Back",
				"No saved networks yet - use Networks", &button);
		if (i < 0 || quit_requested)
			return;
		sel = i;
		if (button == BN_OK && saved_options(&s[i]) && sel > 0)
			sel--;
	}
}

/* a hidden network: a form like the other tabs - its name, its security, its password, then Connect.
 * What was typed stays in it until Circle leaves it (a wrong password is fixed in place). */
static void screen_hidden(void)
{
	static const char *kinds[] = { "WPA/WPA2 (password)", "Open (no password)", "WEP (old)" };
	static const char *kind_short[] = { "WPA/WPA2", "Open", "WEP" };
	static const int kind_sec[] = { SEC_WPA, SEC_OPEN, SEC_WEP };
	enum { H_NAME, H_SECURITY, H_PASSWORD, H_CONNECT, H_COUNT };
	static struct row rows[H_COUNT];
	static char ssid[40], pass[80];
	static int kind;
	int sel = 0, button;

	for (;;) {
		int i, k;
		size_t n;
		memset(rows, 0, sizeof(rows));
		for (i = 0; i < H_COUNT; i++) {
			rows[i].lock = -1;
			rows[i].color = C_TEXT;
			rows[i].tag_color = C_ACCENT;
		}
		snprintf(rows[H_NAME].left, sizeof(rows[H_NAME].left), "Network name (SSID)");
		snprintf(rows[H_NAME].tag, sizeof(rows[H_NAME].tag), "%s", ssid[0] ? ssid : "not set");
		if (!ssid[0])
			rows[H_NAME].tag_color = C_DARK;
		snprintf(rows[H_SECURITY].left, sizeof(rows[H_SECURITY].left), "Security");
		snprintf(rows[H_SECURITY].tag, sizeof(rows[H_SECURITY].tag), "%s", kind_short[kind]);
		snprintf(rows[H_PASSWORD].left, sizeof(rows[H_PASSWORD].left), "%s",
			 kind_sec[kind] == SEC_WEP ? "WEP key" : "Password");
		if (kind_sec[kind] == SEC_OPEN) {
			rows[H_PASSWORD].color = C_DARK;
			snprintf(rows[H_PASSWORD].tag, sizeof(rows[H_PASSWORD].tag), "none needed");
			rows[H_PASSWORD].tag_color = C_DARK;
		} else if (!pass[0]) {
			snprintf(rows[H_PASSWORD].tag, sizeof(rows[H_PASSWORD].tag), "not set");
			rows[H_PASSWORD].tag_color = C_DARK;
		} else {	/* hidden: one star a character (at most 20) */
			for (n = 0; n < strlen(pass) && n < 20; n++)
				rows[H_PASSWORD].tag[n] = '*';
			rows[H_PASSWORD].tag[n] = 0;
		}
		snprintf(rows[H_CONNECT].left, sizeof(rows[H_CONNECT].left), "Connect");
		rows[H_CONNECT].color = C_ACCENT;

		i = list_screen("Hidden network", rows, H_COUNT, sel, "X:Change|O:Back", "", &button);
		if (i < 0 || quit_requested)
			return;
		sel = i;
		if (button != BN_OK)
			continue;
		switch (i) {
		case H_NAME:
			keyboard("The network's name (SSID)", ssid, 32, 0);
			break;
		case H_SECURITY:
			k = popup("Its security", kinds, 3, kind);
			if (k >= 0 && k != kind) {
				kind = k;
				pass[0] = 0;	/* a WPA password is no WEP key */
			}
			break;
		case H_PASSWORD:
			if (kind_sec[kind] == SEC_OPEN)
				tell(C_DIM, "An open network has no password");
			else
				keyboard(kind_sec[kind] == SEC_WEP ? "WEP key" : "Password", pass, 64,
					 kind_sec[kind] == SEC_WEP ? 2 : 1);
			break;
		case H_CONNECT: {
			char esc[200];
			int o = 0;
			if (!ssid[0]) {
				tell(C_WARN, "Type the network's name first");
				sel = H_NAME;
				break;
			}
			if (kind_sec[kind] != SEC_OPEN && !pass[0]) {
				tell(C_WARN, "Type the %s first", kind_sec[kind] == SEC_WEP ? "WEP key" : "password");
				sel = H_PASSWORD;
				break;
			}
			/* the name escaped the way wpa_supplicant lists it, so it is found again */
			for (k = 0; ssid[k] && o + 5 < (int)sizeof(esc); k++) {
				unsigned char c = ssid[k];
				if (c == '\\' || c == '"')
					esc[o++] = '\\', esc[o++] = c;
				else if (c < 32 || c > 126)
					o += sprintf(esc + o, "\\x%02x", c);
				else
					esc[o++] = c;
			}
			esc[o] = 0;
			connect_to(esc, kind_sec[kind], 1, 1, kind_sec[kind] == SEC_OPEN ? NULL : pass);
			break;
		}
		}
	}
}

/* --- the connection's details and its test */
static int default_route(char *out, size_t n)
{
	FILE *f = fopen("/proc/net/route", "r");
	char line[256], dev[32];
	unsigned long to, via;

	out[0] = 0;
	while (f && !out[0] && fgets(line, sizeof(line), f))
		if (sscanf(line, "%31s %lx %lx", dev, &to, &via) == 3 && to == 0 && via != 0 && (test_mode || strcmp(dev, iface) == 0)) {
			struct in_addr a;
			a.s_addr = (in_addr_t)via;
			inet_ntop(AF_INET, &a, out, n);
		}
	if (f)
		fclose(f);
	return out[0] != 0;
}

/* a connection to address:port tried: the milliseconds it took; -1 no answer. A refusal is an answer */
static int knock(const char *address, int port, int wait_ms)
{
	struct sockaddr_in a;
	struct pollfd p;
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0), err = 0;
	socklen_t l = sizeof(err);
	Uint32 t1;

	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons((unsigned short)port);
	if (fd < 0 || inet_pton(AF_INET, address, &a.sin_addr) != 1)
		return -1;
	t1 = SDL_GetTicks();
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		err = errno;
		if (err == EINPROGRESS) {
			p.fd = fd;
			p.events = POLLOUT;
			if (poll(&p, 1, wait_ms) <= 0)
				err = ETIMEDOUT;
			else
				getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &l);
		}
	}
	close(fd);
	if (err != 0 && err != ECONNREFUSED)
		return -1;
	return (int)(SDL_GetTicks() - t1);
}

/* what the console remembers of this address forgotten, so that an answer seen later is a new one: 1 when it is */
static int forget_neighbour(const char *address)
{
	struct arpreq q;
	struct sockaddr_in *a = (struct sockaddr_in *)&q.arp_pa;
	int fd = socket(AF_INET, SOCK_DGRAM, 0), ok;

	memset(&q, 0, sizeof(q));
	a->sin_family = AF_INET;
	snprintf(q.arp_dev, sizeof(q.arp_dev), "%.15s", iface);
	ok = fd >= 0 && inet_pton(AF_INET, address, &a->sin_addr) == 1 && (ioctl(fd, SIOCDARP, &q) == 0 || errno == ENXIO || errno == ENOENT);
	if (fd >= 0)
		close(fd);
	return ok;
}

/* did the router answer for its address? (one with every port closed and silent still does) */
static int neighbour(const char *address)
{
	FILE *f = fopen("/proc/net/arp", "r");
	char line[256], ip[64];
	unsigned int type, flags;
	int there = 0;

	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, "%63s 0x%x 0x%x", ip, &type, &flags) == 3 && strcmp(ip, address) == 0 && (flags & 2))
			there = 1;
	if (f)
		fclose(f);
	return there;
}

/* in a process of its own, as a name that nobody answers for takes long: three lines, written as they are known */
static void net_test(const char *out_file, const char *router)
{
	FILE *f = fopen(out_file, "w");
	struct addrinfo hints, *found = NULL;
	char address[64] = "";
	int ms, forgotten;

	if (!f)
		_exit(1);
	setvbuf(f, NULL, _IONBF, 0);
	/* the address is asked for again: with a connection that died, the console still had the router's from before */
	forgotten = router[0] && forget_neighbour(router);
	ms = router[0] ? knock(router, 53, 3000) : -1;
	fprintf(f, "%s\n", ms >= 0 || (forgotten && neighbour(router)) ? "ok" : "no");
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(env_or("AB_WIFI_TESTHOST", "www.google.com"), NULL, &hints, &found) == 0 && found)
		inet_ntop(AF_INET, &((struct sockaddr_in *)found->ai_addr)->sin_addr, address, sizeof(address));
	fprintf(f, "%s\n", address[0] ? "ok" : "no");
	ms = knock(address[0] ? address : "1.1.1.1", 443, 5000);
	fprintf(f, "%d\n", ms);
	_exit(0);
}

static void test_connection(const char *router)
{
	char out[300], line[3][32] = { "", "", "" };
	const char *advice;
	pid_t pid;
	FILE *f;
	int i, status, ms, stopped = 0;
	Uint32 end = SDL_GetTicks() + 30000;

	snprintf(out, sizeof(out), "%s/test.txt", run_dir);
	unlink(out);
	pid = fork();
	if (pid == 0)
		net_test(out, router);
	while (pid > 0 && waitpid(pid, &status, WNOHANG) == 0)
		if (stopped || (Sint32)(SDL_GetTicks() - end) >= 0 || !busy_frame("Testing the connection...", 1)) {
			stopped = (Sint32)(SDL_GetTicks() - end) < 0;
			kill(pid, SIGKILL);
			waitpid(pid, &status, 0);
			break;
		}
	if (stopped)
		return;
	f = fopen(out, "r");
	for (i = 0; f && i < 3 && fgets(line[i], sizeof(line[i]), f); i++)
		line[i][strcspn(line[i], "\n")] = 0;
	if (f)
		fclose(f);
	ms = line[2][0] ? atoi(line[2]) : -1;
	if (ms >= 0 && strcmp(line[1], "ok") == 0)
		advice = "Everything works.";
	else if (ms >= 0)
		advice = "Names are not found (DNS): restart the router, or Restart Wi-Fi.";
	else if (strcmp(line[0], "ok") == 0)
		advice = "The router answers, but the Internet does not: look at the router.";
	else
		advice = "The router does not answer: Restart Wi-Fi, or go closer to it.";
	logmsg("test: router %s, names %s, Internet %d ms", line[0], line[1], ms);
	{
		char net[64];
		snprintf(net, sizeof(net), ms >= 0 ? "OK, %d ms" : "no answer", ms);
		tell(ms >= 0 && strcmp(line[1], "ok") == 0 ? C_OK : C_WARN, "Router: %s\nNames (DNS): %s\nInternet: %s\n%s",
		     strcmp(line[0], "ok") == 0 ? "OK" : "no answer", strcmp(line[1], "ok") == 0 ? "OK" : "no answer", net, advice);
	}
}

static void screen_details(void)
{
	enum { D_NET, D_IP, D_ROUTER, D_DNS, D_CHANNEL, D_SPEED, D_SECURITY, D_MAC, D_STICK, D_COUNT };
	static const char *const names[] = { "Network", "IP address", "Router", "DNS", "Channel", "Link speed", "Security", "MAC address", "Wi-Fi stick" };
	static struct row rows[D_COUNT];
	int sel = 0, button, i;

	for (;;) {
		char r[2048], v[128], p[512], router[64] = "", *t;
		FILE *f;

		memset(rows, 0, sizeof(rows));
		read_status();
		for (i = 0; i < D_COUNT; i++) {
			snprintf(rows[i].left, sizeof(rows[i].left), "%s", names[i]);
			rows[i].lock = -1;
			rows[i].color = C_DIM;
			rows[i].tag_color = C_TEXT;
			strcpy(rows[i].tag, "-");
		}
#define SHOW(row, ...) snprintf(rows[row].tag, sizeof(rows[row].tag), __VA_ARGS__)
		unescape(st.ssid, v, sizeof(v));
		if (v[0])
			SHOW(D_NET, "%.60s", v);
		else
			SHOW(D_NET, "not connected"), rows[D_NET].tag_color = C_WARN;
		if (st.ip[0])
			SHOW(D_IP, "%s", st.ip);
		if (st.ip[0] && default_route(router, sizeof(router)))
			SHOW(D_ROUTER, "%s", router);
		f = fopen("/etc/resolv.conf", "r");
		v[0] = 0;
		while (f && fgets(r, sizeof(r), f))
			if (sscanf(r, "nameserver %100s", p) == 1 && strlen(v) + strlen(p) + 3 < sizeof(rows[0].tag))
				snprintf(v + strlen(v), sizeof(v) - strlen(v), "%s%.60s", v[0] ? ", " : "", p);
		if (f)
			fclose(f);
		if (v[0] && st.ip[0])
			SHOW(D_DNS, "%.70s", v);
		if (wpa_cmd("STATUS", r, sizeof(r)) >= 0 && strcmp(st.state, "COMPLETED") == 0) {
			if (kv(r, "freq", v, sizeof(v))) {
				int mhz = atoi(v);
				SHOW(D_CHANNEL, "%d  (%d MHz)", mhz == 2484 ? 14 : mhz < 3000 ? (mhz - 2407) / 5 : (mhz - 5000) / 5, mhz);
			}
			if (kv(r, "key_mgmt", v, sizeof(v)))
				SHOW(D_SECURITY, "%.60s", strcmp(v, "NONE") == 0 ? "None" : v);
			if (wpa_cmd("SIGNAL_POLL", r, sizeof(r)) >= 0 && kv(r, "LINKSPEED", v, sizeof(v)) && atoi(v) > 0)
				SHOW(D_SPEED, "%d Mbit/s", atoi(v));
		}
		snprintf(p, sizeof(p), "%s/%s/address", sysfs_net, iface);
		if (read_line_file(p, v, sizeof(v)))
			SHOW(D_MAC, "%s", v);
		SHOW(D_STICK, "%s, driver %s", iface, driver);
#undef SHOW
		t = st.ip[0] ? "X:Test the connection|T:Read again|O:Back" : "T:Read again|O:Back";
		i = list_screen("Connection", rows, D_COUNT, sel, t, "", &button);
		if (i < 0 || quit_requested)
			return;
		sel = i;
		if (button == BN_OK && st.ip[0])
			test_connection(router);
	}
}

static void restart_wifi(void)
{
	char r[64];
	Uint32 end;

	logmsg("restart the Wi-Fi");
	if (wpa_up || supplicant_running()) {
		wpa_cmd("TERMINATE", r, sizeof(r));
		wpa_disconnect();
		end = SDL_GetTicks() + 4000;
		while (socket_exists() && (Sint32)(SDL_GetTicks() - end) < 0 && busy_frame("Stopping the Wi-Fi...", 0))
			;
	}
	if (start_supplicant())
		set_msg(C_OK, "The Wi-Fi was restarted");
	else
		tell(C_ERR, "The Wi-Fi did not start. Unplug the power cable for 10 seconds; if that does not help, save a report in \"Wi-Fi fix\".");
}

/* ------------------------------------------------------------------------------------------------ the fix: system.sh */
static char sys_state[24], sys_text[256];

/* system.sh with this action, in a session of its own: leaving the App (Start+Select, Reset) cannot stop it half way.
 * Its exit code; its last line in out */
static int run_system(const char *action, const char *busy, char *out, size_t n)
{
	char script[400], file[300], *text;
	int status = -1;
	pid_t pid;

	snprintf(script, sizeof(script), "%s/system.sh", app_dir);
	snprintf(file, sizeof(file), "%s/system.txt", run_dir);
	logmsg("--- %s", action);
	pid = fork();
	if (pid == 0) {
		char *argv[] = { "sh", script, (char *)action, NULL };
		int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644), in = open("/dev/null", O_RDONLY);
		setsid();
		dup2(in, 0);
		dup2(fd, 1);
		dup2(fd, 2);
		execvp(argv[0], argv);
		_exit(127);
	}
	while (pid > 0 && waitpid(pid, &status, WNOHANG) == 0) {
		if (busy)
			busy_frame(busy, 0);
		if (!busy || quit_requested)
			SDL_Delay(10);
	}
	status = pid > 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
	out[0] = 0;
	text = (char *)read_file(file, NULL);
	if (text) {
		char *p, *save = NULL;
		if (strcmp(action, "report") == 0) {
			fputs(text, stderr);
			fflush(stderr);
		}
		for (p = strtok_r(text, "\n", &save); p; p = strtok_r(NULL, "\n", &save)) {
			if (strcmp(action, "report") != 0)
				logmsg("  | %s", p);
			if (strncmp(p, "state: ", 7) == 0)
				snprintf(sys_state, sizeof(sys_state), "%s", p + 7);
			else
				snprintf(out, n, "%s", p);
		}
		free(text);
	}
	if (!out[0])
		snprintf(out, n, "It did not work (%s, %d)", action, status);
	return status;
}

static void read_system(void)
{
	snprintf(sys_state, sizeof(sys_state), "unknown");
	run_system("status", NULL, sys_text, sizeof(sys_text));
}

static int sys_is(const char *a) { return strcmp(sys_state, a) == 0; }

static void system_short(const char **text, Uint32 *color)
{
	*color = C_WARN;
	if (sys_is("original"))
		*text = "Original", *color = C_TEXT;
	else if (sys_is("installed"))
		*text = "With the Wi-Fi fix", *color = C_OK;
	else if (sys_is("update"))
		*text = "Install the fix again to update";
	else if (sys_is("undone") || sys_is("waiting"))
		*text = "Unplug the power for 10 seconds";
	else if (sys_is("again") || sys_is("old"))
		*text = "Install the Wi-Fi fix again";
	else
		*text = "Restore the original first";
}

static void screen_system(void)
{
	enum { S_INSTALL, S_RESTORE, S_REPORT, S_STATE, S_COUNT };
	static struct row rows[S_COUNT];
	int sel = 0, button, i, rc;
	char out[256];
	const char *text;

	for (;;) {
		memset(rows, 0, sizeof(rows));
		for (i = 0; i < S_COUNT; i++)
			rows[i].lock = -1, rows[i].color = C_TEXT;
		snprintf(rows[S_INSTALL].left, sizeof(rows[0].left), "Install the Wi-Fi fix");
		snprintf(rows[S_RESTORE].left, sizeof(rows[0].left), "Restore the original AutoBleem");
		snprintf(rows[S_REPORT].left, sizeof(rows[0].left), "Save a report on the USB stick");
		snprintf(rows[S_STATE].left, sizeof(rows[0].left), "AutoBleem now");
		rows[S_STATE].color = C_DIM;
		system_short(&text, &rows[S_STATE].tag_color);
		snprintf(rows[S_STATE].tag, sizeof(rows[0].tag), "%s", text);
		i = list_screen("Wi-Fi fix", rows, S_COUNT, sel, "X:Select|O:Back", "", &button);
		if (i < 0 || quit_requested)
			return;
		sel = i;
		if (button != BN_OK)
			continue;
		if (i == S_INSTALL) {
			static const char *yes[] = { "Install", "Cancel" };
			if (popup(sys_is("installed") ? "The Wi-Fi fix is installed already. Install it once more?"
				  : sys_is("update") ? "Add the part that keeps the Wi-Fi connected?\nIt runs in the background and starts with the console. The original AutoBleem can be put back at any time."
				  : "Install the Wi-Fi driver for the TP-Link TL-WN725N (RTL8188EU), and the part that keeps the Wi-Fi connected in the background?\nThe kernel is not touched, and the original AutoBleem can be put back at any time.",
				  yes, 2, sys_is("installed")) != 0)
				continue;
			rc = run_system("install", "Installing - do not turn the console off", out, sizeof(out));
		} else if (i == S_RESTORE) {
			static const char *how[] = { "Restore, and keep my Wi-Fi networks", "Restore, and forget the networks too", "Cancel" };
			int c = popup("Put AutoBleem back as it was before the Wi-Fi fix?\nThe TL-WN725N does not connect then, until the fix is installed again.", how, 3, 2);
			if (c != 0 && c != 1)
				continue;
			rc = run_system(c == 1 ? "undo-all" : "undo", "Restoring - do not turn the console off", out, sizeof(out));
			if (rc == 0 && c == 1 && wpa_up)
				wpa_ok("RECONFIGURE");	/* the one running forgets them too */
		} else if (i == S_REPORT) {
			run_system("report", "Writing the report...", out, sizeof(out));
			tell(C_OK, "The report is saved: last-run.txt, in this App's folder on the USB stick. It has the network's name, but not its password.");
			continue;
		} else {
			tell(rows[S_STATE].tag_color, "%s", sys_text);
			continue;
		}
		read_system();
		have_iface = find_iface();
		radio_off = wifi_off();
		set_msg(rc == 0 ? C_OK : C_ERR, "%s", out);
		tell(rc == 0 ? C_OK : C_ERR, "%s", out);
	}
}

/* on and off, for good */
static void toggle_power(void)
{
	char out[256];
	int rc = run_system(radio_off ? "on" : "off", radio_off ? "Turning the Wi-Fi on..." : "Turning the Wi-Fi off...", out, sizeof(out));

	if (radio_off && rc == 0) {
		have_iface = find_iface();
		radio_off = wifi_off();
		if (!wait_supplicant(5000) && !start_supplicant()) {
			tell(C_ERR, "The Wi-Fi is on, but it did not start - try Restart Wi-Fi");
			return;
		}
		wpa_ok("RECONNECT");
		snprintf(out, sizeof(out), "The Wi-Fi is on - connecting to a saved network");
	} else {
		wpa_disconnect();
		have_iface = find_iface();
		radio_off = wifi_off();
	}
	if (rc == 0)
		set_msg(C_OK, "%s", out);
	else
		tell(C_ERR, "%s", out);
}

#include "padback.h"

/* ------------------------------------------------------------------------------------------------ the main screen */
enum { M_NETWORKS, M_SAVED, M_HIDDEN, M_DETAILS, M_POWER, M_RESTART, M_SYSTEM, M_EXIT, M_COUNT };
static int main_sel;

/* why an item cannot be used now; NULL when it can */
static const char *item_blocked(int i)
{
	if (i == M_SYSTEM || i == M_EXIT || (i == M_POWER && radio_off))
		return NULL;
	if (radio_off)
		return "Turn the Wi-Fi on first";
	if (!have_iface)
		return "Plug the Wi-Fi stick in first";
	if (wext_only)
		return sys_is("installed") || sys_is("waiting") ? "Unplug the power cable for 10 seconds first" : "Install the Wi-Fi fix first: open \"Wi-Fi fix\"";
	if (!wpa_up && i != M_RESTART && i != M_POWER)
		return "The Wi-Fi is not running: choose Start Wi-Fi";
	return NULL;
}

static void item_text(int i, const char **title, const char **desc)
{
	Uint32 c;
	switch (i) {
	case M_NETWORKS: *title = "Networks"; *desc = "The ones around: connect to one"; break;
	case M_SAVED: *title = "Saved networks"; *desc = "Passwords, automatic or not, preferred, forget"; break;
	case M_HIDDEN: *title = "Add a hidden network"; *desc = "One that is not in the list: type its name"; break;
	case M_DETAILS: *title = "Connection"; *desc = "Its addresses, channel and speed, and a test"; break;
	case M_POWER:
		*title = radio_off ? "Wi-Fi: Off" : "Wi-Fi: On";
		*desc = radio_off ? "Cross turns it on" : "Cross turns it off, until you turn it on again";
		break;
	case M_RESTART:
		*title = wpa_up || !have_iface || radio_off || wext_only ? "Restart Wi-Fi" : "Start Wi-Fi";
		*desc = "When it is stuck: stop it and start it again";
		break;
	case M_SYSTEM:
		*title = "Wi-Fi fix";
		if (sys_is("original") || sys_is("installed"))
			*desc = "Install it, or restore the original AutoBleem";
		else
			system_short(desc, &c);
		break;
	default: *title = "Exit"; *desc = "Back to AutoBleem - the Wi-Fi goes on"; break;
	}
}

static void draw_main(void)
{
	const char *state, *title, *desc;
	Uint32 color;
	char value[160], shown[160];
	int i, y;

	draw_header();
	/* the status */
	fill(48, 128, 560, 470, C_PANEL, 255);
	y = 146;
	draw_text("AutoBleem", 20, 76, y, C_DIM, 0);
	system_short(&state, &color);
	draw_text_fit(state, 28, 76, y + 22, 510, color, 0);
	y += 88;
	draw_text("Wi-Fi stick", 20, 76, y, C_DIM, 0);
	if (have_iface)
		snprintf(value, sizeof(value), "%s - %s", iface, driver);
	else
		snprintf(value, sizeof(value), radio_off ? "-" : "Not found - plug it in");
	draw_text_fit(value, 28, 76, y + 22, 510, have_iface || radio_off ? C_TEXT : C_WARN, 0);
	y += 88;
	state_text(&st, &state, &color);
	draw_text("Wi-Fi", 20, 76, y, C_DIM, 0);
	circle(86, y + 40, 8, color, 255);
	draw_text(state, 30, 104, y + 22, color, 0);
	y += 88;
	draw_text("Network", 20, 76, y, C_DIM, 0);
	unescape(st.ssid, shown, sizeof(shown));
	draw_text_fit(shown[0] ? shown : "-", 28, 76, y + 22, 510, C_TEXT, 0);
	y += 88;
	draw_text("IP address", 20, 76, y, C_DIM, 0);
	draw_text(st.ip[0] ? st.ip : "-", 28, 76, y + 22, C_TEXT, 0);

	/* the menu */
	for (i = 0; i < M_COUNT; i++) {
		int iy = 128 + i * 59, en = item_blocked(i) == NULL, sel = i == main_sel;
		item_text(i, &title, &desc);
		if (sel) {
			fill(640, iy, 592, 57, C_ACCENT, en ? 55 : 25);
			fill(640, iy, 5, 57, C_ACCENT, 255);
		}
		draw_text(title, 28, 664, iy + 1, !en ? C_DARK : sel ? 0xffffff : C_TEXT, 0);
		draw_text_fit(desc, 20, 664, iy + 32, 550, i == M_SYSTEM && !sys_is("original") && !sys_is("installed") ? C_WARN : en ? C_DIM : C_DARK, 0);
	}
	/* the last result */
	if (msg[0]) {
		fill(48, 608, W - 96, 44, C_PANEL, 255);
		fill(48, 608, 5, 44, msg_color, 255);
		draw_text_fit(msg, 24, 70, 616, W - 150, msg_color, 0);
	}
	draw_hints("X:Select|O:Exit");
}

/* the stick found, and AutoBleem's wpa_supplicant started where it does not run yet */
static void bring_up(void)
{
	have_iface = find_iface();
	radio_off = wifi_off();
	logmsg("%s", !have_iface ? "no Wi-Fi stick" : radio_off ? "the Wi-Fi is off" : wext_only ? "a driver without nl80211" : "nl80211");
	if (!have_iface || radio_off || wext_only)
		return;
	logmsg("%s: driver %s", iface, driver);
	if (!start_supplicant())
		set_msg(C_ERR, "The Wi-Fi did not start - choose Start Wi-Fi");
}

static void main_screen(void)
{
	Uint32 last_status = 0, last_probe = 0;

	cur_draw = draw_main;
	read_status();
	while (!quit_requested) {
		Uint32 now = SDL_GetTicks();
		int b;

		if (now - last_status >= 1000) {
			last_status = now;
			if (have_iface && !wpa_up && !radio_off && !wext_only)
				wpa_connect();
			read_status();
		}
		if (now - last_probe >= 2000) {
			int had = have_iface;
			char was[32];
			last_probe = now;
			snprintf(was, sizeof(was), "%s", iface);
			have_iface = find_iface();
			radio_off = wifi_off();
			if (!have_iface) {
				if (had && !radio_off)
					set_msg(C_WARN, "The Wi-Fi stick was unplugged");
				wpa_disconnect();
			} else if ((!had || strcmp(was, iface) != 0) && !radio_off) {
				set_msg(C_OK, "A Wi-Fi stick was plugged in");
				bring_up();
				read_status();
			}
		}
		draw_main();
		present();
		b = pump();
		if (b == BN_UP)
			main_sel = (main_sel + M_COUNT - 1) % M_COUNT;
		else if (b == BN_DOWN)
			main_sel = (main_sel + 1) % M_COUNT;
		else if (b == BN_BACK)
			return;
		else if (b == BN_OK) {
			if (item_blocked(main_sel)) {
				set_msg(C_WARN, "%s", item_blocked(main_sel));
				continue;
			}
			switch (main_sel) {
			case M_NETWORKS: screen_networks(); break;
			case M_SAVED: screen_saved(); break;
			case M_HIDDEN: screen_hidden(); break;
			case M_DETAILS: screen_details(); break;
			case M_POWER: toggle_power(); break;
			case M_RESTART: restart_wifi(); break;
			case M_SYSTEM: screen_system(); break;
			case M_EXIT: return;
			}
			cur_draw = draw_main;
			read_status();
			last_status = SDL_GetTicks();
		}
	}
}

int main(int argc, char **argv)
{
	int i;

	if (argc < 2) {
		fprintf(stderr, "usage: abwifi <font.ttf>\n");
		return 2;
	}
	pads_back_later();
	test_mode = getenv("AB_WIFI_TEST") != NULL;
	app_dir = env_or("AB_APP_DIR", ".");
	if (test_mode) {
		sysfs_net = env_or("AB_WIFI_SYSFS", sysfs_net);
		ctrl_dir = env_or("AB_WIFI_CTRL", ctrl_dir);
		conf_path = env_or("AB_WIFI_CONF", conf_path);
		run_dir = env_or("AB_WIFI_RUN", "/tmp/abwifi-test");
		ssid_cfg = env_or("AB_WIFI_SSIDCFG", "/nonexistent/ssid.cfg");
		root = env_or("MW_ROOT", "");
	}
	mkdir(run_dir, 0755);
	nkeys = parse_script(getenv("AB_KEYS"), keys, 64, 1);
	nshots = parse_script(getenv("AB_SHOTS"), shots, 32, 0);
	script_step = (Uint32)atoi(env_or("AB_STEP_MS", "40"));
	if (getenv("AB_QUIT_MS"))
		quit_at = (Uint32)atoi(getenv("AB_QUIT_MS"));
	signal(SIGPIPE, SIG_IGN);

	font_data = read_file(argv[1], NULL);
	if (font_data == NULL || !stbtt_InitFont(&font, font_data, stbtt_GetFontOffsetForIndex(font_data, 0))) {
		logmsg("cannot load the font %s", argv[1]);
		return 3;
	}
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
		logmsg("SDL_Init: %s", SDL_GetError());
		return 3;
	}
	{
		/* the launcher's pad database (app_env.sh gives AB_PAD_DB only to abpadd, so it is found here too):
		 * the kernel's, then AutoBleem's - a DualShock 4 over Bluetooth is only known through it */
		char list[1024], *p, *save = NULL;
		const char *db = getenv("AB_PAD_DB");
		if (db && *db)
			snprintf(list, sizeof(list), "%s", db);
		else
			snprintf(list, sizeof(list), "/etc/autobleem/gamecontrollerdb.txt:%s/Autobleem/bin/autobleem/gamecontrollerdb.txt",
				 env_or("AB_ROOT", "/media"));
		for (p = strtok_r(list, ":", &save); p; p = strtok_r(NULL, ":", &save)) {
			struct stat s;
			int n;
			if (stat(p, &s) != 0)
				continue;
			n = SDL_GameControllerAddMappingsFromFile(p);
			if (n < 0)
				logmsg("pad mappings %s: %s", p, SDL_GetError());
			else
				logmsg("pad mappings: %d from %s", n, p);
		}
	}
	{
		/* the window made at the desktop's own size, as AutoBleem's launcher makes it: a 1280x720 window
		 * made full screen afterwards kept a 1280x720 surface on the console while SDL drew for the whole
		 * screen - only its top-left part showed, magnified */
		SDL_DisplayMode mode;
		int ww = W, wh = H;
		if (!test_mode && SDL_GetDesktopDisplayMode(0, &mode) == 0 && mode.w > 0 && mode.h > 0)
			ww = mode.w, wh = mode.h;
		logmsg("display: %dx%d", ww, wh);
		win = SDL_CreateWindow("Wi-Fi Fix", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, ww, wh,
				       test_mode ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
	}
	if (win == NULL) {
		logmsg("SDL_CreateWindow: %s", SDL_GetError());
		SDL_Quit();
		return 3;
	}
	ren = SDL_CreateRenderer(win, -1, test_mode ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	if (ren == NULL)
		ren = SDL_CreateRenderer(win, -1, 0);
	if (ren == NULL) {
		logmsg("SDL_CreateRenderer: %s", SDL_GetError());
		SDL_Quit();
		return 3;
	}
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	SDL_RenderSetLogicalSize(ren, W, H);
	{
		int ww, wh, ow, oh;
		SDL_GetWindowSize(win, &ww, &wh);
		SDL_GetRendererOutputSize(ren, &ow, &oh);
		logmsg("window %dx%d, drawing %dx%d, laid out at %dx%d", ww, wh, ow, oh, W, H);
	}
	SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
	SDL_ShowCursor(SDL_DISABLE);
	make_circle();
	load_buttons(argv[1]);
	t0 = SDL_GetTicks();
	for (i = 0; i < SDL_NumJoysticks(); i++)
		if (SDL_IsGameController(i))
			SDL_GameControllerOpen(i);
		else
		{
			char guid[40];
			SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof(guid));
			logmsg("pad %d (%s, %s): no mapping", i, SDL_JoystickNameForIndex(i), guid);
		}

	busy_frame("Starting the Wi-Fi...", 0);
	read_system();
	bring_up();
	main_screen();
	logmsg("exit: the Wi-Fi stays %s", wpa_up ? "on" : "off");

	wpa_disconnect();
	for (i = 0; i < CACHE_SIZE; i++)
		if (cache[i].tex)
			SDL_DestroyTexture(cache[i].tex);
	SDL_DestroyTexture(tex_buttons);
	SDL_DestroyRenderer(ren);
	SDL_DestroyWindow(win);
	SDL_Quit();
	return 0;
}
