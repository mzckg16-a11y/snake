#include <ppu-types.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <sys/time.h>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>
#include <rsx/rsx.h>
#include <io/pad.h>
#include <audio/audio.h>
#include "assets.h"

#define COLS 24
#define ROWS 14
#define MAXL (COLS*ROWS)
enum { MENU, PLAY, PAUSE, OVER, CLEAR };
enum { sTITLE, sSTART, sLEVEL, sSKIN, sBOARD, sSPEED, sLANG, sSOUND, sLNAME, sON, sOFF,
       sNORMAL, sFAST, sROCKET, sGREEN, sBLUE, sRAIN, sTIGER, sGRASS, sDESERT, sNIGHT, sICE,
       sSCORE, sBEST, sTIME, sDEATHS, sPAUSE, sOVER, sCLEAR, sPRESS, sFOOD };

static gcmContextData *ctx;
static u32 *fb[2], *bg, W, H;
static int cur = 0, running = 1, state = MENU, dirty = 1;
static int sel = 0, level = 0, skin = 0, board = 0, speed = 1, lang = 1, snd = 1;
static int sx[MAXL], sy[MAXL], px[MAXL], py[MAXL], len, dx, dy, q[2][2], qn;
static int fx, fy, ftype, score, best, deaths, eaten, ms_played, acc;
static char wall[ROWS][COLS];
static int C, OX, OY;

static u32 port;
static audioPortConfig acfg;
static int wblock, freq, left, phase;

static void beep(int f, int ms) { if (snd) { freq = f; left = ms * 48; } }

static void feed_audio(void) {
    float *base = (float*)(u64)acfg.audioDataStart;
    int target = ((int)*(u64*)(u64)acfg.readIndex + 6) % 8, s;
    while (wblock != target) {
        float *out = base + wblock * AUDIO_BLOCK_SAMPLES * 2;
        for (s = 0; s < AUDIO_BLOCK_SAMPLES; s++) {
            float v = 0.0f;
            if (left > 0) { left--; v = (phase++ % (48000/freq)) < 24000/freq ? 0.1f : -0.1f; }
            out[s*2] = out[s*2+1] = v;
        }
        wblock = (wblock + 1) % 8;
    }
}

static void on_event(u64 status, u64 param, void *data) {
    if (status == SYSUTIL_EXIT_GAME) running = 0;
}

static void init_all(void) {
    videoState st;
    videoResolution res;
    videoConfiguration cfg;
    audioPortParam p;
    u32 i, offset;
    ctx = rsxInit(0x10000, 1024*1024, memalign(1024*1024, 1024*1024));
    videoGetState(0, 0, &st);
    memset(&cfg, 0, sizeof(cfg));
    cfg.resolution = 2; /* 720p: faster */
    cfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    cfg.aspect = st.displayMode.aspect;
    cfg.pitch = 1280 * 4;
    if (videoConfigure(0, &cfg, NULL, 0) != 0) {
        cfg.resolution = st.displayMode.resolution;
        videoGetResolution(cfg.resolution, &res);
        cfg.pitch = res.width * 4;
        videoConfigure(0, &cfg, NULL, 0);
    }
    videoGetResolution(cfg.resolution, &res);
    W = res.width; H = res.height;
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (i = 0; i < 2; i++) {
        fb[i] = (u32*)rsxMemalign(64, W * H * 4);
        rsxAddressToOffset(fb[i], &offset);
        gcmSetDisplayBuffer(i, offset, W * 4, W, H);
    }
    gcmResetFlipStatus();
    bg = (u32*)memalign(128, W * H * 4);

    audioInit();
    memset(&p, 0, sizeof(p));
    p.numChannels = AUDIO_PORT_2CH;
    p.numBlocks = AUDIO_BLOCK_8;
    p.level = 1.0f;
    audioPortOpen(&p, &port);
    audioGetPortConfig(port, &acfg);
    audioPortStart(port);
    ioPadInit(7);
}

static void flip(void) {
    gcmSetFlip(ctx, cur);
    rsxFlushBuffer(ctx);
    gcmSetWaitFlip(ctx);
    while (gcmGetFlipStatus() != 0) usleep(200);
    gcmResetFlipStatus();
    cur ^= 1;
}

static void box(u32 *d, int x, int y, int w, int h, u32 c) {
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++) d[j * W + i] = c;
}

static void disc(u32 *d, int cx, int cy, int r, u32 c) {
    int x, y, w = r;
    for (y = 0; y <= r; y++) {
        while (w > 0 && w*w + y*y > r*r) w--;
        for (x = cx - w; x <= cx + w; x++) d[(cy+y)*W + x] = d[(cy-y)*W + x] = c;
    }
}

/* draw a pre-rendered image; blends with the background copy, never reads video memory */
static void glyph(int id, int x, int y, u32 c) {
    int i, j;
    for (j = 0; j < TH; j++)
        for (i = 0; i < GW[id]; i++) {
            u32 a = GD[id][j*GW[id] + i], o, k;
            if (a < 16) continue;
            k = (y+j)*W + x + i; o = bg[k];
            fb[cur][k] = ((((c&0xFF00FF)*a + (o&0xFF00FF)*(255-a)) >> 8) & 0xFF00FF) |
                         ((((c&0x00FF00)*a + (o&0x00FF00)*(255-a)) >> 8) & 0x00FF00);
        }
}

#define ID(s) ((s) + lang * NSTR)
static void word(int s, int cx, int y, u32 c) { glyph(ID(s), cx - GW[ID(s)]/2, y, c); }

/* draws digits, returns width; ':' is 10, '/' is 11 */
static int number(int v, int x, int y, u32 c) {
    int d[10], n = 0, start = x;
    do { d[n++] = v % 10; v /= 10; } while (v);
    while (n--) { int id = 2*NSTR + d[n]; glyph(id, x, y, c); x += GW[id] - 1; }
    return x - start;
}

static void stat(int s, int v, int cx, int y, u32 c) {
    word(s, cx, y, 0xB0BEC5);
    number(v, cx - 10, y + 40, c);
}

static void build_walls(void) {
    int x, y;
    memset(wall, 0, sizeof(wall));
    for (y = 0; y < ROWS; y++)
        for (x = 0; x < COLS; x++) {
            int w = 0;
            if (level == 1) w = (y == 3 || y == 10) && x > 5 && x < 18;
            if (level == 2) w = (x % 6 == 3) && (y % 5 == 2 || y % 5 == 3);
            if (level == 3) w = (x == 12 && (y < 5 || y > 9)) || (y == 4 && (x < 6 || x > 17));
            if (level == 4) w = (x == 0 || y == 0 || x == COLS-1 || y == ROWS-1 || (x % 5 == 2 && y % 4 == 1));
            wall[y][x] = w;
        }
}

static void place_food(void) {
    int i, hit;
    do {
        fx = rand() % COLS; fy = rand() % ROWS;
        hit = wall[fy][fx];
        for (i = 0; i < len; i++) if (sx[i] == fx && sy[i] == fy) hit = 1;
    } while (hit);
    i = rand() % 10;
    ftype = i < 4 ? 0 : i < 7 ? 1 : i < 9 ? 2 : 3;
}

static void start_level(void) {
    int i;
    build_walls();
    len = 4; dx = 1; dy = 0; qn = 0; eaten = 0; acc = 0;
    for (i = 0; i < len; i++) { sx[i] = px[i] = 6 - i; sy[i] = py[i] = 7; }
    place_food();
    state = PLAY; dirty = 1;
    beep(660, 150);
}

static void die(void) {
    state = OVER; deaths++;
    if (score > best) best = score;
    beep(150, 450);
}

static void step(void) {
    static const int pts[4] = {1, 2, 3, 5};
    int i, nx, ny, grow;
    if (qn) { dx = q[0][0]; dy = q[0][1]; q[0][0] = q[1][0]; q[0][1] = q[1][1]; qn--; }
    memcpy(px, sx, sizeof(sx)); memcpy(py, sy, sizeof(sy));
    nx = (sx[0] + dx + COLS) % COLS; ny = (sy[0] + dy + ROWS) % ROWS;
    grow = (nx == fx && ny == fy);
    if (wall[ny][nx]) { die(); return; }
    for (i = 0; i < len - (grow ? 0 : 1); i++)
        if (sx[i] == nx && sy[i] == ny) { die(); return; }
    if (grow && len < MAXL - 1) { px[len] = sx[len-1]; py[len] = sy[len-1]; len++; }
    for (i = len - 1; i > 0; i--) { sx[i] = sx[i-1]; sy[i] = sy[i-1]; }
    sx[0] = nx; sy[0] = ny;
    if (grow) {
        score += pts[ftype]; eaten++;
        if (score > best) best = score;
        beep(500 + ftype * 250, 80);
        if (eaten >= 10 && level < 4) { state = CLEAR; beep(1200, 400); }
        else place_food();
    }
}

static void build_bg(void) {
    static const u32 A[4] = {0x2E5D34, 0xC2A063, 0x1A1F3A, 0xBFE3F0};
    static const u32 B[4] = {0x336639, 0xCCAA6E, 0x202648, 0xD0ECF6};
    int x, y;
    for (y = 0; y < (int)H; y++)
        box(bg, 0, y, W, 1, ((10 + y*20/H) << 16) | ((14 + y*24/H) << 8) | (30 + y*50/H));
    if (state == MENU) { box(bg, W/2 - 320, 90, 640, H - 110, 0x101830); return; }
    box(bg, OX - 4, OY - 4, COLS*C + 8, ROWS*C + 8, 0x4FC3F7);
    for (y = 0; y < ROWS; y++)
        for (x = 0; x < COLS; x++) {
            box(bg, OX + x*C, OY + y*C, C, C, (x+y) % 2 ? A[board] : B[board]);
            if (wall[y][x]) {
                box(bg, OX + x*C + 1, OY + y*C + 1, C - 2, C - 2, 0x6D4C41);
                box(bg, OX + x*C + 4, OY + y*C + 4, C - 8, C - 8, 0x8D6E63);
            }
        }
}

static u32 body_color(int i) {
    static const u32 R[6] = {0xF44336, 0xFF9800, 0xFFEB3B, 0x4CAF50, 0x2196F3, 0x9C27B0};
    if (skin == 0) return i % 2 ? 0x43A047 : 0x8BC34A;
    if (skin == 1) return i % 2 ? 0x1E88E5 : 0x4DD0E1;
    if (skin == 2) return R[i % 6];
    return i % 3 ? 0xFB8C00 : 0x212121;
}

static void draw_food(void) {
    int x = OX + fx*C + C/2, y = OY + fy*C + C/2, r = C*2/5;
    u32 *d = fb[cur];
    if (ftype == 0) {          /* apple */
        disc(d, x, y+2, r, 0xE53935); box(d, x, y-r-2, 4, 8, 0x5D4037); disc(d, x+8, y-r, 4, 0x66BB6A);
    } else if (ftype == 1) {   /* cherries */
        disc(d, x-7, y+6, r/2+1, 0xD81B60); disc(d, x+8, y+4, r/2+1, 0xC2185B);
        box(d, x-7, y-r, 3, r, 0x558B2F); box(d, x+6, y-r, 3, r, 0x558B2F); box(d, x-7, y-r, 16, 3, 0x558B2F);
    } else if (ftype == 2) {   /* orange */
        disc(d, x, y, r, 0xFB8C00); disc(d, x-4, y-4, r/4, 0xFFCC80);
    } else {                   /* golden diamond */
        int i;
        for (i = -r; i <= r; i++) { int w = r - abs(i); box(d, x - w, y + i, w*2 + 1, 1, i < 0 ? 0xFFF176 : 0xFFC107); }
    }
}

static void draw_game(int interval) {
    int i, cx[2], cy[2];
    u32 *d = fb[cur];
    draw_food();
    for (i = len - 1; i >= 0; i--) {
        int ax = sx[i], ay = sy[i];
        int x = OX + ax*C + C/2, y = OY + ay*C + C/2;
        if (abs(ax - px[i]) <= 1 && abs(ay - py[i]) <= 1 && state != OVER) {  /* smooth move */
            x -= (ax - px[i]) * C * (interval - acc) / interval;
            y -= (ay - py[i]) * C * (interval - acc) / interval;
        }
        disc(d, x, y, i ? C/2 - 2 : C/2, i ? body_color(i) : 0xFFD54F);
        if (i == 0) { cx[0] = x; cy[0] = y; }
    }
    for (i = -1; i <= 1; i += 2) {
        cx[1] = cx[0] + dx*C/6 + dy*i*C/5; cy[1] = cy[0] + dy*C/6 + dx*i*C/5;
        disc(d, cx[1], cy[1], C/8, 0xFFFFFF);
        disc(d, cx[1] + dx*2, cy[1] + dy*2, C/16, 0x000000);
    }
    stat(sSCORE, score, W/12, 8, 0xFFFFFF);
    stat(sBEST, best, W*3/12, 8, 0xFFD54F);
    stat(sLEVEL, level + 1, W*5/12, 8, 0x9CCC65);
    stat(sFOOD, eaten, W*7/12, 8, 0xFF8A65);
    stat(sDEATHS, deaths, W*9/12, 8, 0xEF5350);
    word(sTIME, W*11/12, 8, 0xB0BEC5);
    {
        int s = ms_played / 1000, x = W*11/12 - 40;
        x += number(s / 60, x, 48, 0x80D8FF);
        glyph(2*NSTR + 10, x, 48, 0x80D8FF); x += GW[2*NSTR + 10];
        if (s % 60 < 10) x += number(0, x, 48, 0x80D8FF);
        number(s % 60, x, 48, 0x80D8FF);
    }
    if (state == PAUSE) word(sPAUSE, W/2, H/2, 0xFFFFFF);
    if (state == OVER) { word(sOVER, W/2, H/2 - 40, 0xFF5252); word(sPRESS, W/2, H/2 + 20, 0xFFFFFF); }
    if (state == CLEAR) { word(sCLEAR, W/2, H/2 - 40, 0x76FF03); word(sPRESS, W/2, H/2 + 20, 0xFFFFFF); }
}

static void draw_menu(void) {
    static const int name[7] = {sSTART, sLEVEL, sSKIN, sBOARD, sSPEED, sLANG, sSOUND};
    int i;
    word(sTITLE, W/2, 30, 0x9CFF57);
    for (i = 0; i < 7; i++) {
        int y = 120 + i*65, L = lang ? W/2 + 140 : W/2 - 140, V = lang ? W/2 - 140 : W/2 + 140;
        u32 c = i == sel ? 0xFFD54F : 0xCFD8DC;
        word(name[i], i ? L : W/2, y, c);
        if (i == 1) number(level + 1, V - 10, y, c);
        if (i == 2) word(sGREEN + skin, V, y, c);
        if (i == 3) word(sGRASS + board, V, y, c);
        if (i == 4) word(sNORMAL + speed, V, y, c);
        if (i == 5) word(sLNAME, V, y, c);
        if (i == 6) word(snd ? sON : sOFF, V, y, c);
        if (i == sel) { glyph(2*NSTR + 13, W/2 - 300, y, c); glyph(2*NSTR + 12, W/2 + 280, y, c); }
    }
    for (i = 0; i < 6; i++) disc(fb[cur], W/2 - 100 + i*36, H - 50, 17, body_color(i));
}

static void change(int d) {
    if (sel == 1) level = (level + d + 5) % 5;
    if (sel == 2) skin = (skin + d + 4) % 4;
    if (sel == 3) board = (board + d + 4) % 4;
    if (sel == 4) speed = (speed + d + 3) % 3;
    if (sel == 5) lang ^= 1;
    if (sel == 6) snd ^= 1;
    beep(900, 40);
}

int main(void) {
    padInfo info;
    padData pad;
    struct timeval now, last;
    int keys = 0, held = 0, interval = 100;

    init_all();
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_event, NULL);
    C = (H - 120) / ROWS;
    if ((int)(W - 40) / COLS < C) C = (W - 40) / COLS;
    OX = (W - C*COLS) / 2; OY = 105;
    gettimeofday(&last, NULL);
    srand(last.tv_usec);

    while (running) {
        int press, dt, old = state;
        sysUtilCheckCallback();
        ioPadGetInfo(&info);
        if (info.status[0]) {
            ioPadGetData(0, &pad);
            if (pad.len > 0)
                keys = pad.BTN_UP | pad.BTN_DOWN<<1 | pad.BTN_LEFT<<2 | pad.BTN_RIGHT<<3 |
                       pad.BTN_CROSS<<4 | pad.BTN_START<<5 | pad.BTN_SELECT<<6 | pad.BTN_CIRCLE<<7;
        }
        press = keys & ~held; held = keys;
        gettimeofday(&now, NULL);
        dt = (now.tv_sec - last.tv_sec)*1000 + (now.tv_usec - last.tv_usec)/1000;
        last = now;
        if (dt < 0 || dt > 100) dt = 16;

        if (state == MENU) {
            if (press & 1) { sel = (sel + 6) % 7; beep(700, 30); }
            if (press & 2) { sel = (sel + 1) % 7; beep(700, 30); }
            if (press & 4) change(-1);
            if (press & 8) change(1);
            if (press & 16) { if (sel == 0) { score = 0; ms_played = 0; start_level(); } else change(1); }
            if (press & 64) running = 0;
        } else {
            if (press & (64|128)) { state = MENU; dirty = 1; }
            if ((press & 32) && (state == PLAY || state == PAUSE)) state = state == PLAY ? PAUSE : PLAY;
            if ((press & 16) && state == OVER) { score = 0; ms_played = 0; start_level(); }
            if ((press & 16) && state == CLEAR) { level++; start_level(); }
        }
        interval = 135 - speed*30 - level*4;
        if (state == PLAY) {
            int i;
            for (i = 0; i < 4; i++) if (press & (1 << i)) {
                int nx = i == 2 ? -1 : i == 3 ? 1 : 0, ny = i == 0 ? -1 : i == 1 ? 1 : 0;
                int lx = qn ? q[qn-1][0] : dx, ly = qn ? q[qn-1][1] : dy;
                if (qn < 2 && nx != -lx && ny != -ly) { q[qn][0] = nx; q[qn][1] = ny; qn++; }
            }
            ms_played += dt; acc += dt;
            if (acc >= interval) { acc -= interval; if (acc >= interval) acc = 0; step(); }
        }
        if (old != state && state == MENU) dirty = 1;
        if (dirty) { build_bg(); dirty = 0; }
        feed_audio();
        memcpy(fb[cur], bg, W * H * 4);
        if (state == MENU) draw_menu(); else draw_game(interval);
        flip();
    }
    audioPortStop(port);
    audioPortClose(port);
    audioQuit();
    ioPadEnd();
    return 0;
}
