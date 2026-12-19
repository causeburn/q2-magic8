/* Magic 8 Ball (q2-magic8), for the Shanling Q2 under Q2 Pod.
 *
 * Press Centre to shake the ball: the pyramid in the liquid sinks, turns over and floats back up
 * with one of the classic answers. Shake it 5, 10, 15 and 20 times for ribbons of colour and
 * twinkles in the liquid. Return closes it.
 *
 * One file, no libraries: raw MIPS o32 syscalls, drawing on /dev/fb0 (320 x 375, 32 bpp, two
 * pages; the 375 x 320 landscape view stored turned clockwise), and input as text datagrams on
 * INPUT_SOCK: "k d CODE" / "k u CODE" for keys (Return 170, Centre 218), "t ..." touch, "w N" wheel.
 * The artwork is the .bin files in assets/, cut from assets/reference.png by tools/assets.py and linked in.
 * Built with -DHOST it renders a scripted preview to PPM frames instead. */

#include "assets/assets.h"

#define W 375
#define H 320
#define INPUT_SOCK "/tmp/q2-magic8.input.sock"
#define KEY_RETURN 170
#define KEY_CENTER 218
#define IDLE_QUIT_S 300.0f /* untouched this long, it closes */

/* ---- the artwork, linked in ---- */
#define ASSET(name, file)                                                              \
    __asm__(".section .rodata\n.balign 4\n.globl " #name "\n" #name ":\n.incbin \"" file \
            "\"\n.previous\n");                                                       \
    extern const unsigned name[];
ASSET(bg_px, "assets/bg.bin")
ASSET(ball_px, "assets/ball.bin")
ASSET(title_px, "assets/title.bin")
ASSET(pyr_start_px, "assets/pyr_start.bin")
ASSET(pyr_clean_px, "assets/pyr_clean.bin")

/* ---- maths ---- */
#define PI 3.14159265f
static float absf(float x) { return x < 0 ? -x : x; }
static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float fsin(float x) { /* parabola, refined: under 0.1% off */
    x -= 2 * PI * (float)(int)(x / (2 * PI));
    if (x > PI) x -= 2 * PI;
    else if (x < -PI) x += 2 * PI;
    float y = 4 / PI * x - 4 / (PI * PI) * x * absf(x);
    return 0.225f * (y * absf(y) - y) + y;
}
static float fcos(float x) { return fsin(x + PI / 2); }
static int iround(float x) { return x < 0 ? -(int)(-x + .5f) : (int)(x + .5f); }
static float ease_out(float t) { t = 1 - clampf(t, 0, 1); return 1 - t * t * t; }
static float ease_in(float t) { t = clampf(t, 0, 1); return t * t; }
static unsigned rng = 0x9e3779b9u;
static unsigned rnd(void) { rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5; return rng; }
static float frand(void) { return (float)(rnd() >> 8) * (1.0f / 16777216); }

/* ---- pixels: premultiplied 0xAARRGGBB ---- */
static unsigned canvas[W * H];

/* src over dst, src premultiplied and dimmed by k (0..256) */
static inline unsigned over(unsigned d, unsigned s, unsigned k) {
    unsigned a = (s >> 24) * k >> 8, ia = 255 - a;
    unsigned r = ((s >> 16 & 255) * k >> 8) + (d >> 16 & 255) * ia / 255;
    unsigned g = ((s >> 8 & 255) * k >> 8) + (d >> 8 & 255) * ia / 255;
    unsigned b = ((s & 255) * k >> 8) + (d & 255) * ia / 255;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return 0xff000000u | r << 16 | g << 8 | b;
}
static inline void add_px(int x, int y, unsigned r, unsigned g, unsigned b) {
    if ((unsigned)x >= W || (unsigned)y >= H) return;
    unsigned *p = &canvas[y * W + x], d = *p;
    r += d >> 16 & 255, g += d >> 8 & 255, b += d & 255;
    *p = 0xff000000u | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
}
static void blit(const unsigned *src, int sw, int sh, int x0, int y0) {
    for (int y = 0; y < sh; ++y) {
        int Y = y0 + y;
        if ((unsigned)Y >= H) continue;
        for (int x = 0; x < sw; ++x) {
            int X = x0 + x;
            unsigned s = src[y * sw + x];
            if ((unsigned)X >= W || !s) continue;
            canvas[Y * W + X] = s >> 24 == 255 ? s : over(canvas[Y * W + X], s, 256);
        }
    }
}

/* ---- the pixel font ---- */
typedef struct {
    int h, top, cap;
    const unsigned char *adv, *w, *bits;
    const unsigned short *off;
} font;
static const font big = { FONT_BIG_H, FONT_BIG_TOP, FONT_BIG_CAP, font_big_adv, font_big_w, font_big_bits, font_big_off };
static const font small = { FONT_SMALL_H, FONT_SMALL_TOP, FONT_SMALL_CAP, font_small_adv, font_small_w, font_small_bits, font_small_off };
static int glyph_bit(const font *f, int k, int x, int y) {
    if (x < 0 || y < 0 || x >= f->w[k] || y >= f->h) return 0;
    unsigned i = f->off[k] + (unsigned)(y * f->w[k] + x);
    return f->bits[i >> 3] >> (i & 7) & 1;
}
static int text_w(const font *f, const char *s) {
    int w = 0;
    for (; *s; ++s)
        if (*s >= 32 && *s < 127) w += f->adv[*s - 32];
    return w;
}
/* Text as the reference draws it: white to ice blue, top to bottom, in a dark navy outline.
 * Drawn into dst (dw wide, dh high, premultiplied) with its cap's top at y. */
static void text(unsigned *dst, int dw, int dh, const font *f, int x, int y, const char *s) {
    int y0 = y - f->top;
    for (int pass = 0; pass < 2; ++pass) {
        int px = x;
        for (const char *p = s; *p; ++p) {
            if (*p < 32 || *p > 126) continue;
            int k = *p - 32;
            for (int gy = -1; gy <= f->h; ++gy)
                for (int gx = -1; gx <= f->w[k]; ++gx) {
                    int X = px + gx, Y = y0 + gy;
                    if ((unsigned)X >= (unsigned)dw || (unsigned)Y >= (unsigned)dh) continue;
                    if (pass == 1) {
                        if (!glyph_bit(f, k, gx, gy)) continue;
                        int t = (gy - f->top) * 256 / (f->cap + 3);
                        t = t < 0 ? 0 : t > 256 ? 256 : t;
                        unsigned r = (250 * (256 - t) + 150 * t) >> 8, g = (252 * (256 - t) + 225 * t) >> 8;
                        dst[Y * dw + X] = 0xff000000u | r << 16 | g << 8 | 255;
                    } else if (!glyph_bit(f, k, gx, gy)) {
                        int near = 0;
                        for (int dy = -1; dy <= 1 && !near; ++dy)
                            for (int dx = -1; dx <= 1 && !near; ++dx) near = glyph_bit(f, k, gx + dx, gy + dy);
                        if (near) dst[Y * dw + X] = 0xff0a1232u;
                    }
                }
            px += f->adv[k];
        }
    }
}

/* ---- the answers ---- */
static const char *const answers[] = {
    "It is certain",           "It is decidedly so",  "Without a doubt",       "Yes definitely",
    "You may rely on it",      "As I see it, yes",    "Most likely",           "Outlook good",
    "Yes",                     "Signs point to yes",  "Reply hazy, try again", "Ask again later",
    "Better not tell you now", "Cannot predict now",  "Concentrate and ask again",
    "Don't count on it",       "My reply is no",      "My sources say no",     "Outlook not so good",
    "Very doubtful",
};
#define ANSWERS (int)(sizeof answers / sizeof *answers)

/* ---- the pyramid's face: the clean pyramid with the answer on it ---- */
#define PW PYR_CLEAN_W
#define PH PYR_CLEAN_H
static unsigned faces[2][PW * PH]; /* the one showing, and the next */

/* the answer's lines, stacked up from just above the base, each within the triangle at its height */
static int fit(const font *f, const char *msg, int n, char lines[4][40]) {
    float lh = (float)f->cap * 1.55f, base = PYR_BASE_Y - 10;
    const char *p = msg;
    for (int i = 0; i < n; ++i) {
        float top = base - (float)(n - i) * lh, at = top + lh * .8f - PYR_APEX_Y;
        float lim = 2 * PYR_HALF * at / (PYR_BASE_Y - PYR_APEX_Y) - 12;
        int len = 0, best = -1;
        for (;;) { /* take words while they fit */
            int e = len;
            while (p[e] && p[e] != ' ') ++e;
            char cand[40];
            if (e > 39) return 0;
            for (int j = 0; j < e; ++j) cand[j] = p[j];
            cand[e] = 0;
            if ((float)text_w(f, cand) > lim) break;
            best = e;
            if (!p[e]) break;
            len = e + 1;
        }
        if (best < 0) return 0;
        for (int j = 0; j < best; ++j) lines[i][j] = p[j];
        lines[i][best] = 0;
        p += best;
        if (*p == ' ') ++p;
        if (!*p) return i == n - 1;
    }
    return 0;
}
static void make_face(unsigned *face, const char *msg) {
    for (int i = 0; i < PW * PH; ++i) face[i] = pyr_clean_px[i];
    const font *fonts[2] = { &big, &small };
    char lines[4][40];
    for (int fi = 0; fi < 2; ++fi)
        for (int n = 1; n <= 4; ++n)
            if (fit(fonts[fi], msg, n, lines)) {
                const font *f = fonts[fi];
                float lh = (float)f->cap * 1.55f, base = PYR_BASE_Y - 10;
                for (int i = 0; i < n; ++i) {
                    int y = iround(base - (float)(n - i) * lh + (float)f->cap * .3f) - PYR_CLEAN_Y;
                    int x = iround(PYR_APEX_X - (float)text_w(f, lines[i]) / 2) - PYR_CLEAN_X;
                    text(face, PW, PH, f, x, y, lines[i]);
                }
                return;
            }
}

/* ---- the game ---- */
typedef struct {
    float t;         /* seconds since start */
    float shake_t;   /* since the last shake; large when none */
    int shakes;      /* shakes so far */
    int started;     /* shaken at least once */
    int face;        /* which of faces[] shows */
    int turned;      /* turned over at least once: the start's face is gone */
    int swapped;     /* this shake's new face is on */
    int last_answer;
    float sink0;     /* the pyramid's depth and light as this shake began */
    float light0;
    float sink, light, squash; /* now */
    float level;     /* ribbons' and twinkles' strength, easing to the shake count's */
    float idle;
    int quit;
} game;
static game G;

#define SHAKE_S 0.8f   /* the ball shakes */
#define SINK_S 0.45f   /* the pyramid sinks */
#define FLIP_AT 0.3f   /* and turns over */
#define FLIP_S 0.6f
#define RISE_AT 0.9f   /* then floats up */
#define RISE_S 1.0f
#define AGAIN_S 0.6f   /* a press before this is ignored */
#define DEEP 24.0f     /* how far it sinks, px */

static void shake(game *g) {
    if (g->shake_t < AGAIN_S) return;
    g->shakes++;
    g->started = 1;
    g->shake_t = 0;
    g->swapped = 0;
    g->sink0 = g->sink, g->light0 = g->light;
    int a;
    do a = (int)(rnd() % ANSWERS);
    while (a == g->last_answer);
    g->last_answer = a;
    make_face(faces[!g->face], answers[a]);
}

static void input(game *g, const char *m) {
    g->idle = 0;
    if (m[0] == 'k' && m[1] == ' ' && m[3] == ' ') {
        int code = 0;
        for (const char *p = m + 4; *p >= '0' && *p <= '9'; ++p) code = code * 10 + (*p - '0');
        if (m[2] == 'u' && code == KEY_CENTER) shake(g); /* on release: a held key repeats its down */
        if (m[2] == 'u' && code == KEY_RETURN) g->quit = 1;
    }
}

static float target_level(int n) { return n >= 20 ? 4 : n >= 15 ? 3 : n >= 10 ? 2 : n >= 5 ? 1 : 0; }

static void step(game *g, float dt) {
    g->t += dt, g->shake_t += dt, g->idle += dt;
    if (g->idle > IDLE_QUIT_S) g->quit = 1;
    float tl = target_level(g->shakes);
    g->level += clampf(tl - g->level, -dt, dt * .8f); /* each new level eases in over a second or so */
    float s = g->shake_t;
    if (!g->started) { g->sink = 0, g->light = 1, g->squash = 1; return; }
    /* sink, turn over, rise */
    if (s < RISE_AT) {
        float u = ease_in(s / SINK_S);
        g->sink = g->sink0 + (DEEP - g->sink0) * u;
        g->light = g->light0 + (.35f - g->light0) * u;
    } else {
        float u = ease_out((s - RISE_AT) / RISE_S);
        g->sink = DEEP * (1 - u);
        g->light = .35f + .65f * u;
    }
    float f = (s - FLIP_AT) / FLIP_S;
    if (f > 0 && f < 1) {
        g->squash = absf(fcos(PI * f));
        if (f >= .5f && !g->swapped) g->swapped = 1, g->face = !g->face, g->turned = 1;
    } else {
        g->squash = 1;
        if (f >= 1 && !g->swapped) g->swapped = 1, g->face = !g->face, g->turned = 1;
    }
}

/* ---- drawing ---- */
static int in_liquid(int x, int y, float cx, float cy, float r) {
    float dx = (float)x + .5f - cx, dy = (float)y + .5f - cy;
    return dx * dx + dy * dy < r * r;
}

/* four ribbons of colour, waving through the liquid; brighter and quicker with each level */
static void ribbons(const game *g, float cx, float cy) {
    float lv = g->level;
    if (lv <= 0) return;
    static const unsigned char rc[4][3] = { { 255, 70, 170 }, { 50, 220, 255 }, { 255, 210, 50 }, { 110, 255, 110 } };
    float strength = clampf(lv, 0, 1) * (.35f + .12f * clampf(lv - 1, 0, 2));
    float speed = 1 + .5f * clampf(lv - 1, 0, 2);
    float R = LIQ_R - 3;
    for (int i = 0; i < 4; ++i) {
        float base = -60 + (float)i * 40, amp = 9 + 3 * (float)(i % 3), fr = .055f + .012f * (float)i;
        for (int x = (int)(cx - R) & ~1; x < cx + R; x += 2) {
            float yc = cy + base + amp * fsin(((float)x - cx) * fr + g->t * speed * (.7f + .2f * (float)i) + (float)i * 1.7f);
            float sh = .78f + .22f * fsin((float)x * .21f - g->t * speed * 5 + (float)i * 2.1f);
            float glint = sh > .985f ? 1.5f : 1;
            for (int y = ((int)yc - 8) & ~1; y <= yc + 8; y += 2) {
                float a = (1 - absf((float)y + 1 - yc) / 9) * strength * sh * glint;
                if (a <= 0) continue;
                unsigned r = (unsigned)(rc[i][0] * a), gg = (unsigned)(rc[i][1] * a), b = (unsigned)(rc[i][2] * a);
                for (int k = 0; k < 4; ++k) {
                    int X = x + (k & 1), Y = y + (k >> 1);
                    if (in_liquid(X, Y, cx, cy, R)) add_px(X, Y, r, gg, b);
                }
            }
        }
    }
}

/* twinkles: a couple at 15 shakes, a dozen from 20 */
#define TWINKLES 12
static struct { float x, y, period, phase; int size; } tw[TWINKLES];
static void twinkles(const game *g, float cx, float cy) {
    int n = g->level >= 4 ? TWINKLES : g->level >= 3 ? 3 : 0;
    float fade = g->level >= 4 ? clampf(g->level - 3, 0, 1) : clampf(g->level - 2, 0, 1);
    for (int i = 0; i < n; ++i) {
        float p = fsin((g->t / tw[i].period + tw[i].phase) * 2 * PI);
        if (p <= 0) continue;
        float a = p * p * p * (i < 3 ? clampf(g->level - 2, 0, 1) : fade);
        int x = iround(cx + tw[i].x), y = iround(cy + tw[i].y), s = tw[i].size;
        for (int d = -s; d <= s; ++d) {
            float f = a * (1 - (float)(d < 0 ? -d : d) / (float)(s + 1));
            unsigned v = (unsigned)(255 * f);
            add_px(x + d, y, v, v, v), add_px(x + d, y + 1, v, v, v);
            if (d) add_px(x, y + d, v, v, v), add_px(x + 1, y + d, v, v, v);
        }
        unsigned c = (unsigned)(255 * a);
        add_px(x - 1, y - 1, c / 2, c / 2, c / 2), add_px(x + 2, y + 2, c / 2, c / 2, c / 2);
    }
}
static void place_twinkles(void) {
    for (int i = 0; i < TWINKLES;) {
        float a = frand() * 2 * PI, r = 18 + frand() * (LIQ_R - 26);
        float x = fcos(a) * r, y = fsin(a) * r;
        /* off the pyramid's face */
        float py = y + BALL_CY, t = (py - PYR_APEX_Y) / (PYR_BASE_Y - PYR_APEX_Y);
        if (t > -.1f && t < 1.1f && absf(x + BALL_CX - PYR_APEX_X) < PYR_HALF * t + 8) continue;
        tw[i].x = x, tw[i].y = y, tw[i].period = 1.1f + frand() * 1.4f, tw[i].phase = frand();
        tw[i].size = 3 + (int)(rnd() % 3);
        ++i;
    }
}

/* the pyramid, squashed across its middle as it turns, sunk and dimmed in the liquid */
static void pyramid(const game *g, float bx, float by) {
    const unsigned *src = g->turned ? faces[g->face] : pyr_start_px;
    float bob_x = 1.2f * fsin(g->t * 2 * PI / 4.7f), bob_y = 1.5f * fsin(g->t * 2 * PI / 3.2f);
    int ox = iround(bx - BALL_CX + bob_x), oy = iround(by - BALL_CY + bob_y + g->sink);
    unsigned k = (unsigned)(256 * clampf(g->light, 0, 1));
    float sq = g->squash < .02f ? .02f : g->squash;
    float mid = PYR_APEX_X - PYR_CLEAN_X; /* the turn's axis, in the sprite */
    float cx = bx, cy = by, R = LIQ_R - 1;
    for (int y = 0; y < PH; ++y) {
        int Y = PYR_CLEAN_Y + oy + y;
        if ((unsigned)Y >= H) continue;
        int x0 = (int)(mid - mid * sq), x1 = (int)(mid + ((float)PW - mid) * sq) + 1;
        for (int x = x0; x < x1 && x < PW; ++x) {
            int sx = sq >= .999f ? x : iround(mid + ((float)x - mid) / sq);
            if ((unsigned)sx >= PW) continue;
            unsigned s = src[y * PW + sx];
            int X = PYR_CLEAN_X + ox + x;
            if (!s || (unsigned)X >= W || !in_liquid(X, Y, cx, cy, R)) continue;
            canvas[Y * W + X] = over(canvas[Y * W + X], s, k);
        }
    }
}

static unsigned prompt[W * 24];
static void render(const game *g) {
    for (int i = 0; i < W * H; ++i) canvas[i] = bg_px[i];
    float sx = 0, sy = 0;
    if (g->started && g->shake_t < SHAKE_S) {
        float env = 1 - g->shake_t / SHAKE_S, a = 6 * env;
        sx = a * fsin(g->shake_t * 2 * PI * 8);
        sy = a * .45f * fsin(g->shake_t * 2 * PI * 11 + 1);
    }
    int ox = iround(sx), oy = iround(sy);
    blit(ball_px, BALL_W, BALL_H, BALL_X + ox, BALL_Y + oy);
    float bx = BALL_CX + (float)ox, by = BALL_CY + (float)oy;
    ribbons(g, bx, by);
    twinkles(g, bx, by);
    pyramid(g, bx, by);
    blit(title_px, TITLE_W, TITLE_H, TITLE_X, TITLE_Y);
    if (g->started) blit(prompt, W, 24, 0, 296);
}

static void init(game *g) {
    *g = (game){ 0 };
    g->shake_t = 1e9f;
    g->light = 1, g->squash = 1;
    g->last_answer = -1;
    place_twinkles();
    const char *p = "Press centre button to shake";
    text(prompt, W, 24, &small, (W - text_w(&small, p)) / 2, 3, p);
}

#ifdef HOST
/* ---- preview: a scripted session to PPM frames, 30 a second ---- */
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/tmp/magic8";
    int frames = argc > 2 ? atoi(argv[2]) : 30 * 40;
    rng ^= 12345;
    init(&G);
    /* presses: one, then a pause on each level's threshold to look at it */
    static float at[64];
    int n = 0;
    float t = 2.5f;
    at[n++] = t;                       /* the first shake */
    t += 3.2f;
    for (int i = 2; i <= 22 && n < 64; ++i) {
        at[n++] = t;
        t += (i == 5 || i == 10 || i == 15 || i == 20) ? 3.2f : 1.0f;
    }
    int ai = 0;
    char path[256];
    for (int f = 0; f < frames; ++f) {
        float now = (float)f / 30;
        while (ai < n && at[ai] <= now) input(&G, "k d 218"), input(&G, "k u 218"), ++ai;
        for (int k = 0; k < 4; ++k) step(&G, 1.0f / 120);
        render(&G);
        snprintf(path, sizeof path, "%s/f%04d.ppm", dir, f);
        FILE *o = fopen(path, "wb");
        if (!o) return 1;
        fprintf(o, "P6 %d %d 255\n", W, H);
        for (int i = 0; i < W * H; ++i) fputc(canvas[i] >> 16 & 255, o), fputc(canvas[i] >> 8 & 255, o), fputc(canvas[i] & 255, o);
        fclose(o);
    }
    printf("%d shakes\n", G.shakes);
    return 0;
}

#else
/* ---- the device: raw MIPS o32 syscalls (after q2-fidget) ---- */

long sc(long n, long a, long b, long c, long d, long e, long f);
__asm__(".text\n.set noreorder\n.globl sc\nsc:\n"
        "move $2, $4\nmove $4, $5\nmove $5, $6\nmove $6, $7\n"
        "lw $7, 16($29)\nlw $8, 20($29)\nlw $9, 24($29)\n"
        "addiu $29, $29, -32\nsw $8, 16($29)\nsw $9, 20($29)\n"
        "syscall\naddiu $29, $29, 32\n"
        "beqz $7, 1f\nnop\nsubu $2, $0, $2\n1: jr $31\nnop\n"
        ".globl __start\n__start:\n"
        "lw $4, 0($29)\naddiu $5, $29, 4\nli $8, -8\nand $29, $29, $8\naddiu $29, $29, -32\n"
        "jal main\nnop\nmove $4, $2\nli $2, 4246\nsyscall\n1: b 1b\nnop\n.set reorder\n");

#define SYS_open 4005
#define SYS_unlink 4010
#define SYS_ioctl 4054
#define SYS_mmap 4090
#define SYS_bind 4169
#define SYS_recv 4175
#define SYS_socket 4183
#define SYS_poll 4188
#define SYS_clock_gettime 4263
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOGET_FSCREENINFO 0x4602
#define FBIOPAN_DISPLAY 0x4606
#define O_RDWR 2
#define O_CLOEXEC 0x80000
#define MSG_DONTWAIT 0x40

void *memset(void *p, int v, __SIZE_TYPE__ n) {
    volatile unsigned char *d = p;
    while (n--) *d++ = (unsigned char)v;
    return p;
}
void *memcpy(void *p, const void *s, __SIZE_TYPE__ n) {
    volatile unsigned char *d = p;
    const unsigned char *q = s;
    while (n--) *d++ = *q++;
    return p;
}

static long long now_ms(void) {
    long ts[2];
    sc(SYS_clock_gettime, 1, (long)ts, 0, 0, 0, 0); /* CLOCK_MONOTONIC */
    return (long long)ts[0] * 1000 + ts[1] / 1000000;
}

int main(int argc, char **argv) {
    (void)argc, (void)argv;
    unsigned var[40], fix[17];
    int fb = (int)sc(SYS_open, (long)"/dev/fb0", O_RDWR | O_CLOEXEC, 0, 0, 0, 0);
    if (fb < 0 || sc(SYS_ioctl, fb, FBIOGET_VSCREENINFO, (long)var, 0, 0, 0) ||
        sc(SYS_ioctl, fb, FBIOGET_FSCREENINFO, (long)fix, 0, 0, 0))
        return 1;
    unsigned line = fix[11] / 4, y0 = var[5], back = y0 ? 0 : W; /* the page not showing */
    /* the Q2's panel only: 320 x 375 portrait, 32 bpp, red at 16, two pages */
    if (var[0] != H || var[1] != W || var[3] < 2 * W || var[6] != 32 || var[8] != 16 || line < H ||
        2 * W * line * 4 > fix[5])
        return 1;
    unsigned *mem = (unsigned *)sc(SYS_mmap, 0, (long)fix[5], 3, 1, fb, 0); /* RW, MAP_SHARED */
    if ((long)mem < 0 && (long)mem > -4096) return 1;

    struct { unsigned short family; char path[108]; } addr = { 1, INPUT_SOCK }; /* AF_UNIX */
    int sock = (int)sc(SYS_socket, 1, 1, 0, 0, 0, 0); /* SOCK_DGRAM, MIPS numbering */
    sc(SYS_unlink, (long)INPUT_SOCK, 0, 0, 0, 0, 0);
    if (sock >= 0) sc(SYS_bind, sock, (long)&addr, sizeof addr, 0, 0, 0);

    rng ^= (unsigned)now_ms() * 2654435761u;
    if (!rng) rng = 1;
    init(&G);
    long long last = now_ms(), acc = 0, next = last;
    while (!G.quit) {
        long long t = now_ms();
        int wait = next > t ? (int)(next - t) : 0;
        struct { int fd; short events, revents; } p = { sock, 1, 0 };
        sc(SYS_poll, (long)&p, sock >= 0, wait, 0, 0, 0);
        char msg[64];
        for (long n; sock >= 0 && (n = sc(SYS_recv, sock, (long)msg, sizeof msg - 1, MSG_DONTWAIT, 0, 0)) > 0;)
            msg[n] = 0, input(&G, msg);
        t = now_ms();
        if (t < next) continue;
        acc += t - last, last = t;
        if (acc > 100) acc = 100; /* after a stall, no catching up in one go */
        for (; acc >= 8; acc -= 8) step(&G, 0.008f);
        render(&G);
        /* turned clockwise onto the portrait panel: view (x, y) is panel (H-1-y, x) */
        unsigned *page = mem + back * line;
        for (int py = 0; py < W; ++py) {
            unsigned *row = page + py * line;
            const unsigned *src = canvas + (H - 1) * W + py;
            for (int px = 0; px < H; ++px, src -= W) row[px] = *src;
        }
        var[5] = back;
        sc(SYS_ioctl, fb, FBIOPAN_DISPLAY, (long)var, 0, 0, 0);
        back = back ? 0 : W;
        next = t + 33;
    }
    if (var[5] != y0) var[5] = y0, sc(SYS_ioctl, fb, FBIOPAN_DISPLAY, (long)var, 0, 0, 0);
    sc(SYS_unlink, (long)INPUT_SOCK, 0, 0, 0, 0, 0);
    return 0;
}
#endif
