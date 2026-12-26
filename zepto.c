/*
 * zepto - a tiny, monolithic, portable TUI text editor
 *
 * Features: Save, Save As, Load, Find, Find & Replace, Grep, Exit
 * Keys: F1-F7 (also clickable top bar buttons when mouse is supported)
 *
 * Build: cc -std=c99 -Wall -Wextra -pedantic -o zepto zepto.c
 *        (On Windows with MSVC: cl /W3 zepto.c)
 *
 * Portability notes:
 * - Single file, C99, standard library + minimal platform terminal code.
 * - Files are read/written in binary mode and edited as raw bytes, so any
 *   encoding is preserved exactly on save (UTF-8, UTF-16, Latin-1, etc.).
 * - Terminal UI uses ANSI escape sequences on POSIX; Windows console API on Win32.
 */

#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32) || defined(_WIN64)
#define ZEPTO_WIN 1
#include <conio.h>
#include <io.h>
#include <windows.h>
#else
#define ZEPTO_POSIX 1
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <termios.h>
#include <unistd.h>
#include <sys/wait.h>
#endif

/* ---------- constants ---------- */
#define ZEPTO_VERSION "0.1"
#define TAB_STOP_DEFAULT 4
#define MAX_PROMPT 1024
#define MAX_MATCHES 1024

enum {
    KEY_NONE = 0,
    KEY_CHAR = 1,
    KEY_UP = 1000,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PGUP,
    KEY_PGDN,
    KEY_DEL,
    KEY_BACKSPACE,
    KEY_ENTER,
    KEY_TAB,
    KEY_ESC,
    KEY_F1,
    KEY_F2,
    KEY_F3,
    KEY_F4,
    KEY_F5,
    KEY_F6,
    KEY_F7,
    KEY_F8,
    KEY_CTRL_S,
    KEY_CTRL_Q,
    KEY_CTRL_F,
    KEY_CTRL_G,
    KEY_CTRL_L,
    KEY_CTRL_H,
    KEY_CTRL_LEFT,
    KEY_CTRL_RIGHT,
    KEY_CTRL_HOME,
    KEY_CTRL_END,
    KEY_RESIZE,
    KEY_MOUSE
};

typedef struct {
    int kind;       /* KEY_* */
    int ch;         /* byte/value for KEY_CHAR or mouse button */
    int mouse_x;    /* 1-based */
    int mouse_y;    /* 1-based */
} KeyEvent;

/* ---------- editor state ---------- */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} Buffer;

typedef struct {
    char default_save_dir[1024];
    char default_open_dir[1024];
    char documents_dir[1024];
    char default_encoding[64];
    char file_picker[32]; /* auto, zenity, kdialog, yad, none */
    int tab_stop;
    int mouse_enabled;
    int show_line_numbers;
    /* key bindings (stored as key kind names) */
    char key_save[32];
    char key_saveas[32];
    char key_load[32];
    char key_find[32];
    char key_replace[32];
    char key_grep[32];
    char key_exit[32];
    char key_help[32];
    char key_up[32];
    char key_down[32];
    char key_left[32];
    char key_right[32];
    char key_home[32];
    char key_end[32];
    char key_pgup[32];
    char key_pgdn[32];
    char key_word_left[32];
    char key_word_right[32];
    char key_top[32];
    char key_bottom[32];
} Config;

typedef struct {
    Buffer buf;
    size_t cursor;      /* byte offset */
    size_t row;         /* 0-based line */
    size_t col;         /* 0-based visual column (tabs expanded) */
    size_t preferred_col;
    size_t scroll_row;  /* top line shown */
    size_t scroll_col;  /* left visual col shown */
    char filename[1024];
    char encoding[64];  /* current/load-save encoding label */
    int modified;
    int running;
    char status[256];
    char message[256];
    /* search state */
    char last_search[256];
    size_t last_match;  /* byte offset */
    int has_last_match;
} Editor;

static Editor E;
static Config CFG;

/* ---------- terminal state ---------- */
#if ZEPTO_POSIX
static struct termios orig_termios;
static int raw_mode_on = 0;
#endif

static int term_rows = 24;
static int term_cols = 80;
static volatile sig_atomic_t g_resized = 0;

/* ---------- utilities ---------- */
static void die(const char *fmt, ...) {
    va_list ap;
#if ZEPTO_POSIX
    if (raw_mode_on) {
        /* best effort restore */
        { const char *seq = "\x1b[?1000l\x1b[?1006l\x1b[?25h\x1b[0m\x1b[2J\x1b[H"; write(STDOUT_FILENO, seq, strlen(seq)); }
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios);
        raw_mode_on = 0;
    }
#endif
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n);
    if (!q && n != 0) die("out of memory");
    return q;
}



static void set_message(Editor *e, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->message, sizeof(e->message), fmt, ap);
    va_end(ap);
}

/* ---------- buffer ---------- */
static void buf_init(Buffer *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void buf_reserve(Buffer *b, size_t extra) {
    size_t need = b->len + extra + 1;
    size_t cap;
    char *nd;
    if (need <= b->cap) return;
    cap = b->cap ? b->cap * 2 : 1024;
    while (cap < need) cap *= 2;
    nd = (char *)xrealloc(b->data, cap);
    b->data = nd;
    b->cap = cap;
}

static void buf_insert(Buffer *b, size_t pos, const char *s, size_t n) {
    if (pos > b->len) pos = b->len;
    buf_reserve(b, n);
    memmove(b->data + pos + n, b->data + pos, b->len - pos);
    memcpy(b->data + pos, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void buf_delete(Buffer *b, size_t pos, size_t n) {
    if (pos > b->len) return;
    if (n > b->len - pos) n = b->len - pos;
    memmove(b->data + pos, b->data + pos + n, b->len - pos - n);
    b->len -= n;
    if (b->data) b->data[b->len] = '\0';
}

static void buf_free(Buffer *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

/* ---------- config / paths ---------- */
static void trim_str(char *s) {
    char *p = s;
    char *end;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) { end--; *end = '\0'; }
}

static void expand_tilde(const char *in, char *out, size_t outsz) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home) home = getenv("USERPROFILE");
#endif
    if (in[0] == '~' && (in[1] == '/' || in[1] == '\\' || in[1] == '\0') && home) {
        snprintf(out, outsz, "%s%s", home, in + 1);
    } else {
        snprintf(out, outsz, "%s", in);
    }
}

static void join_path(char *out, size_t outsz, const char *a, const char *b) {
    size_t la;
    if (!a || !a[0]) { snprintf(out, outsz, "%s", b ? b : ""); return; }
    if (!b || !b[0]) { snprintf(out, outsz, "%s", a); return; }
    la = strlen(a);
    if (a[la-1] == '/' || a[la-1] == '\\') snprintf(out, outsz, "%s%s", a, b);
    else snprintf(out, outsz, "%s/%s", a, b);
}

static void get_timestamp(char *out, size_t outsz) {
    time_t t = time(NULL);
    struct tm *tmv;
#ifdef _WIN32
    struct tm local_tm;
    localtime_s(&local_tm, &t);
    tmv = &local_tm;
#else
    tmv = localtime(&t);
#endif
    if (tmv) strftime(out, outsz, "%Y%m%d_%H%M%S", tmv);
    else snprintf(out, outsz, "unknown");
}

static void config_defaults(Config *c) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home) home = getenv("USERPROFILE");
#endif
    memset(c, 0, sizeof(*c));
    if (home && home[0]) {
        snprintf(c->default_save_dir, sizeof(c->default_save_dir), "%s", home);
        snprintf(c->default_open_dir, sizeof(c->default_open_dir), "%s", home);
        snprintf(c->documents_dir, sizeof(c->documents_dir), "%s/Documents", home);
    } else {
        snprintf(c->default_save_dir, sizeof(c->default_save_dir), ".");
        snprintf(c->default_open_dir, sizeof(c->default_open_dir), ".");
        snprintf(c->documents_dir, sizeof(c->documents_dir), "/Home/user/Documents");
    }
    snprintf(c->default_encoding, sizeof(c->default_encoding), "raw");
    snprintf(c->file_picker, sizeof(c->file_picker), "auto");
    c->tab_stop = 4;
    c->mouse_enabled = 1;
    c->show_line_numbers = 0;
    snprintf(c->key_save, sizeof(c->key_save), "F1");
    snprintf(c->key_saveas, sizeof(c->key_saveas), "F2");
    snprintf(c->key_load, sizeof(c->key_load), "F3");
    snprintf(c->key_find, sizeof(c->key_find), "F4");
    snprintf(c->key_replace, sizeof(c->key_replace), "F5");
    snprintf(c->key_grep, sizeof(c->key_grep), "F6");
    snprintf(c->key_exit, sizeof(c->key_exit), "F7");
    snprintf(c->key_help, sizeof(c->key_help), "F8");
    snprintf(c->key_up, sizeof(c->key_up), "Up");
    snprintf(c->key_down, sizeof(c->key_down), "Down");
    snprintf(c->key_left, sizeof(c->key_left), "Left");
    snprintf(c->key_right, sizeof(c->key_right), "Right");
    snprintf(c->key_home, sizeof(c->key_home), "Home");
    snprintf(c->key_end, sizeof(c->key_end), "End");
    snprintf(c->key_pgup, sizeof(c->key_pgup), "PageUp");
    snprintf(c->key_pgdn, sizeof(c->key_pgdn), "PageDown");
    snprintf(c->key_word_left, sizeof(c->key_word_left), "Ctrl+Left");
    snprintf(c->key_word_right, sizeof(c->key_word_right), "Ctrl+Right");
    snprintf(c->key_top, sizeof(c->key_top), "Ctrl+Home");
    snprintf(c->key_bottom, sizeof(c->key_bottom), "Ctrl+End");
}

static int config_parse_bool(const char *v, int defv) {
    if (!v) return defv;
    if (strcmp(v,"1")==0 || strcmp(v,"true")==0 || strcmp(v,"yes")==0 || strcmp(v,"on")==0) return 1;
    if (strcmp(v,"0")==0 || strcmp(v,"false")==0 || strcmp(v,"no")==0 || strcmp(v,"off")==0) return 0;
    return defv;
}

static void config_set(Config *c, const char *key, const char *val) {
    char expanded[1024];
    expand_tilde(val, expanded, sizeof(expanded));
    if (strcmp(key,"default_save_dir")==0) snprintf(c->default_save_dir,sizeof(c->default_save_dir),"%.1023s",expanded);
    else if (strcmp(key,"default_open_dir")==0) snprintf(c->default_open_dir,sizeof(c->default_open_dir),"%.1023s",expanded);
    else if (strcmp(key,"documents_dir")==0) snprintf(c->documents_dir,sizeof(c->documents_dir),"%.1023s",expanded);
    else if (strcmp(key,"default_encoding")==0) snprintf(c->default_encoding,sizeof(c->default_encoding),"%.63s",val);
    else if (strcmp(key,"file_picker")==0) snprintf(c->file_picker,sizeof(c->file_picker),"%.31s",val);
    else if (strcmp(key,"tab_stop")==0) { int n = atoi(val); if (n>0 && n<16) c->tab_stop = n; }
    else if (strcmp(key,"mouse")==0) c->mouse_enabled = config_parse_bool(val, c->mouse_enabled);
    else if (strcmp(key,"show_line_numbers")==0) c->show_line_numbers = config_parse_bool(val, c->show_line_numbers);
    else if (strcmp(key,"key_save")==0) snprintf(c->key_save,sizeof(c->key_save),"%.31s",val);
    else if (strcmp(key,"key_saveas")==0) snprintf(c->key_saveas,sizeof(c->key_saveas),"%.31s",val);
    else if (strcmp(key,"key_load")==0) snprintf(c->key_load,sizeof(c->key_load),"%.31s",val);
    else if (strcmp(key,"key_find")==0) snprintf(c->key_find,sizeof(c->key_find),"%.31s",val);
    else if (strcmp(key,"key_replace")==0) snprintf(c->key_replace,sizeof(c->key_replace),"%.31s",val);
    else if (strcmp(key,"key_grep")==0) snprintf(c->key_grep,sizeof(c->key_grep),"%.31s",val);
    else if (strcmp(key,"key_exit")==0) snprintf(c->key_exit,sizeof(c->key_exit),"%.31s",val);
    else if (strcmp(key,"key_help")==0) snprintf(c->key_help,sizeof(c->key_help),"%.31s",val);
    else if (strcmp(key,"key_up")==0) snprintf(c->key_up,sizeof(c->key_up),"%.31s",val);
    else if (strcmp(key,"key_down")==0) snprintf(c->key_down,sizeof(c->key_down),"%.31s",val);
    else if (strcmp(key,"key_left")==0) snprintf(c->key_left,sizeof(c->key_left),"%.31s",val);
    else if (strcmp(key,"key_right")==0) snprintf(c->key_right,sizeof(c->key_right),"%.31s",val);
    else if (strcmp(key,"key_home")==0) snprintf(c->key_home,sizeof(c->key_home),"%.31s",val);
    else if (strcmp(key,"key_end")==0) snprintf(c->key_end,sizeof(c->key_end),"%.31s",val);
    else if (strcmp(key,"key_pgup")==0) snprintf(c->key_pgup,sizeof(c->key_pgup),"%.31s",val);
    else if (strcmp(key,"key_pgdn")==0) snprintf(c->key_pgdn,sizeof(c->key_pgdn),"%.31s",val);
    else if (strcmp(key,"key_word_left")==0) snprintf(c->key_word_left,sizeof(c->key_word_left),"%.31s",val);
    else if (strcmp(key,"key_word_right")==0) snprintf(c->key_word_right,sizeof(c->key_word_right),"%.31s",val);
    else if (strcmp(key,"key_top")==0) snprintf(c->key_top,sizeof(c->key_top),"%.31s",val);
    else if (strcmp(key,"key_bottom")==0) snprintf(c->key_bottom,sizeof(c->key_bottom),"%.31s",val);
}

static void config_load_file(Config *c, const char *path) {
    FILE *f = fopen(path, "r");
    char line[1200];
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        char *eq;
        char *hash;
        char key[256];
        char val[1024];
        trim_str(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        hash = strchr(line, '#');
        /* only treat # as comment if preceded by space or at start */
        if (hash && hash != line && isspace((unsigned char)hash[-1])) *hash = '\0';
        trim_str(line);
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        strncpy(key, line, sizeof(key)-1); key[sizeof(key)-1] = '\0';
        strncpy(val, eq+1, sizeof(val)-1); val[sizeof(val)-1] = '\0';
        trim_str(key); trim_str(val);
        if (key[0]) config_set(c, key, val);
    }
    fclose(f);
}

static void config_load(Config *c) {
    char path[1200];
    const char *home = getenv("HOME");
#ifdef _WIN32
    const char *appdata = getenv("APPDATA");
    if (!home) home = getenv("USERPROFILE");
#endif
    config_defaults(c);
    /* system */
    config_load_file(c, "/etc/zepto/zepto.conf");
    /* user config */
    if (home && home[0]) {
        snprintf(path, sizeof(path), "%s/.config/zepto/zepto.conf", home);
        config_load_file(c, path);
        snprintf(path, sizeof(path), "%s/.zeptorc", home);
        config_load_file(c, path);
    }
#ifdef _WIN32
    if (appdata && appdata[0]) {
        snprintf(path, sizeof(path), "%s\\zepto\\zepto.conf", appdata);
        config_load_file(c, path);
    }
#endif
    /* local */
    config_load_file(c, "zepto.conf");
}
/* ---------- platform: terminal ---------- */
#if ZEPTO_POSIX
static void handle_winch(int sig) {
    (void)sig;
    g_resized = 1;
}

static void update_window_size(void) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        term_cols = (int)ws.ws_col;
        term_rows = (int)ws.ws_row;
    } else {
        term_cols = 80;
        term_rows = 24;
    }
    if (term_rows < 5) term_rows = 5;
    if (term_cols < 20) term_cols = 20;
}

static void disable_raw_mode(void) {
    if (!raw_mode_on) return;
    /* disable mouse + show cursor */
    { const char *seq = "\x1b[?1000l\x1b[?1006l\x1b[?25h"; write(STDOUT_FILENO, seq, strlen(seq)); }
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios);
    raw_mode_on = 0;
}

static void enable_raw_mode(void) {
    struct termios raw;
    if (tcgetattr(STDIN_FILENO, &orig_termios) == -1) return;
    raw = orig_termios;
    raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= ~(OPOST);
    raw.c_cflag |= (CS8);
    raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 1; /* 100ms */
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) == -1) return;
    raw_mode_on = 1;
    atexit(disable_raw_mode);
    /* enable mouse (basic + SGR) */
    if (CFG.mouse_enabled) {
        const char *seq = "\x1b[?1000h\x1b[?1006h";
        write(STDOUT_FILENO, seq, strlen(seq));
    }
}

static int read_byte(unsigned char *c) {
    int n;
    while ((n = (int)read(STDIN_FILENO, c, 1)) == 0) {
        if (g_resized) return 0;
    }
    if (n < 0) {
        if (errno == EINTR) return 0;
        return -1;
    }
    return 1;
}

static int read_byte_timeout(unsigned char *c, int ms) {
    fd_set fds;
    struct timeval tv;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0) return 0;
    return read_byte(c);
}
static KeyEvent read_key_posix(void) {
    KeyEvent ev;
    unsigned char c = 0;
    int r;
    memset(&ev, 0, sizeof(ev));
    for (;;) {
        if (g_resized) {
            g_resized = 0;
            update_window_size();
            ev.kind = KEY_RESIZE;
            return ev;
        }
        r = read_byte(&c);
        if (r == 0) continue;
        if (r < 0) { ev.kind = KEY_NONE; return ev; }
        break;
    }

    if (c == 27) {
        unsigned char seq[8];
        memset(seq, 0, sizeof(seq));
        if (read_byte_timeout(&seq[0], 60) <= 0) { ev.kind = KEY_ESC; return ev; }
        if (read_byte_timeout(&seq[1], 60) <= 0) { ev.kind = KEY_ESC; return ev; }

        if (seq[0] == '[') {
            /* SGR mouse: ESC [ < ... M/m */
            if (seq[1] == '<') {
                char buf[32];
                int bl = 0;
                unsigned char t = 0;
                while (bl < (int)sizeof(buf) - 1) {
                    if (read_byte_timeout(&t, 60) <= 0) break;
                    buf[bl++] = (char)t;
                    if (t == 'M' || t == 'm') break;
                }
                buf[bl] = '\0';
                {
                    int cb=0,cx=0,cy=0; char kindc = 0;
                    if (sscanf(buf, "%d;%d;%d%c", &cb, &cx, &cy, &kindc) >= 3) {
                        if (kindc == 'M' && (cb == 0 || cb == 32 || cb == 64)) {
                            ev.kind = KEY_MOUSE; ev.ch = cb; ev.mouse_x = cx; ev.mouse_y = cy; return ev;
                        }
                    }
                }
                ev.kind = KEY_NONE; return ev;
            }

            /* numeric CSI: ESC [ <num> [;...] ~ or letter */
            if (seq[1] >= '0' && seq[1] <= '9') {
                char buf[32];
                int bl = 0;
                unsigned char t = 0;
                buf[bl++] = (char)seq[1];
                while (bl < (int)sizeof(buf) - 1) {
                    if (read_byte_timeout(&t, 60) <= 0) break;
                    buf[bl++] = (char)t;
                    if ((t >= 'A' && t <= 'Z') || (t >= 'a' && t <= 'z') || t == '~') break;
                }
                buf[bl] = '\0';
                {
                    int num = atoi(buf);
                    char termc = buf[bl-1];
                    /* Ctrl+arrows/home/end: 1;5C/D/H/F */
                    if (strcmp(buf, "1;5C") == 0 || strcmp(buf, "5C") == 0) { ev.kind = KEY_CTRL_RIGHT; return ev; }
                    if (strcmp(buf, "1;5D") == 0 || strcmp(buf, "5D") == 0) { ev.kind = KEY_CTRL_LEFT; return ev; }
                    if (strcmp(buf, "1;5H") == 0 || strcmp(buf, "5H") == 0) { ev.kind = KEY_CTRL_HOME; return ev; }
                    if (strcmp(buf, "1;5F") == 0 || strcmp(buf, "5F") == 0) { ev.kind = KEY_CTRL_END; return ev; }
                    if (termc == '~') {
                        switch (num) {
                            case 1: ev.kind = KEY_HOME; return ev;
                            case 3: ev.kind = KEY_DEL; return ev;
                            case 4: ev.kind = KEY_END; return ev;
                            case 5: ev.kind = KEY_PGUP; return ev;
                            case 6: ev.kind = KEY_PGDN; return ev;
                            case 7: ev.kind = KEY_HOME; return ev;
                            case 8: ev.kind = KEY_END; return ev;
                            case 11: ev.kind = KEY_F1; return ev;
                            case 12: ev.kind = KEY_F2; return ev;
                            case 13: ev.kind = KEY_F3; return ev;
                            case 14: ev.kind = KEY_F4; return ev;
                            case 15: ev.kind = KEY_F5; return ev;
                            case 17: ev.kind = KEY_F6; return ev;
                            case 18: ev.kind = KEY_F7; return ev;
                            case 19: ev.kind = KEY_F8; return ev;
                            default: break;
                        }
                    }
                }
                ev.kind = KEY_NONE; return ev;
            }

            switch (seq[1]) {
                case 'A': ev.kind = KEY_UP; return ev;
                case 'B': ev.kind = KEY_DOWN; return ev;
                case 'C': ev.kind = KEY_RIGHT; return ev;
                case 'D': ev.kind = KEY_LEFT; return ev;
                case 'H': ev.kind = KEY_HOME; return ev;
                case 'F': ev.kind = KEY_END; return ev;
                case 'Z': ev.kind = KEY_TAB; return ev;
                /* basic X10 mouse: ESC [ M b x y */
                case 'M': {
                    unsigned char b=0,x=0,y=0;
                    if (read_byte_timeout(&b, 60) <= 0) { ev.kind = KEY_NONE; return ev; }
                    if (read_byte_timeout(&x, 60) <= 0) { ev.kind = KEY_NONE; return ev; }
                    if (read_byte_timeout(&y, 60) <= 0) { ev.kind = KEY_NONE; return ev; }
                    ev.kind = KEY_MOUSE;
                    ev.ch = (b - 32) & 3;
                    ev.mouse_x = (int)(unsigned char)x - 32;
                    ev.mouse_y = (int)(unsigned char)y - 32;
                    return ev;
                }
                default: break;
            }
            ev.kind = KEY_NONE;
            return ev;
        } else if (seq[0] == 'O') {
            switch (seq[1]) {
                case 'P': ev.kind = KEY_F1; return ev;
                case 'Q': ev.kind = KEY_F2; return ev;
                case 'R': ev.kind = KEY_F3; return ev;
                case 'S': ev.kind = KEY_F4; return ev;
                case 'H': ev.kind = KEY_HOME; return ev;
                case 'F': ev.kind = KEY_END; return ev;
                default: break;
            }
            ev.kind = KEY_NONE;
            return ev;
        }
        ev.kind = KEY_ESC;
        return ev;
    }

    if (c == '\r' || c == '\n') { ev.kind = KEY_ENTER; return ev; }
    if (c == 127 || c == 8) { ev.kind = KEY_BACKSPACE; return ev; }
    if (c == '\t') { ev.kind = KEY_TAB; return ev; }
    if (c == 19) { ev.kind = KEY_CTRL_S; return ev; }
    if (c == 17) { ev.kind = KEY_CTRL_Q; return ev; }
    if (c == 6)  { ev.kind = KEY_CTRL_F; return ev; }
    if (c == 7)  { ev.kind = KEY_CTRL_G; return ev; }
    if (c == 12) { ev.kind = KEY_CTRL_L; return ev; }
    if (c < 32) { ev.kind = KEY_NONE; return ev; }

    ev.kind = KEY_CHAR;
    ev.ch = c;
    return ev;
}
#else /* ZEPTO_WIN */

static DWORD orig_in_mode = 0;
static DWORD orig_out_mode = 0;
static int console_modes_saved = 0;

static void update_window_size(void) {
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetConsoleScreenBufferInfo(h, &csbi)) {
        term_cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        term_rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    } else {
        term_cols = 80;
        term_rows = 24;
    }
    if (term_rows < 5) term_rows = 5;
    if (term_cols < 20) term_cols = 20;
}

static void disable_raw_mode(void) {
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (console_modes_saved) {
        SetConsoleMode(hin, orig_in_mode);
        SetConsoleMode(hout, orig_out_mode);
    }
}

static void enable_raw_mode(void) {
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD in_mode = 0, out_mode = 0;
    if (!GetConsoleMode(hin, &orig_in_mode)) return;
    if (!GetConsoleMode(hout, &orig_out_mode)) { orig_out_mode = 0; }
    console_modes_saved = 1;
    in_mode = orig_in_mode;
    in_mode &= ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT);
    in_mode |= ENABLE_EXTENDED_FLAGS | ENABLE_WINDOW_INPUT | ENABLE_MOUSE_INPUT;
    SetConsoleMode(hin, in_mode);
    out_mode = orig_out_mode;
    out_mode |= 0x0004; /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */
    SetConsoleMode(hout, out_mode);
    atexit(disable_raw_mode);
}

static KeyEvent read_key_win(void) {
    KeyEvent ev;
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    INPUT_RECORD rec;
    DWORD nread = 0;
    memset(&ev, 0, sizeof(ev));
    for (;;) {
        if (!ReadConsoleInputA(hin, &rec, 1, &nread)) { ev.kind = KEY_NONE; return ev; }
        if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
            update_window_size();
            ev.kind = KEY_RESIZE;
            return ev;
        }
        if (rec.EventType == MOUSE_EVENT) {
            MOUSE_EVENT_RECORD me = rec.Event.MouseEvent;
            if (me.dwEventFlags == 0 && (me.dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED)) {
                ev.kind = KEY_MOUSE;
                ev.ch = 0;
                ev.mouse_x = (int)me.dwMousePosition.X + 1;
                ev.mouse_y = (int)me.dwMousePosition.Y + 1;
                return ev;
            }
            continue;
        }
        if (rec.EventType != KEY_EVENT) continue;
        if (!rec.Event.KeyEvent.bKeyDown) continue;
        {
            WORD vk = rec.Event.KeyEvent.wVirtualKeyCode;
            char ch = rec.Event.KeyEvent.uChar.AsciiChar;
            switch (vk) {
                case VK_UP: ev.kind = KEY_UP; return ev;
                case VK_DOWN: ev.kind = KEY_DOWN; return ev;
                case VK_LEFT: ev.kind = KEY_LEFT; return ev;
                case VK_RIGHT: ev.kind = KEY_RIGHT; return ev;
                case VK_HOME: ev.kind = KEY_HOME; return ev;
                case VK_END: ev.kind = KEY_END; return ev;
                case VK_PRIOR: ev.kind = KEY_PGUP; return ev;
                case VK_NEXT: ev.kind = KEY_PGDN; return ev;
                case VK_DELETE: ev.kind = KEY_DEL; return ev;
                case VK_BACK: ev.kind = KEY_BACKSPACE; return ev;
                case VK_RETURN: ev.kind = KEY_ENTER; return ev;
                case VK_TAB: ev.kind = KEY_TAB; return ev;
                case VK_ESCAPE: ev.kind = KEY_ESC; return ev;
                case VK_F1: ev.kind = KEY_F1; return ev;
                case VK_F2: ev.kind = KEY_F2; return ev;
                case VK_F3: ev.kind = KEY_F3; return ev;
                case VK_F4: ev.kind = KEY_F4; return ev;
                case VK_F5: ev.kind = KEY_F5; return ev;
                case VK_F6: ev.kind = KEY_F6; return ev;
                case VK_F7: ev.kind = KEY_F7; return ev;
                case VK_F8: ev.kind = KEY_F8; return ev;
                default: break;
            }
            if (ch == 19) { ev.kind = KEY_CTRL_S; return ev; }
            if (ch == 17) { ev.kind = KEY_CTRL_Q; return ev; }
            if (ch == 6)  { ev.kind = KEY_CTRL_F; return ev; }
            if (ch == 7)  { ev.kind = KEY_CTRL_G; return ev; }
            if (ch == 12) { ev.kind = KEY_CTRL_L; return ev; }
            if (ch == '\r' || ch == '\n') { ev.kind = KEY_ENTER; return ev; }
            if (ch == 8) { ev.kind = KEY_BACKSPACE; return ev; }
            if (ch == 9) { ev.kind = KEY_TAB; return ev; }
            if ((unsigned char)ch >= 32) {
                ev.kind = KEY_CHAR;
                ev.ch = (unsigned char)ch;
                return ev;
            }
        }
    }
}
#endif

static KeyEvent read_key(void) {
#if ZEPTO_POSIX
    return read_key_posix();
#else
    return read_key_win();
#endif
}
/* ---------- editor logic ---------- */
static size_t editor_line_start(Editor *e, size_t target_row) {
    size_t i = 0;
    size_t row = 0;
    while (i < e->buf.len && row < target_row) {
        if (e->buf.data[i] == '\n') row++;
        i++;
    }
    return i;
}

static void editor_update_rowcol(Editor *e) {
    size_t i = 0;
    size_t row = 0;
    size_t col = 0;
    size_t line_start = 0;
    while (i < e->cursor && i < e->buf.len) {
        if (e->buf.data[i] == '\n') {
            row++;
            col = 0;
            line_start = i + 1;
        } else if (e->buf.data[i] == '\t') {
            col += (CFG.tab_stop - (col % CFG.tab_stop));
        } else if ((unsigned char)e->buf.data[i] >= 32 || e->buf.data[i] == '\r') {
            /* count as 1 column; for UTF-8 continuation bytes this overcounts
               visually but preserves navigation safety. */
            col++;
        } else {
            col += 2; /* ^X */
        }
        i++;
    }
    (void)line_start;
    e->row = row;
    e->col = col;
}

static size_t editor_cursor_from_row_col(Editor *e, size_t target_row, size_t target_col) {
    size_t pos = editor_line_start(e, target_row);
    size_t col = 0;
    while (pos < e->buf.len && e->buf.data[pos] != '\n') {
        size_t next_col = col;
        unsigned char c = (unsigned char)e->buf.data[pos];
        if (c == '\t') next_col += (CFG.tab_stop - (col % CFG.tab_stop));
        else if (c == '\r') next_col += 1;
        else if (c < 32) next_col += 2;
        else next_col += 1;
        if (next_col > target_col) break;
        col = next_col;
        pos++;
        /* for UTF-8 multibyte, advance continuation bytes as part of same visual unit
           (best-effort: count lead byte as 1 col, continuations as 0) */
        while (pos < e->buf.len && e->buf.data[pos] != '\n') {
            unsigned char cc = (unsigned char)e->buf.data[pos];
            if (cc >= 0x80 && cc < 0xC0) { pos++; continue; } /* continuation */
            break;
        }
    }
    return pos;
}

static size_t editor_line_end(Editor *e, size_t pos) {
    while (pos < e->buf.len && e->buf.data[pos] != '\n') pos++;
    return pos;
}

static size_t editor_total_lines(Editor *e) {
    size_t lines = 1;
    size_t i;
    for (i = 0; i < e->buf.len; i++) if (e->buf.data[i] == '\n') lines++;
    return lines;
}

static void editor_move_left(Editor *e) {
    if (e->cursor == 0) return;
    e->cursor--;
    /* skip UTF-8 continuation bytes backwards */
    while (e->cursor > 0) {
        unsigned char c = (unsigned char)e->buf.data[e->cursor];
        if (c >= 0x80 && c < 0xC0) e->cursor--;
        else break;
    }
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_move_right(Editor *e) {
    if (e->cursor >= e->buf.len) return;
    e->cursor++;
    /* skip UTF-8 continuation bytes forward */
    while (e->cursor < e->buf.len) {
        unsigned char c = (unsigned char)e->buf.data[e->cursor];
        if (c >= 0x80 && c < 0xC0) e->cursor++;
        else break;
    }
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_move_up(Editor *e) {
    if (e->row == 0) { e->cursor = 0; editor_update_rowcol(e); e->preferred_col = e->col; return; }
    e->cursor = editor_cursor_from_row_col(e, e->row - 1, e->preferred_col);
    editor_update_rowcol(e);
}

static void editor_move_down(Editor *e) {
    size_t total = editor_total_lines(e);
    if (e->row + 1 >= total) { e->cursor = e->buf.len; editor_update_rowcol(e); e->preferred_col = e->col; return; }
    e->cursor = editor_cursor_from_row_col(e, e->row + 1, e->preferred_col);
    editor_update_rowcol(e);
}

static void editor_move_home(Editor *e) {
    e->cursor = editor_line_start(e, e->row);
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_move_end(Editor *e) {
    e->cursor = editor_line_end(e, e->cursor);
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_page_up(Editor *e) {
    int page = term_rows - 4;
    int i;
    if (page < 1) page = 1;
    for (i = 0; i < page; i++) editor_move_up(e);
}

static void editor_page_down(Editor *e) {
    int page = term_rows - 4;
    int i;
    if (page < 1) page = 1;
    for (i = 0; i < page; i++) editor_move_down(e);
}

static void editor_insert_bytes(Editor *e, const char *s, size_t n) {
    buf_insert(&e->buf, e->cursor, s, n);
    e->cursor += n;
    e->modified = 1;
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_insert_char(Editor *e, int ch) {
    char c = (char)ch;
    editor_insert_bytes(e, &c, 1);
}

static void editor_newline(Editor *e) {
    char c = '\n';
    /* preserve CRLF if current line uses CRLF */
    editor_insert_bytes(e, &c, 1);
}

static void editor_backspace(Editor *e) {
    size_t start;
    if (e->cursor == 0) return;
    start = e->cursor - 1;
    /* remove UTF-8 continuation bytes */
    while (start > 0 && ((unsigned char)e->buf.data[start] >= 0x80 && (unsigned char)e->buf.data[start] < 0xC0)) start--;
    /* also remove CR if deleting LF in CRLF? better delete just the char */
    buf_delete(&e->buf, start, e->cursor - start);
    e->cursor = start;
    e->modified = 1;
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_delete(Editor *e) {
    size_t end;
    if (e->cursor >= e->buf.len) return;
    end = e->cursor + 1;
    while (end < e->buf.len && ((unsigned char)e->buf.data[end] >= 0x80 && (unsigned char)e->buf.data[end] < 0xC0)) end++;
    buf_delete(&e->buf, e->cursor, end - e->cursor);
    e->modified = 1;
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}
static void editor_scroll(Editor *e) {
    int text_rows = term_rows - 4; /* top bar + menu bar + status + message */
    int gutter = CFG.show_line_numbers ? 5 : 0;
    int text_cols = term_cols - gutter;
    size_t cur_row = e->row;
    size_t cur_col = e->col;
    if (text_rows < 1) text_rows = 1;
    if (text_cols < 8) text_cols = 8;

    if (cur_row < e->scroll_row) e->scroll_row = cur_row;
    if (cur_row >= e->scroll_row + (size_t)text_rows) e->scroll_row = cur_row - (size_t)text_rows + 1;

    if (cur_col < e->scroll_col) e->scroll_col = cur_col;
    if (cur_col >= e->scroll_col + (size_t)(text_cols - 1)) e->scroll_col = cur_col - (size_t)(text_cols - 1) + 1;
}
/* ---------- file picker / encoding helpers ---------- */
static int has_cmd(const char *cmd) {
#if ZEPTO_POSIX
    char buf[512];
    snprintf(buf, sizeof(buf), "command -v %s >/dev/null 2>&1", cmd);
    return system(buf) == 0;
#else
    (void)cmd;
    return 0;
#endif
}

static int run_capture_stdout(char *const argv[], char *out, size_t outsz) {
#if ZEPTO_POSIX
    int fd[2];
    pid_t pid;
    ssize_t n;
    size_t total = 0;
    int status;
    if (pipe(fd) != 0) return 0;
    pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return 0; }
    if (pid == 0) {
        close(fd[0]);
        dup2(fd[1], STDOUT_FILENO);
        /* suppress stderr */
        {
            int dn = open("/dev/null", O_WRONLY);
            if (dn >= 0) { dup2(dn, STDERR_FILENO); if (dn > 2) close(dn); }
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fd[1]);
    while ((n = read(fd[0], out + total, outsz - 1 - total)) > 0) {
        total += (size_t)n;
        if (total >= outsz - 1) break;
    }
    out[total] = '\0';
    close(fd[0]);
    waitpid(pid, &status, 0);
    /* trim newline */
    while (total > 0 && (out[total-1] == '\n' || out[total-1] == '\r')) out[--total] = '\0';
    return (status == 0 && total > 0);
#else
    (void)argv; (void)out; (void)outsz;
    return 0;
#endif
}

static int file_picker_dialog(const char *mode, const char *start_path, char *out, size_t outsz) {
    /* mode: "open" or "save" */
#if ZEPTO_POSIX
    char start[1024];
    const char *picker = CFG.file_picker;
    snprintf(start, sizeof(start), "%s", start_path && start_path[0] ? start_path : CFG.default_open_dir);
    if (!picker || !picker[0]) picker = "auto";

    if (strcmp(picker, "none") == 0) return 0;

    if (strcmp(picker, "zenity") == 0 || (strcmp(picker, "auto") == 0 && has_cmd("zenity"))) {
        if (strcmp(mode, "save") == 0) {
            char *argv[] = { "zenity", "--file-selection", "--save", "--confirm-overwrite", "--filename", start, NULL };
            return run_capture_stdout(argv, out, outsz);
        } else {
            char *argv[] = { "zenity", "--file-selection", "--filename", start, NULL };
            return run_capture_stdout(argv, out, outsz);
        }
    }
    if (strcmp(picker, "kdialog") == 0 || (strcmp(picker, "auto") == 0 && has_cmd("kdialog"))) {
        if (strcmp(mode, "save") == 0) {
            char *argv[] = { "kdialog", "--getsavefilename", start, NULL };
            return run_capture_stdout(argv, out, outsz);
        } else {
            char *argv[] = { "kdialog", "--getopenfilename", start, NULL };
            return run_capture_stdout(argv, out, outsz);
        }
    }
    if (strcmp(picker, "yad") == 0 || (strcmp(picker, "auto") == 0 && has_cmd("yad"))) {
        if (strcmp(mode, "save") == 0) {
            char *argv[] = { "yad", "--file-selection", "--save", "--confirm-overwrite", "--filename", start, NULL };
            return run_capture_stdout(argv, out, outsz);
        } else {
            char *argv[] = { "yad", "--file-selection", "--filename", start, NULL };
            return run_capture_stdout(argv, out, outsz);
        }
    }
#ifdef __APPLE__
    if (strcmp(picker, "auto") == 0 || strcmp(picker, "osascript") == 0) {
        /* minimal osascript fallback */
        if (strcmp(mode, "save") == 0) {
            char *argv[] = { "osascript", "-e", "POSIX path of (choose file name)", NULL };
            return run_capture_stdout(argv, out, outsz);
        } else {
            char *argv[] = { "osascript", "-e", "POSIX path of (choose file)", NULL };
            return run_capture_stdout(argv, out, outsz);
        }
    }
#endif
    return 0;
#else
    /* Windows: use PowerShell dialog */
    char cmd[2048];
    FILE *p;
    char buf[1024];
    size_t total = 0;
    const char *start = (start_path && start_path[0]) ? start_path : ".";
    if (strcmp(mode, "save") == 0) {
        snprintf(cmd, sizeof(cmd),
            "powershell -NoProfile -Command \"Add-Type -AssemblyName System.Windows.Forms; $d=New-Object System.Windows.Forms.SaveFileDialog; $d.InitialDirectory='%s'; $d.Filter='All files (*.*)|*.*'; if($d.ShowDialog() -eq 'OK'){Write-Output $d.FileName}\"",
            start);
    } else {
        snprintf(cmd, sizeof(cmd),
            "powershell -NoProfile -Command \"Add-Type -AssemblyName System.Windows.Forms; $d=New-Object System.Windows.Forms.OpenFileDialog; $d.InitialDirectory='%s'; $d.Filter='All files (*.*)|*.*'; if($d.ShowDialog() -eq 'OK'){Write-Output $d.FileName}\"",
            start);
    }
    p = _popen(cmd, "r");
    if (!p) return 0;
    while (fgets(buf, sizeof(buf), p)) {
        size_t n = strlen(buf);
        if (total + n >= outsz) n = outsz - 1 - total;
        memcpy(out + total, buf, n);
        total += n;
        if (total >= outsz - 1) break;
    }
    out[total] = '\0';
    _pclose(p);
    while (total > 0 && (out[total-1]=='\n' || out[total-1]=='\r')) out[--total] = '\0';
    return total > 0;
#endif
}

static const char *encoding_normalize(const char *enc) {
    if (!enc || !enc[0]) return "raw";
    if (strcmp(enc, "utf8")==0 || strcmp(enc, "UTF8")==0 || strcmp(enc, "utf-8")==0 || strcmp(enc, "UTF-8")==0) return "utf-8";
    if (strcmp(enc, "latin1")==0 || strcmp(enc, "LATIN1")==0 || strcmp(enc, "iso-8859-1")==0 || strcmp(enc, "ISO-8859-1")==0) return "latin1";
    if (strcmp(enc, "utf16le")==0 || strcmp(enc, "UTF16LE")==0 || strcmp(enc, "utf-16le")==0 || strcmp(enc, "UTF-16LE")==0) return "utf-16le";
    if (strcmp(enc, "utf16be")==0 || strcmp(enc, "UTF16BE")==0 || strcmp(enc, "utf-16be")==0 || strcmp(enc, "UTF-16BE")==0) return "utf-16be";
    if (strcmp(enc, "ascii")==0 || strcmp(enc, "ASCII")==0) return "ascii";
    if (strcmp(enc, "raw")==0 || strcmp(enc, "RAW")==0 || strcmp(enc, "binary")==0) return "raw";
    return enc;
}

static int parse_saveas_input(const char *input, char *path_out, size_t pathsz, char *enc_out, size_t encsz) {
    /* Supports: filename -e utf-8  OR  filename --encoding=utf-8 */
    char tmp[1024];
    char *p;
    snprintf(tmp, sizeof(tmp), "%s", input);
    path_out[0] = '\0';
    if (enc_out && encsz) enc_out[0] = '\0';
    p = tmp;
    trim_str(p);
    /* tokenize simply */
    {
        char *tokens[64];
        int nt = 0;
        char *q = p;
        while (*q && nt < 64) {
            while (*q && isspace((unsigned char)*q)) q++;
            if (!*q) break;
            if (*q == '"') {
                q++;
                tokens[nt++] = q;
                while (*q && *q != '"') q++;
                if (*q) { *q = '\0'; q++; }
            } else {
                tokens[nt++] = q;
                while (*q && !isspace((unsigned char)*q)) q++;
                if (*q) { *q = '\0'; q++; }
            }
        }
        {
            int i;
            char rebuilt[1024]; rebuilt[0] = '\0';
            for (i = 0; i < nt; i++) {
                if ((strcmp(tokens[i], "-e") == 0 || strcmp(tokens[i], "--enc")==0 || strcmp(tokens[i], "--encoding")==0) && i + 1 < nt) {
                    if (enc_out && encsz) snprintf(enc_out, encsz, "%s", tokens[i+1]);
                    i++;
                    continue;
                }
                if (strncmp(tokens[i], "--encoding=", 11) == 0) {
                    if (enc_out && encsz) snprintf(enc_out, encsz, "%s", tokens[i] + 11);
                    continue;
                }
                if (rebuilt[0]) strncat(rebuilt, " ", sizeof(rebuilt)-strlen(rebuilt)-1);
                strncat(rebuilt, tokens[i], sizeof(rebuilt)-strlen(rebuilt)-1);
            }
            snprintf(path_out, pathsz, "%s", rebuilt);
        }
    }
    trim_str(path_out);
    return path_out[0] != '\0';
}

/* Basic encoding conversions (best-effort, portable). Internal editor buffer is raw bytes.
 * For "raw"/unknown we pass through. For utf-16/latin1 we convert to/from UTF-8 when possible. */
static int decode_to_utf8(const char *in, size_t inlen, const char *enc, char **out, size_t *outlen) {
    const char *e = encoding_normalize(enc);
    if (strcmp(e, "raw")==0 || strcmp(e, "utf-8")==0 || strcmp(e, "ascii")==0) {
        *out = (char*)malloc(inlen + 1); if (!*out) return 0;
        memcpy(*out, in, inlen); (*out)[inlen] = '\0'; *outlen = inlen; return 1;
    }
    if (strcmp(e, "latin1")==0) {
        /* latin1 -> utf8 */
        size_t extra = 0; size_t i, j = 0;
        for (i=0;i<inlen;i++) if (((unsigned char)in[i]) >= 0x80) extra++;
        *out = (char*)malloc(inlen + extra + 1); if (!*out) return 0;
        for (i=0;i<inlen;i++) {
            unsigned char c = (unsigned char)in[i];
            if (c < 0x80) (*out)[j++] = (char)c;
            else { (*out)[j++] = (char)(0xC0 | (c >> 6)); (*out)[j++] = (char)(0x80 | (c & 0x3F)); }
        }
        (*out)[j] = '\0'; *outlen = j; return 1;
    }
    if (strcmp(e, "utf-16le")==0 || strcmp(e, "utf-16be")==0) {
        int le = (strcmp(e, "utf-16le")==0);
        size_t i = 0; size_t j = 0; size_t cap = inlen * 2 + 1;
        if (inlen >= 2) {
            unsigned char b0=(unsigned char)in[0], b1=(unsigned char)in[1];
            if (b0==0xFF && b1==0xFE) { le = 1; i = 2; }
            else if (b0==0xFE && b1==0xFF) { le = 0; i = 2; }
        }
        *out = (char*)malloc(cap); if (!*out) return 0;
        while (i + 1 < inlen) {
            unsigned int code = le ? ((unsigned char)in[i] | ((unsigned char)in[i+1] << 8))
                                   : (((unsigned char)in[i] << 8) | (unsigned char)in[i+1]);
            i += 2;
            if (code >= 0xD800 && code <= 0xDBFF && i + 1 < inlen) {
                unsigned int code2 = le ? ((unsigned char)in[i] | ((unsigned char)in[i+1] << 8))
                                        : (((unsigned char)in[i] << 8) | (unsigned char)in[i+1]);
                if (code2 >= 0xDC00 && code2 <= 0xDFFF) { code = 0x10000 + ((code - 0xD800) << 10) + (code2 - 0xDC00); i += 2; }
            }
            if (j + 5 >= cap) { char *tmp=(char*)realloc(*out, cap*2); if(!tmp){free(*out);*out=NULL;return 0;} *out=tmp; cap*=2; }
            if (code < 0x80) (*out)[j++] = (char)code;
            else if (code < 0x800) { (*out)[j++] = (char)(0xC0 | (code>>6)); (*out)[j++] = (char)(0x80 | (code&0x3F)); }
            else if (code < 0x10000) { (*out)[j++] = (char)(0xE0 | (code>>12)); (*out)[j++] = (char)(0x80 | ((code>>6)&0x3F)); (*out)[j++] = (char)(0x80 | (code&0x3F)); }
            else { (*out)[j++] = (char)(0xF0 | (code>>18)); (*out)[j++] = (char)(0x80 | ((code>>12)&0x3F)); (*out)[j++] = (char)(0x80 | ((code>>6)&0x3F)); (*out)[j++] = (char)(0x80 | (code&0x3F)); }
        }
        (*out)[j] = '\0'; *outlen = j; return 1;
    }
    /* unknown: pass through */
    *out = (char*)malloc(inlen + 1); if (!*out) return 0;
    memcpy(*out, in, inlen); (*out)[inlen] = '\0'; *outlen = inlen; return 1;
}

static int encode_from_utf8(const char *in, size_t inlen, const char *enc, char **out, size_t *outlen) {
    const char *e = encoding_normalize(enc);
    if (strcmp(e, "raw")==0 || strcmp(e, "utf-8")==0 || strcmp(e, "ascii")==0) {
        *out = (char*)malloc(inlen + 1); if (!*out) return 0;
        memcpy(*out, in, inlen); (*out)[inlen] = '\0'; *outlen = inlen; return 1;
    }
    if (strcmp(e, "latin1")==0) {
        size_t i=0,j=0;
        *out = (char*)malloc(inlen + 1); if (!*out) return 0;
        while (i < inlen) {
            unsigned char c = (unsigned char)in[i];
            unsigned int code = c; size_t adv = 1;
            if ((c & 0x80) == 0) { code = c; adv = 1; }
            else if ((c & 0xE0) == 0xC0 && i+1 < inlen) { code = ((c & 0x1F) << 6) | ((unsigned char)in[i+1] & 0x3F); adv = 2; }
            else if ((c & 0xF0) == 0xE0 && i+2 < inlen) { code = ((c & 0x0F) << 12) | (((unsigned char)in[i+1] & 0x3F)<<6) | ((unsigned char)in[i+2] & 0x3F); adv = 3; }
            else if ((c & 0xF8) == 0xF0 && i+3 < inlen) { code = ((c & 0x07) << 18) | (((unsigned char)in[i+1] & 0x3F)<<12) | (((unsigned char)in[i+2] & 0x3F)<<6) | ((unsigned char)in[i+3] & 0x3F); adv = 4; }
            (*out)[j++] = (code <= 0xFF) ? (char)code : '?';
            i += adv;
        }
        (*out)[j] = '\0'; *outlen = j; return 1;
    }
    if (strcmp(e, "utf-16le")==0 || strcmp(e, "utf-16be")==0) {
        int le = (strcmp(e, "utf-16le")==0);
        size_t i=0,j=0; size_t cap = inlen*2 + 4;
        *out = (char*)malloc(cap); if (!*out) return 0;
        /* BOM */
        if (j+2 >= cap) { char *tmp=(char*)realloc(*out, cap*2); if(!tmp){free(*out);return 0;} *out=tmp; cap*=2; }
        if (le) { (*out)[j++] = (char)0xFF; (*out)[j++] = (char)0xFE; }
        else { (*out)[j++] = (char)0xFE; (*out)[j++] = (char)0xFF; }
        while (i < inlen) {
            unsigned char c = (unsigned char)in[i];
            unsigned int code = c; size_t adv = 1;
            if ((c & 0x80) == 0) { code = c; adv = 1; }
            else if ((c & 0xE0) == 0xC0 && i+1 < inlen) { code = ((c & 0x1F) << 6) | ((unsigned char)in[i+1] & 0x3F); adv = 2; }
            else if ((c & 0xF0) == 0xE0 && i+2 < inlen) { code = ((c & 0x0F) << 12) | (((unsigned char)in[i+1] & 0x3F)<<6) | ((unsigned char)in[i+2] & 0x3F); adv = 3; }
            else if ((c & 0xF8) == 0xF0 && i+3 < inlen) { code = ((c & 0x07) << 18) | (((unsigned char)in[i+1] & 0x3F)<<12) | (((unsigned char)in[i+2] & 0x3F)<<6) | ((unsigned char)in[i+3] & 0x3F); adv = 4; }
            if (j + 4 >= cap) { char *tmp=(char*)realloc(*out, cap*2); if(!tmp){free(*out);return 0;} *out=tmp; cap*=2; }
            if (code <= 0xFFFF) {
                unsigned short u = (unsigned short)code;
                if (le) { (*out)[j++] = (char)(u & 0xFF); (*out)[j++] = (char)((u>>8)&0xFF); }
                else { (*out)[j++] = (char)((u>>8)&0xFF); (*out)[j++] = (char)(u & 0xFF); }
            } else {
                unsigned int v = code - 0x10000;
                unsigned short hi = (unsigned short)(0xD800 + (v >> 10));
                unsigned short lo = (unsigned short)(0xDC00 + (v & 0x3FF));
                if (le) { (*out)[j++]=(char)(hi&0xFF); (*out)[j++]=(char)((hi>>8)&0xFF); (*out)[j++]=(char)(lo&0xFF); (*out)[j++]=(char)((lo>>8)&0xFF); }
                else { (*out)[j++]=(char)((hi>>8)&0xFF); (*out)[j++]=(char)(hi&0xFF); (*out)[j++]=(char)((lo>>8)&0xFF); (*out)[j++]=(char)(lo&0xFF); }
            }
            i += adv;
        }
        (*out)[j] = '\0'; *outlen = j; return 1;
    }
    *out = (char*)malloc(inlen + 1); if (!*out) return 0;
    memcpy(*out, in, inlen); (*out)[inlen] = '\0'; *outlen = inlen; return 1;
}
/* ---------- file I/O ---------- */
static int editor_load(Editor *e, const char *path) {
    FILE *f = fopen(path, "rb");
    long sz;
    char *data;
    size_t nread;
    char *decoded = NULL;
    size_t decoded_len = 0;
    const char *enc = e->encoding[0] ? e->encoding : CFG.default_encoding;
    if (!f) {
        set_message(e, "Cannot open '%s': %s", path, strerror(errno));
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); set_message(e, "Cannot seek '%s': %s", path, strerror(errno)); return -1; }
    sz = ftell(f);
    if (sz < 0) { fclose(f); set_message(e, "Cannot tell '%s': %s", path, strerror(errno)); return -1; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); set_message(e, "Cannot seek '%s': %s", path, strerror(errno)); return -1; }
    data = (char *)malloc((size_t)sz + 1);
    if (!data && sz > 0) { fclose(f); set_message(e, "Out of memory loading '%s'", path); return -1; }
    nread = fread(data, 1, (size_t)sz, f);
    if (nread != (size_t)sz && ferror(f)) { free(data); fclose(f); set_message(e, "Error reading '%s': %s", path, strerror(errno)); return -1; }
    fclose(f);

    /* decode if needed (best-effort) */
    if (!decode_to_utf8(data ? data : "", nread, enc, &decoded, &decoded_len)) {
        free(data);
        set_message(e, "Decode failed for '%s' (%s)", path, enc);
        return -1;
    }
    free(data);

    buf_free(&e->buf);
    e->buf.data = decoded;
    e->buf.len = decoded_len;
    e->buf.cap = decoded_len + 1;
    if (e->buf.data) e->buf.data[e->buf.len] = '\0';
    else { buf_init(&e->buf); }
    e->cursor = 0; e->row = 0; e->col = 0; e->preferred_col = 0;
    e->scroll_row = 0; e->scroll_col = 0;
    e->modified = 0;
    strncpy(e->filename, path, sizeof(e->filename) - 1);
    e->filename[sizeof(e->filename) - 1] = '\0';
    snprintf(e->encoding, sizeof(e->encoding), "%s", encoding_normalize(enc));
    set_message(e, "Loaded '%s' (%lu bytes, %s)", path, (unsigned long)nread, e->encoding);
    return 0;
}

static int editor_save(Editor *e, const char *path) {
    FILE *f;
    size_t nw;
    char *encoded = NULL;
    size_t encoded_len = 0;
    const char *enc = e->encoding[0] ? e->encoding : CFG.default_encoding;
    if (!path || !path[0]) { set_message(e, "No filename"); return -1; }
    if (!encode_from_utf8(e->buf.data ? e->buf.data : "", e->buf.len, enc, &encoded, &encoded_len)) {
        set_message(e, "Encode failed (%s)", enc);
        return -1;
    }
    f = fopen(path, "wb");
    if (!f) { free(encoded); set_message(e, "Cannot save '%s': %s", path, strerror(errno)); return -1; }
    nw = fwrite(encoded, 1, encoded_len, f);
    if (nw != encoded_len) { free(encoded); fclose(f); set_message(e, "Write error '%s': %s", path, strerror(errno)); return -1; }
    if (fclose(f) != 0) { free(encoded); set_message(e, "Close error '%s': %s", path, strerror(errno)); return -1; }
    free(encoded);
    e->modified = 0;
    strncpy(e->filename, path, sizeof(e->filename) - 1);
    e->filename[sizeof(e->filename) - 1] = '\0';
    snprintf(e->encoding, sizeof(e->encoding), "%s", encoding_normalize(enc));
    set_message(e, "Saved '%s' (%lu bytes, %s)", path, (unsigned long)encoded_len, e->encoding);
    return 0;
}
/* ---------- rendering ---------- */
static void ab_append(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t ncap = *cap ? (*cap * 2) : 1024;
        while (ncap < *len + n + 1) ncap *= 2;
        *buf = (char *)xrealloc(*buf, ncap);
        *cap = ncap;
    }
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static void ab_append_str(char **buf, size_t *len, size_t *cap, const char *s) {
    ab_append(buf, len, cap, s, strlen(s));
}

static void ab_append_fmt(char **buf, size_t *len, size_t *cap, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(tmp)) {
        char *dyn = (char *)malloc((size_t)n + 1);
        if (!dyn) return;
        va_start(ap, fmt);
        vsnprintf(dyn, (size_t)n + 1, fmt, ap);
        va_end(ap);
        ab_append(buf, len, cap, dyn, (size_t)n);
        free(dyn);
        return;
    }
    ab_append(buf, len, cap, tmp, (size_t)n);
}

static int is_button_row(int y) { return y == 2; }

static int button_at_col(int x) {
    /* " F1 Save  F2 Save As  F3 Open  F4 Find  F5 Replace  F6 Grep  F7 Exit  F8 Help " */
    if (x >= 1 && x <= 9) return KEY_F1;
    if (x >= 10 && x <= 22) return KEY_F2;
    if (x >= 23 && x <= 31) return KEY_F3;
    if (x >= 32 && x <= 40) return KEY_F4;
    if (x >= 41 && x <= 52) return KEY_F5;
    if (x >= 53 && x <= 61) return KEY_F6;
    if (x >= 62 && x <= 71) return KEY_F7;
    if (x >= 72 && x <= 80) return KEY_F8;
    return KEY_NONE;
}

static void render_row(char **ab, size_t *ablen, size_t *abcap, Editor *e, size_t file_row) {
    size_t pos = editor_line_start(e, file_row);
    size_t col = 0;
    size_t screen_col = 0;
    int gutter = CFG.show_line_numbers ? 5 : 0;
    int cols = term_cols - gutter;
    if (cols < 1) cols = 1;
    /* clear line */
    (void)screen_col;
    while (pos < e->buf.len && e->buf.data[pos] != '\n') {
        unsigned char c = (unsigned char)e->buf.data[pos];
        size_t char_width = 1;
        char out[16];
        int outlen = 0;
        if (c == '\t') {
            size_t next = CFG.tab_stop - (col % CFG.tab_stop);
            size_t k;
            for (k = 0; k < next; k++) {
                if (col >= e->scroll_col && (int)(col - e->scroll_col) < cols) {
                    ab_append(ab, ablen, abcap, " ", 1);
                }
                col++;
            }
            pos++;
            continue;
        } else if (c == '\r') {
            /* hide CR (common in CRLF) */
            pos++;
            continue;
        } else if (c < 32) {
            out[0] = '^';
            out[1] = (char)('@' + c);
            outlen = 2;
            char_width = 2;
        } else if (c < 127) {
            out[0] = (char)c;
            outlen = 1;
            char_width = 1;
        } else {
            /* UTF-8 lead or raw high byte: emit as-is; continuation bytes follow */
            out[0] = (char)c;
            outlen = 1;
            char_width = 1;
            /* if this is a UTF-8 lead byte, gather continuation bytes */
            if (c >= 0xC0) {
                size_t j = pos + 1;
                while (j < e->buf.len && outlen < (int)sizeof(out) - 1) {
                    unsigned char cc = (unsigned char)e->buf.data[j];
                    if (cc >= 0x80 && cc < 0xC0) { out[outlen++] = (char)cc; j++; }
                    else break;
                }
                /* treat whole sequence as width 1 for display (best-effort) */
                if (col >= e->scroll_col && (int)(col - e->scroll_col) < cols) {
                    ab_append(ab, ablen, abcap, out, (size_t)outlen);
                }
                col += char_width;
                pos = j;
                continue;
            }
        }
        if (col >= e->scroll_col && (int)(col - e->scroll_col) < cols) {
            ab_append(ab, ablen, abcap, out, (size_t)outlen);
        }
        col += char_width;
        pos++;
        if (col >= e->scroll_col + (size_t)cols) {
            /* keep going logically? no, we can stop rendering */
            /* but we must not break line parsing; just stop appending */
        }
    }
}

static void editor_draw(Editor *e) {
    char *ab = NULL;
    size_t ablen = 0, abcap = 0;
    int i;
    int text_rows = term_rows - 4;
    size_t total;

    if (text_rows < 1) text_rows = 1;
    editor_scroll(e);
    total = editor_total_lines(e);

    ab_append_str(&ab, &ablen, &abcap, "\x1b[?25l"); /* hide cursor */
    ab_append_str(&ab, &ablen, &abcap, "\x1b[H");    /* home */

    /* title bar */
    ab_append_str(&ab, &ablen, &abcap, "\x1b[48;5;236m\x1b[97m");
    {
        char left[420];
        char right[160];
        char linebuf[700];
        int pad;
        int llen;
        snprintf(left, sizeof(left), "  zepto  %.200s%s",
                 e->filename[0] ? e->filename : "untitled",
                 e->modified ? "  ●" : "");
        snprintf(right, sizeof(right), "%s  Ln %lu/%lu  Col %lu  ",
                 e->encoding[0] ? e->encoding : "raw",
                 (unsigned long)(e->row + 1), (unsigned long)total, (unsigned long)(e->col + 1));
        pad = term_cols - (int)strlen(left) - (int)strlen(right);
        if (pad < 0) pad = 0;
        snprintf(linebuf, sizeof(linebuf), "%s%*s%s", left, pad, "", right);
        llen = (int)strlen(linebuf);
        if (llen > term_cols) { linebuf[term_cols] = '\0'; llen = term_cols; }
        ab_append_str(&ab, &ablen, &abcap, linebuf);
        for (i = llen; i < term_cols; i++) ab_append_str(&ab, &ablen, &abcap, " ");
    }
    ab_append_str(&ab, &ablen, &abcap, "\x1b[0m\r\n");

    /* button/menu bar */
    {
        const char *buttons = " F1 Save  F2 Save As  F3 Open  F4 Find  F5 Replace  F6 Grep  F7 Exit  F8 Help ";
        int blen = (int)strlen(buttons);
        ab_append_str(&ab, &ablen, &abcap, "\x1b[48;5;24m\x1b[97m");
        if (blen <= term_cols) {
            ab_append_str(&ab, &ablen, &abcap, buttons);
            for (i = blen; i < term_cols; i++) ab_append_str(&ab, &ablen, &abcap, " ");
        } else {
            char tmp[1024];
            strncpy(tmp, buttons, sizeof(tmp)-1);
            tmp[sizeof(tmp)-1] = '\0';
            tmp[term_cols] = '\0';
            ab_append_str(&ab, &ablen, &abcap, tmp);
            for (i = (int)strlen(tmp); i < term_cols; i++) ab_append_str(&ab, &ablen, &abcap, " ");
        }
        ab_append_str(&ab, &ablen, &abcap, "\x1b[0m\r\n");
    }

    /* text rows */
    for (i = 0; i < text_rows; i++) {
        size_t file_row = e->scroll_row + (size_t)i;
        ab_append_str(&ab, &ablen, &abcap, "\x1b[2K");
        if (file_row < total) {
            if (CFG.show_line_numbers) {
                char ln[32];
                snprintf(ln, sizeof(ln), "\x1b[90m%4lu \x1b[0m", (unsigned long)(file_row + 1));
                ab_append_str(&ab, &ablen, &abcap, ln);
                /* render_row uses full width; for simplicity keep rendering same (slight overflow ok) */
            }
            render_row(&ab, &ablen, &abcap, e, file_row);
        } else {
            /* clean empty line */
            ab_append_str(&ab, &ablen, &abcap, " ");
        }
        ab_append_str(&ab, &ablen, &abcap, "\r\n");
    }

    /* status line */
    ab_append_str(&ab, &ablen, &abcap, "\x1b[48;5;236m\x1b[37m");
    {
        char status[512];
        int slen;
        snprintf(status, sizeof(status), "  %s  |  %.200s  |  %lu bytes  |  F8 Help ",
                 e->modified ? "modified" : "saved",
                 e->filename[0] ? e->filename : "untitled",
                 (unsigned long)e->buf.len);
        slen = (int)strlen(status);
        if (slen > term_cols) { status[term_cols] = '\0'; slen = term_cols; }
        ab_append_str(&ab, &ablen, &abcap, status);
        for (i = slen; i < term_cols; i++) ab_append_str(&ab, &ablen, &abcap, " ");
    }
    ab_append_str(&ab, &ablen, &abcap, "\x1b[0m\r\n");

    /* message / prompt line */
    ab_append_str(&ab, &ablen, &abcap, "\x1b[2K\x1b[97m");
    {
        char msg[300];
        strncpy(msg, e->message, sizeof(msg)-1);
        msg[sizeof(msg)-1] = '\0';
        if ((int)strlen(msg) > term_cols) msg[term_cols] = '\0';
        ab_append_str(&ab, &ablen, &abcap, " ");
        ab_append_str(&ab, &ablen, &abcap, msg);
    }
    ab_append_str(&ab, &ablen, &abcap, "\x1b[0m");

    /* position cursor */
    {
        int gutter = CFG.show_line_numbers ? 5 : 0;
        int cursor_screen_row = 3 + (int)(e->row - e->scroll_row);
        int cursor_screen_col = 1 + gutter + (int)(e->col - e->scroll_col);
        if (cursor_screen_row < 3) cursor_screen_row = 3;
        if (cursor_screen_row > 3 + text_rows - 1) cursor_screen_row = 3 + text_rows - 1;
        if (cursor_screen_col < 1) cursor_screen_col = 1;
        if (cursor_screen_col > term_cols) cursor_screen_col = term_cols;
        ab_append_fmt(&ab, &ablen, &abcap, "\x1b[%d;%dH", cursor_screen_row, cursor_screen_col);
    }
    ab_append_str(&ab, &ablen, &abcap, "\x1b[?25h"); /* show cursor */

    /* write out */
#if ZEPTO_POSIX
    if (write(STDOUT_FILENO, ab, ablen) < 0) { /* ignore */ }
#else
    fwrite(ab, 1, ablen, stdout);
    fflush(stdout);
#endif
    free(ab);
}
/* ---------- prompt / input ---------- */
static int editor_prompt(Editor *e, const char *prompt, char *out, size_t outsz, const char *initial) {
    size_t len = 0;
    out[0] = '\0';
    if (initial && initial[0]) {
        strncpy(out, initial, outsz - 1);
        out[outsz - 1] = '\0';
        len = strlen(out);
    }
    for (;;) {
        char msg[1200];
        snprintf(msg, sizeof(msg), "%s%s", prompt, out);
        set_message(e, "%s", msg);
        editor_draw(e);

        {
            KeyEvent ev = read_key();
            if (ev.kind == KEY_RESIZE) continue;
            if (ev.kind == KEY_ESC) {
                set_message(e, "Cancelled");
                return 0;
            }
            if (ev.kind == KEY_ENTER) {
                return 1;
            }
            if (ev.kind == KEY_BACKSPACE) {
                if (len > 0) { out[--len] = '\0'; }
                continue;
            }
            if (ev.kind == KEY_CHAR) {
                if (len + 1 < outsz && ev.ch >= 32 && ev.ch < 127) {
                    out[len++] = (char)ev.ch;
                    out[len] = '\0';
                } else if (len + 1 < outsz && ev.ch >= 128) {
                    /* allow raw high bytes too */
                    out[len++] = (char)ev.ch;
                    out[len] = '\0';
                }
                continue;
            }
            /* ignore other keys */
        }
    }
}


/* ---------- search / replace / grep ---------- */
static int editor_find_next(Editor *e, const char *needle, size_t start) {
    size_t nlen;
    size_t i;
    if (!needle || !needle[0]) return 0;
    nlen = strlen(needle);
    if (nlen == 0 || e->buf.len < nlen) return 0;
    for (i = start; i + nlen <= e->buf.len; i++) {
        if (memcmp(e->buf.data + i, needle, nlen) == 0) {
            e->cursor = i;
            e->has_last_match = 1;
            e->last_match = i;
            editor_update_rowcol(e);
            e->preferred_col = e->col;
            /* center-ish */
            if (e->row > (size_t)(term_rows / 4)) e->scroll_row = e->row - (size_t)(term_rows / 4);
            else e->scroll_row = 0;
            return 1;
        }
    }
    /* wrap */
    for (i = 0; i + nlen <= e->buf.len && i < start; i++) {
        if (memcmp(e->buf.data + i, needle, nlen) == 0) {
            e->cursor = i;
            e->has_last_match = 1;
            e->last_match = i;
            editor_update_rowcol(e);
            e->preferred_col = e->col;
            if (e->row > (size_t)(term_rows / 4)) e->scroll_row = e->row - (size_t)(term_rows / 4);
            else e->scroll_row = 0;
            set_message(e, "Search wrapped");
            return 1;
        }
    }
    return 0;
}

static void cmd_find(Editor *e) {
    char needle[256];
    needle[0] = '\0';
    if (e->last_search[0]) { strncpy(needle, e->last_search, sizeof(needle)-1); needle[sizeof(needle)-1]='\0'; }
    if (!editor_prompt(e, "Find: ", needle, sizeof(needle), e->last_search)) return;
    if (!needle[0]) { set_message(e, "Empty search"); return; }
    strncpy(e->last_search, needle, sizeof(e->last_search)-1);
    e->last_search[sizeof(e->last_search)-1] = '\0';
    {
        size_t start = e->cursor;
        if (e->has_last_match && e->last_match == e->cursor) start = e->cursor + 1;
        if (!editor_find_next(e, needle, start)) set_message(e, "Not found: '%s'", needle);
        else set_message(e, "Found: '%s'", needle);
    }
}

static void cmd_replace(Editor *e) {
    char needle[256];
    char repl[256];
    size_t nlen;
    size_t rlen;
    int replaced = 0;
    needle[0] = '\0'; repl[0] = '\0';
    if (!editor_prompt(e, "Find: ", needle, sizeof(needle), e->last_search)) return;
    if (!needle[0]) { set_message(e, "Empty search"); return; }
    if (!editor_prompt(e, "Replace with: ", repl, sizeof(repl), "")) return;
    strncpy(e->last_search, needle, sizeof(e->last_search)-1);
    e->last_search[sizeof(e->last_search)-1] = '\0';
    nlen = strlen(needle);
    rlen = strlen(repl);

    /* start from current cursor */
    {
        size_t start = e->cursor;
        int mode_all = 0;
        while (1) {
            if (!editor_find_next(e, needle, start)) {
                if (replaced == 0) set_message(e, "Not found: '%s'", needle);
                else set_message(e, "Replaced %d occurrence(s)", replaced);
                return;
            }
            /* found at e->cursor */
            if (!mode_all) {
                char ans[8];
                char msg[400];
                snprintf(msg, sizeof(msg), "Replace this? (y/n/a/q): ");
                ans[0] = '\0';
                if (!editor_prompt(e, msg, ans, sizeof(ans), "")) {
                    set_message(e, "Replace cancelled (%d replaced)", replaced);
                    return;
                }
                if (ans[0] == 'q' || ans[0] == 'Q') {
                    set_message(e, "Replace stopped (%d replaced)", replaced);
                    return;
                }
                if (ans[0] == 'a' || ans[0] == 'A') mode_all = 1;
                if (ans[0] == 'n' || ans[0] == 'N') {
                    start = e->cursor + nlen;
                    continue;
                }
                if (ans[0] != 'y' && ans[0] != 'Y' && !mode_all) {
                    start = e->cursor + nlen;
                    continue;
                }
            }
            /* do replace at e->cursor */
            buf_delete(&e->buf, e->cursor, nlen);
            buf_insert(&e->buf, e->cursor, repl, rlen);
            e->buf.len = e->buf.len; /* already updated */
            e->modified = 1;
            e->cursor += rlen;
            editor_update_rowcol(e);
            e->preferred_col = e->col;
            replaced++;
            start = e->cursor;
            if (!mode_all) {
                editor_draw(e);
            }
        }
    }
}
typedef struct {
    size_t line;
    size_t offset;
    char preview[160];
} GrepMatch;

static void make_preview(const char *data, size_t len, size_t offset, char *out, size_t outsz) {
    size_t line_start = offset;
    size_t line_end = offset;
    size_t i = 0;
    while (line_start > 0 && data[line_start - 1] != '\n') line_start--;
    line_end = line_start;
    while (line_end < len && data[line_end] != '\n' && data[line_end] != '\r') line_end++;
    /* copy up to outsz-1, making control chars visible-ish */
    while (line_start < line_end && i + 1 < outsz) {
        unsigned char c = (unsigned char)data[line_start++];
        if (c == '\t') {
            if (i + 2 < outsz) { out[i++] = ' '; out[i++] = ' '; }
        } else if (c >= 32 && c < 127) {
            out[i++] = (char)c;
        } else if (c >= 128) {
            out[i++] = (char)c; /* raw byte; may be UTF-8 */
        } else {
            if (i + 2 < outsz) { out[i++] = '^'; out[i++] = (char)('@' + c); }
        }
    }
    out[i] = '\0';
}

static void cmd_grep(Editor *e) {
    char needle[256];
    GrepMatch matches[MAX_MATCHES];
    int count = 0;
    size_t nlen;
    size_t i;
    int sel = 0;
    int top = 0;
    needle[0] = '\0';
    if (!editor_prompt(e, "Grep: ", needle, sizeof(needle), e->last_search)) return;
    if (!needle[0]) { set_message(e, "Empty pattern"); return; }
    strncpy(e->last_search, needle, sizeof(e->last_search)-1);
    e->last_search[sizeof(e->last_search)-1] = '\0';
    nlen = strlen(needle);

    /* collect matches */
    for (i = 0; i + nlen <= e->buf.len && count < MAX_MATCHES; i++) {
        if (memcmp(e->buf.data + i, needle, nlen) == 0) {
            /* compute line number */
            size_t ln = 1;
            size_t k;
            for (k = 0; k < i; k++) if (e->buf.data[k] == '\n') ln++;
            matches[count].line = ln;
            matches[count].offset = i;
            make_preview(e->buf.data, e->buf.len, i, matches[count].preview, sizeof(matches[count].preview));
            count++;
            /* skip to next line start to avoid too many same-line duplicates? keep all */
        }
    }

    if (count == 0) {
        set_message(e, "No matches for '%s'", needle);
        return;
    }

    /* interactive list */
    for (;;) {
        char *ab = NULL;
        size_t ablen = 0, abcap = 0;
        int rows = term_rows - 2;
        int j;
        if (rows < 1) rows = 1;
        if (sel < 0) sel = 0;
        if (sel >= count) sel = count - 1;
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;

        ab_append_str(&ab, &ablen, &abcap, "\x1b[?25l\x1b[H");
        ab_append_str(&ab, &ablen, &abcap, "\x1b[7m");
        {
            char hdr[256];
            int hlen;
            snprintf(hdr, sizeof(hdr), " Grep results for '%.80s' (%d match%s) - Enter: jump, Esc: close ",
                     needle, count, count == 1 ? "" : "es");
            hlen = (int)strlen(hdr);
            if (hlen > term_cols) hdr[term_cols] = '\0';
            ab_append_str(&ab, &ablen, &abcap, hdr);
            for (j = (int)strlen(hdr); j < term_cols; j++) ab_append_str(&ab, &ablen, &abcap, " ");
        }
        ab_append_str(&ab, &ablen, &abcap, "\x1b[0m\r\n");

        for (j = 0; j < rows; j++) {
            int idx = top + j;
            ab_append_str(&ab, &ablen, &abcap, "\x1b[2K");
            if (idx < count) {
                char linebuf[512];
                int llen;
                snprintf(linebuf, sizeof(linebuf), " %c Ln %lu: %s",
                         (idx == sel) ? '>' : ' ',
                         (unsigned long)matches[idx].line,
                         matches[idx].preview);
                llen = (int)strlen(linebuf);
                if (llen > term_cols) linebuf[term_cols] = '\0';
                if (idx == sel) ab_append_str(&ab, &ablen, &abcap, "\x1b[1;36m");
                ab_append_str(&ab, &ablen, &abcap, linebuf);
                if (idx == sel) ab_append_str(&ab, &ablen, &abcap, "\x1b[0m");
            }
            ab_append_str(&ab, &ablen, &abcap, "\r\n");
        }

        /* footer */
        ab_append_str(&ab, &ablen, &abcap, "\x1b[7m");
        {
            char foot[128];
            int flen;
            snprintf(foot, sizeof(foot), " %d/%d ", sel + 1, count);
            flen = (int)strlen(foot);
            if (flen > term_cols) foot[term_cols] = '\0';
            ab_append_str(&ab, &ablen, &abcap, foot);
            for (j = (int)strlen(foot); j < term_cols; j++) ab_append_str(&ab, &ablen, &abcap, " ");
        }
        ab_append_str(&ab, &ablen, &abcap, "\x1b[0m\x1b[?25h");

#if ZEPTO_POSIX
        if (write(STDOUT_FILENO, ab, ablen) < 0) { /* ignore */ }
#else
        fwrite(ab, 1, ablen, stdout);
        fflush(stdout);
#endif
        free(ab);

        {
            KeyEvent ev = read_key();
            if (ev.kind == KEY_RESIZE) continue;
            if (ev.kind == KEY_ESC || ev.kind == KEY_F6) {
                set_message(e, "Grep closed (%d matches)", count);
                return;
            }
            if (ev.kind == KEY_ENTER) {
                e->cursor = matches[sel].offset;
                editor_update_rowcol(e);
                e->preferred_col = e->col;
                if (e->row > (size_t)(term_rows / 4)) e->scroll_row = e->row - (size_t)(term_rows / 4);
                else e->scroll_row = 0;
                e->has_last_match = 1;
                e->last_match = e->cursor;
                set_message(e, "Jumped to match %d/%d (line %lu)", sel + 1, count, (unsigned long)matches[sel].line);
                return;
            }
            if (ev.kind == KEY_UP) { if (sel > 0) sel--; continue; }
            if (ev.kind == KEY_DOWN) { if (sel + 1 < count) sel++; continue; }
            if (ev.kind == KEY_PGUP) { sel -= rows; if (sel < 0) sel = 0; continue; }
            if (ev.kind == KEY_PGDN) { sel += rows; if (sel >= count) sel = count - 1; continue; }
            if (ev.kind == KEY_HOME) { sel = 0; continue; }
            if (ev.kind == KEY_END) { sel = count - 1; continue; }
        }
    }
}

static void cmd_help(Editor *e) {
    const char *lines[128];
    char dyn[64][160];
    int n = 0;
    int top = 0;
    (void)e;

    #define H(s) do { if (n < 128) lines[n++] = (s); } while(0)
    #define HF(idx, fmt, ...) do { if (n < 128) { snprintf(dyn[idx], sizeof(dyn[idx]), fmt, __VA_ARGS__); lines[n++] = dyn[idx]; } } while(0)

    H("ZEPTO(1) - tiny portable monolithic TUI text editor");
    H("");
    H("NAME");
    H("  zepto - edit text files in a terminal (raw-byte, encoding-safe)");
    H("");
    H("SYNOPSIS");
    H("  zepto [file]");
    H("  zepto --help | --version");
    H("");
    H("DESCRIPTION");
    H("  Zepto is a small, monolithic, portable C TUI text editor.");
    H("  Files are read/written as raw bytes by default, preserving any encoding.");
    H("  Optional encoding conversion is available via save/load flags or config.");
    H("");
    H("COMMANDS (dynamic from config)");
    /* dynamic command lines */
    { int di = 0;
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Save        (overwrite file; if unnamed: untitled_<timestamp>.txt)", CFG.key_save); lines[n++] = dyn[di++]; 
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Save As     (file picker/prompt; supports -e <encoding>)", CFG.key_saveas); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Open/Load   (file picker/prompt; supports -e <encoding>)", CFG.key_load); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Find        (find next, wraps)", CFG.key_find); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Replace     (interactive y/n/a/q)", CFG.key_replace); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Grep        (in-buffer match list, Enter jumps)", CFG.key_grep); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Exit        (prompts if modified)", CFG.key_exit); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Help        (this screen)", CFG.key_help); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Save (shortcut)", "Ctrl+S"); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Find (shortcut)", "Ctrl+F"); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Grep (shortcut)", "Ctrl+G"); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-10s Quit (shortcut)", "Ctrl+Q"); lines[n++] = dyn[di++];
    }
    H("");
    H("MOVEMENT (dynamic from config)");
    { int di = 20;
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Move up", CFG.key_up); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Move down", CFG.key_down); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Move left", CFG.key_left); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Move right", CFG.key_right); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Line start", CFG.key_home); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Line end", CFG.key_end); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Page up", CFG.key_pgup); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Page down", CFG.key_pgdn); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Word left (advanced)", CFG.key_word_left); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Word right (advanced)", CFG.key_word_right); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s Top of file (advanced)", CFG.key_top); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "  %-12s End of file (advanced)", CFG.key_bottom); lines[n++] = dyn[di++];
    }
    H("");
    H("SAVE / LOAD BEHAVIOR");
    H("  Save: overwrites current path. If no path, saves to default_save_dir as");
    H("        untitled_YYYYMMDD_HHMMSS.txt");
    H("  Save As: opens system file picker (save mode) when available.");
    H("           Fallback prompt accepts encoding flag: name.txt -e utf-8");
    H("  Load: opens system file picker (open mode) when available.");
    H("        Fallback prompt accepts: path -e <encoding>");
    H("  Exit/Load with unsaved changes prompts: save? (y/n/c)");
    H("");
    H("ENCODINGS");
    H("  raw (default, byte-exact), utf-8, ascii, latin1, utf-16le, utf-16be");
    H("  Raw mode preserves any file/encoding unchanged.");
    H("");
    H("CONFIG");
    H("  Loaded in order (later overrides earlier):");
    H("    /etc/zepto/zepto.conf");
    H("    ~/.config/zepto/zepto.conf");
    H("    ~/.zeptorc");
    H("    ./zepto.conf");
    { int di = 40;
      snprintf(dyn[di], sizeof(dyn[di]), "  Active defaults: save_dir=%.80s", CFG.default_save_dir); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "                  open_dir=%.80s", CFG.default_open_dir); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "                  documents_dir=%.80s", CFG.documents_dir); lines[n++] = dyn[di++];
      snprintf(dyn[di], sizeof(dyn[di]), "                  encoding=%s  tab_stop=%d  mouse=%s  file_picker=%s",
               CFG.default_encoding, CFG.tab_stop, CFG.mouse_enabled?"on":"off", CFG.file_picker); lines[n++] = dyn[di++];
    }
    H("");
    H("FILES");
    H("  /etc/zepto/zepto.conf        System config");
    H("  ~/.config/zepto/zepto.conf   User config");
    H("  ./zepto.conf                 Project/local config");
    H("");
    H("Press F8/Esc/q to close help. Up/Down/PgUp/PgDn to scroll.");

    while (1) {
        char *ab = NULL; size_t ablen = 0, abcap = 0;
        int rows = term_rows - 2;
        int j;
        if (rows < 1) rows = 1;
        if (top < 0) top = 0;
        if (top > n - 1) top = n - 1;
        ab_append_str(&ab, &ablen, &abcap, "\x1b[?25l\x1b[H");
        ab_append_str(&ab, &ablen, &abcap, "\x1b[48;5;236m\x1b[97m");
        {
            char hdr[256]; int hlen;
            snprintf(hdr, sizeof(hdr), "  zepto help  |  dynamic keybindings from config  |  %d-%d/%d ", top+1, (top+rows>n?n:top+rows), n);
            hlen = (int)strlen(hdr);
            if (hlen > term_cols) { hdr[term_cols]='\0'; hlen = term_cols; }
            ab_append_str(&ab, &ablen, &abcap, hdr);
            for (j = hlen; j < term_cols; j++) ab_append_str(&ab, &ablen, &abcap, " ");
        }
        ab_append_str(&ab, &ablen, &abcap, "\x1b[0m\r\n");
        for (j = 0; j < rows; j++) {
            int idx = top + j;
            ab_append_str(&ab, &ablen, &abcap, "\x1b[2K");
            if (idx < n) {
                char lbuf[512];
                strncpy(lbuf, lines[idx], sizeof(lbuf)-1); lbuf[sizeof(lbuf)-1] = '\0';
                if ((int)strlen(lbuf) > term_cols) lbuf[term_cols] = '\0';
                /* simple styling */
                if (strncmp(lbuf, "ZEPTO(", 6)==0 || strncmp(lbuf, "NAME",4)==0 || strncmp(lbuf,"SYNOPSIS",8)==0 || strncmp(lbuf,"DESCRIPTION",11)==0 || strncmp(lbuf,"COMMANDS",8)==0 || strncmp(lbuf,"MOVEMENT",8)==0 || strncmp(lbuf,"SAVE / LOAD",11)==0 || strncmp(lbuf,"ENCODINGS",9)==0 || strncmp(lbuf,"CONFIG",6)==0 || strncmp(lbuf,"FILES",5)==0)
                    ab_append_str(&ab, &ablen, &abcap, "\x1b[1;96m");
                ab_append_str(&ab, &ablen, &abcap, lbuf);
                ab_append_str(&ab, &ablen, &abcap, "\x1b[0m");
            }
            ab_append_str(&ab, &ablen, &abcap, "\r\n");
        }
        ab_append_str(&ab, &ablen, &abcap, "\x1b[48;5;236m\x1b[37m");
        {
            const char *foot = "  Up/Down scroll  PgUp/PgDn page  Home/End  F8/Esc/q close ";
            int fl = (int)strlen(foot);
            if (fl > term_cols) { char tmp[256]; strncpy(tmp,foot,sizeof(tmp)-1); tmp[term_cols]='\0'; ab_append_str(&ab,&ablen,&abcap,tmp); fl=term_cols; }
            else ab_append_str(&ab, &ablen, &abcap, foot);
            for (j = fl; j < term_cols; j++) ab_append_str(&ab, &ablen, &abcap, " ");
        }
        ab_append_str(&ab, &ablen, &abcap, "\x1b[0m");
#if ZEPTO_POSIX
        if (write(STDOUT_FILENO, ab, ablen) < 0) { /* ignore */ }
#else
        fwrite(ab, 1, ablen, stdout);
        fflush(stdout);
#endif
        free(ab);
        {
            KeyEvent ev = read_key();
            if (ev.kind == KEY_RESIZE) continue;
            if (ev.kind == KEY_F8 || ev.kind == KEY_ESC) { set_message((Editor*)e, "Help closed"); return; }
            if (ev.kind == KEY_CHAR && (ev.ch == 'q' || ev.ch == 'Q')) { set_message((Editor*)e, "Help closed"); return; }
            if (ev.kind == KEY_UP) { if (top > 0) top--; continue; }
            if (ev.kind == KEY_DOWN) { if (top < n-1) top++; continue; }
            if (ev.kind == KEY_PGUP) { top -= rows; if (top < 0) top = 0; continue; }
            if (ev.kind == KEY_PGDN) { top += rows; if (top > n-1) top = n-1; continue; }
            if (ev.kind == KEY_HOME) { top = 0; continue; }
            if (ev.kind == KEY_END) { top = n > rows ? n-rows : 0; continue; }
        }
    }
#undef H
#undef HF
}
/* ---------- commands ---------- */
static void default_save_path(Editor *e, char *out, size_t outsz) {
    char ts[64];
    get_timestamp(ts, sizeof(ts));
    if (e->filename[0]) {
        snprintf(out, outsz, "%s", e->filename);
        return;
    }
    /* current dir as untitled_timestamp */
    {
        const char *dir = CFG.default_save_dir[0] ? CFG.default_save_dir : ".";
        char name[128];
        snprintf(name, sizeof(name), "untitled_%s.txt", ts);
        join_path(out, outsz, dir, name);
    }
}

static void cmd_save(Editor *e) {
    if (e->filename[0]) {
        editor_save(e, e->filename);
    } else {
        char path[1024];
        default_save_path(e, path, sizeof(path));
        editor_save(e, path);
    }
}

static void cmd_saveas(Editor *e) {
    char name[1024];
    char chosen[1024];
    char enc[64];
    name[0] = '\0'; chosen[0] = '\0'; enc[0] = '\0';
    /* prefer file picker */
    {
        char start[1024];
        if (e->filename[0]) snprintf(start, sizeof(start), "%s", e->filename);
        else if (CFG.default_save_dir[0]) join_path(start, sizeof(start), CFG.default_save_dir, "untitled.txt");
        else if (CFG.documents_dir[0]) join_path(start, sizeof(start), CFG.documents_dir, "untitled.txt");
        else snprintf(start, sizeof(start), "untitled.txt");
        if (file_picker_dialog("save", start, chosen, sizeof(chosen))) {
            /* allow encoding via side prompt? keep simple: use current/default encoding; user can type flags in manual prompt */
            strncpy(name, chosen, sizeof(name)-1); name[sizeof(name)-1] = '\0';
        }
    }
    if (!name[0]) {
        /* fallback prompt */
        const char *def = e->filename[0] ? e->filename : (CFG.default_save_dir[0] ? CFG.default_save_dir : (CFG.documents_dir[0] ? CFG.documents_dir : "."));
        char promptbuf[1200];
        if (e->filename[0]) snprintf(promptbuf, sizeof(promptbuf), "%s", e->filename);
        else snprintf(promptbuf, sizeof(promptbuf), "%s/", def);
        if (!editor_prompt(e, "Save as (path [-e enc]): ", name, sizeof(name), promptbuf)) return;
    }
    if (!name[0]) { set_message(e, "Save cancelled"); return; }

    /* parse encoding flags */
    {
        char pathonly[1024];
        pathonly[0] = '\0';
        if (parse_saveas_input(name, pathonly, sizeof(pathonly), enc, sizeof(enc))) {
            snprintf(name, sizeof(name), "%s", pathonly);
        }
    }
    if (!name[0]) { set_message(e, "Save cancelled"); return; }
    if (enc[0]) snprintf(e->encoding, sizeof(e->encoding), "%s", encoding_normalize(enc));

    /* if user gave a directory-like name, generate untitled */
    {
        size_t ln = strlen(name);
        if (ln > 0 && (name[ln-1] == '/' || name[ln-1] == '\\')) {
            char ts[64]; char fn[128]; char full[1200];
            get_timestamp(ts, sizeof(ts));
            snprintf(fn, sizeof(fn), "untitled_%s.txt", ts);
            snprintf(full, sizeof(full), "%s%s", name, fn);
            strncpy(name, full, sizeof(name)-1); name[sizeof(name)-1]='\0';
        }
    }
    editor_save(e, name);
}

static void cmd_load(Editor *e) {
    char name[1024];
    char chosen[1024];
    name[0] = '\0'; chosen[0] = '\0';
    if (e->modified) {
        char ans[8];
        ans[0] = '\0';
        if (!editor_prompt(e, "Unsaved changes. Save before load? (y/n/c): ", ans, sizeof(ans), "")) return;
        if (ans[0] == 'y' || ans[0] == 'Y') {
            cmd_save(e);
            if (e->modified) { set_message(e, "Load cancelled (save failed)"); return; }
        } else if (ans[0] == 'c' || ans[0] == 'C') {
            set_message(e, "Load cancelled");
            return;
        }
        /* 'n' continues to load */
    }
    /* prefer file picker */
    {
        char start[1024];
        if (e->filename[0]) snprintf(start, sizeof(start), "%s", e->filename);
        else if (CFG.default_open_dir[0]) join_path(start, sizeof(start), CFG.default_open_dir, "");
        else if (CFG.documents_dir[0]) join_path(start, sizeof(start), CFG.documents_dir, "");
        else snprintf(start, sizeof(start), ".");
        if (file_picker_dialog("open", start, chosen, sizeof(chosen))) {
            strncpy(name, chosen, sizeof(name)-1); name[sizeof(name)-1] = '\0';
        }
    }
    if (!name[0]) {
        const char *def = e->filename[0] ? e->filename : (CFG.default_open_dir[0] ? CFG.default_open_dir : "");
        if (!editor_prompt(e, "Load file: ", name, sizeof(name), def)) return;
    }
    if (!name[0]) { set_message(e, "Load cancelled"); return; }
    /* allow -e encoding flag on load prompt too */
    {
        char pathonly[1024]; char enc[64]; pathonly[0]='\0'; enc[0]='\0';
        if (parse_saveas_input(name, pathonly, sizeof(pathonly), enc, sizeof(enc))) {
            snprintf(name, sizeof(name), "%s", pathonly);
            if (enc[0]) snprintf(e->encoding, sizeof(e->encoding), "%s", encoding_normalize(enc));
        }
    }
    if (!name[0]) { set_message(e, "Load cancelled"); return; }
    editor_load(e, name);
}

static void cmd_exit(Editor *e) {
    if (e->modified) {
        char ans[8];
        ans[0] = '\0';
        if (!editor_prompt(e, "Unsaved changes. Save on exit? (y/n/c): ", ans, sizeof(ans), "")) return;
        if (ans[0] == 'y' || ans[0] == 'Y') {
            cmd_save(e);
            if (e->modified) { set_message(e, "Exit cancelled (save failed)"); return; }
            e->running = 0;
            return;
        } else if (ans[0] == 'n' || ans[0] == 'N') {
            e->running = 0;
            return;
        } else {
            set_message(e, "Exit cancelled");
            return;
        }
    }
    e->running = 0;
}

static void editor_handle_command(Editor *e, int cmd) {
    switch (cmd) {
        case KEY_F1: cmd_save(e); break;
        case KEY_F2: cmd_saveas(e); break;
        case KEY_F3: cmd_load(e); break;
        case KEY_F4: cmd_find(e); break;
        case KEY_F5: cmd_replace(e); break;
        case KEY_F6: cmd_grep(e); break;
        case KEY_F7: cmd_exit(e); break;
        case KEY_F8: cmd_help(e); break;
        default: break;
    }
}

static int is_word_char(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c >= 128;
}

static void editor_word_left(Editor *e) {
    if (e->cursor == 0) return;
    while (e->cursor > 0 && !is_word_char((unsigned char)e->buf.data[e->cursor - 1])) e->cursor--;
    while (e->cursor > 0 && is_word_char((unsigned char)e->buf.data[e->cursor - 1])) e->cursor--;
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_word_right(Editor *e) {
    while (e->cursor < e->buf.len && !is_word_char((unsigned char)e->buf.data[e->cursor])) e->cursor++;
    while (e->cursor < e->buf.len && is_word_char((unsigned char)e->buf.data[e->cursor])) e->cursor++;
    editor_update_rowcol(e);
    e->preferred_col = e->col;
}

static void editor_top(Editor *e) { e->cursor = 0; editor_update_rowcol(e); e->preferred_col = e->col; }
static void editor_bottom(Editor *e) { e->cursor = e->buf.len; editor_update_rowcol(e); e->preferred_col = e->col; }

static int keyname_matches(const char *name, KeyEvent ev) {
    if (!name || !name[0]) return 0;
    if (strcmp(name, "Up") == 0) return ev.kind == KEY_UP;
    if (strcmp(name, "Down") == 0) return ev.kind == KEY_DOWN;
    if (strcmp(name, "Left") == 0) return ev.kind == KEY_LEFT;
    if (strcmp(name, "Right") == 0) return ev.kind == KEY_RIGHT;
    if (strcmp(name, "Home") == 0) return ev.kind == KEY_HOME;
    if (strcmp(name, "End") == 0) return ev.kind == KEY_END;
    if (strcmp(name, "PageUp") == 0) return ev.kind == KEY_PGUP;
    if (strcmp(name, "PageDown") == 0) return ev.kind == KEY_PGDN;
    if (strcmp(name, "F1") == 0) return ev.kind == KEY_F1;
    if (strcmp(name, "F2") == 0) return ev.kind == KEY_F2;
    if (strcmp(name, "F3") == 0) return ev.kind == KEY_F3;
    if (strcmp(name, "F4") == 0) return ev.kind == KEY_F4;
    if (strcmp(name, "F5") == 0) return ev.kind == KEY_F5;
    if (strcmp(name, "F6") == 0) return ev.kind == KEY_F6;
    if (strcmp(name, "F7") == 0) return ev.kind == KEY_F7;
    if (strcmp(name, "F8") == 0) return ev.kind == KEY_F8;
    if (strcmp(name, "Ctrl+S") == 0) return ev.kind == KEY_CTRL_S;
    if (strcmp(name, "Ctrl+Q") == 0) return ev.kind == KEY_CTRL_Q;
    if (strcmp(name, "Ctrl+F") == 0) return ev.kind == KEY_CTRL_F;
    if (strcmp(name, "Ctrl+G") == 0) return ev.kind == KEY_CTRL_G;
    if (strcmp(name, "Ctrl+Left") == 0) return ev.kind == KEY_CTRL_LEFT;
    if (strcmp(name, "Ctrl+Right") == 0) return ev.kind == KEY_CTRL_RIGHT;
    if (strcmp(name, "Ctrl+Home") == 0) return ev.kind == KEY_CTRL_HOME;
    if (strcmp(name, "Ctrl+End") == 0) return ev.kind == KEY_CTRL_END;
    if (strcmp(name, "Esc") == 0) return ev.kind == KEY_ESC;
    if (strcmp(name, "Tab") == 0) return ev.kind == KEY_TAB;
    if (strcmp(name, "Enter") == 0) return ev.kind == KEY_ENTER;
    if (strcmp(name, "Backspace") == 0) return ev.kind == KEY_BACKSPACE;
    if (strcmp(name, "Delete") == 0) return ev.kind == KEY_DEL;
    return 0;
}
/* ---------- main loop ---------- */
static void editor_init(Editor *e) {
    memset(e, 0, sizeof(*e));
    buf_init(&e->buf);
    e->cursor = 0;
    e->row = 0; e->col = 0; e->preferred_col = 0;
    e->scroll_row = 0; e->scroll_col = 0;
    e->modified = 0;
    e->running = 1;
    e->filename[0] = '\0';
    e->encoding[0] = '\0';
    snprintf(e->encoding, sizeof(e->encoding), "%s", CFG.default_encoding[0] ? CFG.default_encoding : "raw");
    e->status[0] = '\0';
    e->message[0] = '\0';
    e->last_search[0] = '\0';
    e->last_match = 0;
    e->has_last_match = 0;
    /* start with an empty buffer */
    buf_reserve(&e->buf, 1);
    e->buf.data[0] = '\0';
}

static void editor_process_key(Editor *e, KeyEvent ev) {
    if (ev.kind == KEY_NONE) return;
    if (ev.kind == KEY_RESIZE) return;

    if (ev.kind == KEY_MOUSE) {
        if (CFG.mouse_enabled && is_button_row(ev.mouse_y)) {
            int cmd = button_at_col(ev.mouse_x);
            if (cmd != KEY_NONE) { editor_handle_command(e, cmd); return; }
        }
        return;
    }

    /* Configurable command bindings */
    if (keyname_matches(CFG.key_save, ev)) { cmd_save(e); return; }
    if (keyname_matches(CFG.key_saveas, ev)) { cmd_saveas(e); return; }
    if (keyname_matches(CFG.key_load, ev)) { cmd_load(e); return; }
    if (keyname_matches(CFG.key_find, ev)) { cmd_find(e); return; }
    if (keyname_matches(CFG.key_replace, ev)) { cmd_replace(e); return; }
    if (keyname_matches(CFG.key_grep, ev)) { cmd_grep(e); return; }
    if (keyname_matches(CFG.key_exit, ev)) { cmd_exit(e); return; }
    if (keyname_matches(CFG.key_help, ev)) { cmd_help(e); return; }

    /* Built-in shortcuts */
    if (ev.kind == KEY_CTRL_S) { cmd_save(e); return; }
    if (ev.kind == KEY_CTRL_Q) { cmd_exit(e); return; }
    if (ev.kind == KEY_CTRL_F) { cmd_find(e); return; }
    if (ev.kind == KEY_CTRL_G) { cmd_grep(e); return; }

    /* Configurable movement */
    if (keyname_matches(CFG.key_up, ev)) { editor_move_up(e); return; }
    if (keyname_matches(CFG.key_down, ev)) { editor_move_down(e); return; }
    if (keyname_matches(CFG.key_left, ev)) { editor_move_left(e); return; }
    if (keyname_matches(CFG.key_right, ev)) { editor_move_right(e); return; }
    if (keyname_matches(CFG.key_home, ev)) { editor_move_home(e); return; }
    if (keyname_matches(CFG.key_end, ev)) { editor_move_end(e); return; }
    if (keyname_matches(CFG.key_pgup, ev)) { editor_page_up(e); return; }
    if (keyname_matches(CFG.key_pgdn, ev)) { editor_page_down(e); return; }
    if (keyname_matches(CFG.key_word_left, ev)) { editor_word_left(e); return; }
    if (keyname_matches(CFG.key_word_right, ev)) { editor_word_right(e); return; }
    if (keyname_matches(CFG.key_top, ev)) { editor_top(e); return; }
    if (keyname_matches(CFG.key_bottom, ev)) { editor_bottom(e); return; }

    switch (ev.kind) {
        case KEY_BACKSPACE: editor_backspace(e); return;
        case KEY_DEL: editor_delete(e); return;
        case KEY_ENTER: editor_newline(e); return;
        case KEY_TAB: {
            char t = '\t';
            editor_insert_bytes(e, &t, 1);
            return;
        }
        case KEY_ESC:
            set_message(e, "F1 Save  F2 Save As  F3 Open  F4 Find  F5 Replace  F6 Grep  F7 Exit  F8 Help");
            return;
        case KEY_CHAR:
            editor_insert_char(e, ev.ch);
            return;
        default:
            return;
    }
}

int main(int argc, char **argv) {
    if (argc >= 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        printf("zepto %s - tiny portable monolithic TUI text editor\n", ZEPTO_VERSION);
        printf("Usage: zepto [file]\n");
        printf("Keys: F1 Save F2 SaveAs F3 Load F4 Find F5 Replace F6 Grep F7 Exit\n");
        printf("Config: /etc/zepto/zepto.conf, ~/.config/zepto/zepto.conf, ~/.zeptorc, ./zepto.conf\n");
        return 0;
    }
    if (argc >= 2 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0)) {
        printf("zepto %s\n", ZEPTO_VERSION);
        return 0;
    }
    config_load(&CFG);
    editor_init(&E);

#if ZEPTO_POSIX
    signal(SIGWINCH, handle_winch);
#endif
    update_window_size();

    if (argc >= 2) {
        if (editor_load(&E, argv[1]) != 0) {
            /* start with empty buffer but keep filename for save */
            strncpy(E.filename, argv[1], sizeof(E.filename) - 1);
            E.filename[sizeof(E.filename)-1] = '\0';
            E.modified = 0;
            if (E.buf.data == NULL) { buf_init(&E.buf); buf_reserve(&E.buf, 1); E.buf.data[0] = '\0'; }
        }
    } else {
        set_message(&E, "zepto %s  |  F1-F8 for commands  |  F8 Help  |  config: zepto.conf", ZEPTO_VERSION);
    }

#if ZEPTO_POSIX
    enable_raw_mode();
#else
    enable_raw_mode();
#endif

    while (E.running) {
        editor_draw(&E);
        {
            KeyEvent ev = read_key();
            editor_process_key(&E, ev);
        }
    }

#if ZEPTO_POSIX
    disable_raw_mode();
    write(STDOUT_FILENO, "\x1b[2J\x1b[H\x1b[?25h", 12);
#else
    disable_raw_mode();
    printf("\x1b[2J\x1b[H");
    fflush(stdout);
#endif

    buf_free(&E.buf);
    printf("Bye.\n");
    return 0;
}
