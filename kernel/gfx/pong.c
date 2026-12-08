#include "efk.h"
#include "fb.h"
#include "wm.h"
#include "keycode.h"
#include "pong.h"
#include "registry.h"

#define FIELD_BG 0x081420
#define PAD_C    0x63D0FF
#define PAD_C2   0xF6D58A
#define BALL_C   0xF2FBFF

static int pw, ph;
static int px, py, pady;
static int bx, by, bdx, bdy;
static int score_p, score_a;
static int step_div = 3;
static int tick_acc;
static int running = 1;

static void reset_ball(int dir) {
    bx = pw / 2;
    by = ph / 2;
    bdx = dir;
    bdy = (score_p + score_a) % 2 ? 1 : -1;
}

static void pong_tick(void *arg) {
    (void)arg;
    if (!running) return;
    if (++tick_acc < step_div) return;
    tick_acc = 0;

    if (py < pady) py++;
    else if (py > pady) py--;

    bx += bdx * 2;
    by += bdy;

    if (by <= 0) { by = 0; bdy = 1; }
    if (by >= ph - 3) { by = ph - 3; bdy = -1; }

    if (bx <= 4 && by + 1 >= py && by <= py + 16) { bdx = 1; bx = 4; }
    if (bx >= pw - 7 && by + 1 >= py && by <= py + 16) { bdx = -1; bx = pw - 7; }

    if (bx < 0) { score_a++; reg_set_int("HKLM\\Software\\Game", "HighScore", score_p > score_a ? score_p : score_a); reset_ball(1); }
    if (bx > pw) { score_p++; reg_set_int("HKLM\\Software\\Game", "HighScore", score_p > score_a ? score_p : score_a); reset_ball(-1); }
}

static int pong_key(int code, void *arg) {
    (void)arg;
    if (code == KEY_UP || code == 'w' || code == 'W') { if (pady > 0) pady -= 4; return 1; }
    if (code == KEY_DOWN || code == 's' || code == 'S') { if (pady < ph - 16) pady += 4; return 1; }
    if (code == ' ') { running = !running; return 1; }
    if (code == 'r' || code == 'R') {
        score_p = 0; score_a = 0; pady = (ph - 16) / 2; reset_ball(1); running = 1;
        return 1;
    }
    return 0;
}

static void num(char *b, int *n, int v) {
    char t[8];
    int k = 0;
    if (v == 0) t[k++] = '0';
    while (v > 0) { t[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0) b[(*n)++] = t[--k];
}

static void pong_draw(int x, int y, int w, int h, void *arg) {
    (void)arg;
    pw = w; ph = h;
    fb_rect(x, y, w, h, FIELD_BG);
    for (int yy = 0; yy < h; yy += 8) fb_rect(x + w / 2, y + yy, 1, 4, 0x1E3A52);

    fb_rect(x, y + pady, 3, 16, PAD_C2);
    fb_rect(x + w - 3, y + py, 3, 16, PAD_C);

    fb_rect(x + bx, y + by, 3, 3, BALL_C);

    char s[32];
    int n = 0;
    s[n++] = 'Y'; s[n++] = 'O'; s[n++] = 'U'; s[n++] = ' ';
    num(s, &n, score_p);
    s[n++] = ' '; s[n++] = ':'; s[n++] = ' ';
    num(s, &n, score_a);
    s[n++] = ' '; s[n++] = 'A'; s[n++] = 'I';
    s[n] = 0;
    fb_text(x + w / 2 - (n * 8) / 2, y + 4, s, 0x8FAFC6, 1);

    if (!running) fb_text(x + w / 2 - 44, y + h / 2 - 8, "PAUSED  SPACE", 0xF6D58A, 1);
}

int pong_create(int x, int y, int w, int h) {
    int id = wm_create_cb3("PONG", x, y, w, h, WM_KIND_BLANK, pong_draw, 0, 0, pong_key, pong_tick, 1);
    pw = w - 6; ph = h - 30;
    px = pw - 6; py = (ph - 16) / 2; pady = (ph - 16) / 2;
    bx = pw / 2; by = ph / 2; bdx = 1; bdy = 1;
    score_p = 0; score_a = 0;
    step_div = 3;
    {
        int sp = reg_get_int("HKLM\\Software\\Game", "Speed", 3);
        if (sp < 1) sp = 1;
        if (sp > 8) sp = 8;
        step_div = sp;
    }
    return id;
}