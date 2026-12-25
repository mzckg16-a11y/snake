#include <ppu-types.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <malloc.h>
#include <unistd.h>
#include <time.h>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>
#include <rsx/rsx.h>
#include <io/pad.h>
#include <audio/audio.h>

#define COLS 32
#define ROWS 18
enum { TITLE, PLAY, PAUSE, OVER };

static gcmContextData *ctx;
static u32 *fb[2], W, H;
static int cur = 0, running = 1, state = TITLE;
static int sx[COLS*ROWS], sy[COLS*ROWS], len, dx, dy, ndx, ndy, fx, fy;
static int score, best, secs;

static u32 port;
static audioPortConfig acfg;
static int wblock, note_n = 0, note_i = 0, note_left = 0, phase = 0, notes[4], lens[4];

/* sound */
static void init_audio(void) {
    audioPortParam p;
    audioInit();
    memset(&p, 0, sizeof(p));
    p.numChannels = AUDIO_PORT_2CH;
    p.numBlocks = AUDIO_BLOCK_8;
    p.level = 1.0f;
    audioPortOpen(&p, &port);
    audioGetPortConfig(port, &acfg);
    audioPortStart(port);
}

static void play(int a, int b, int c, int ms) {
    notes[0] = a; notes[1] = b; notes[2] = c;
    note_n = c ? 3 : (b ? 2 : 1);
    lens[0] = lens[1] = lens[2] = ms * 48;
    note_i = 0; note_left = lens[0];
}

static void feed_audio(void) {
    float *base = (float*)(u64)acfg.audioDataStart;
    int r = (int)*(u64*)(u64)acfg.readIndex;
    int target = (r + 5) % 8, s;
    while (wblock != target) {
        float *out = base + wblock * AUDIO_BLOCK_SAMPLES * 2;
        for (s = 0; s < AUDIO_BLOCK_SAMPLES; s++) {
            float v = 0.0f;
            if (note_i < note_n) {
                int period = 48000 / notes[note_i];
                v = (phase++ % period) < period / 2 ? 0.12f : -0.12f;
                if (--note_left <= 0 && ++note_i < note_n) note_left = lens[note_i];
            }
            out[s*2] = out[s*2+1] = v;
        }
        wblock = (wblock + 1) % 8;
    }
}

/* video */
static void on_event(u64 status, u64 param, void *data) {
    if (status == SYSUTIL_EXIT_GAME) running = 0;
}

static void init_video(void) {
    videoState st;
    videoResolution res;
    videoConfiguration cfg;
    u32 i, offset;
    ctx = rsxInit(0x10000, 1024*1024, memalign(1024*1024, 1024*1024));
    videoGetState(0, 0, &st);
    videoGetResolution(st.displayMode.resolution, &res);
    W = res.width; H = res.height;
    memset(&cfg, 0, sizeof(cfg));
    cfg.resolution = st.displayMode.resolution;
    cfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    cfg.aspect = st.displayMode.aspect;
    cfg.pitch = W * 4;
    videoConfigure(0, &cfg, NULL, 0);
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (i = 0; i < 2; i++) {
        fb[i] = (u32*)rsxMemalign(64, W * H * 4);
        rsxAddressToOffset(fb[i], &offset);
        gcmSetDisplayBuffer(i, offset, W * 4, W, H);
    }
    gcmResetFlipStatus();
}

static void flip(void) {
    gcmSetFlip(ctx, cur);
    rsxFlushBuffer(ctx);
    gcmSetWaitFlip(ctx);
    while (gcmGetFlipStatus() != 0) usleep(200);
    gcmResetFlipStatus();
    cur ^= 1;
}

static void rect(int x, int y, int w, int h, u32 color) {
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            fb[cur][j * W + i] = color;
}

static void disc(int cx, int cy, int r, u32 color) {
    int x, y;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
            if (x*x + y*y <= r*r) fb[cur][(cy+y) * W + cx + x] = color;
}

/* 3x5 font */
static const char *CH = "ABCEGIKMNOPRSTUVX0123456789";
static const char *GL[] = {
 "010101111101101","110101110101110","011100100100011","111100110100111",
 "011100101101011","111010010010111","101101110101101","101111111101101",
 "110101101101101","010101101101010","110101110100100","110101110101101",
 "011100010001110","111010010010010","101101101101111","101101101101010",
 "101101010101101","111101101101111","010110010010111","111001111100111",
 "111001111001111","101101111001001","111100111001111","111100111101111",
 "111001001001001","111101111101111","111101111001111"};

static void draw_text(int x, int y, int s, const char *t, u32 color) {
    int i;
    for (; *t; t++, x += 4*s) {
        const char *p = strchr(CH, *t);
        if (!p) continue;
        for (i = 0; i < 15; i++)
            if (GL[p - CH][i] == '1') rect(x + (i%3)*s, y + (i/3)*s, s, s, color);
    }
}

static void center(int y, int s, const char *t, u32 color) {
    draw_text((W - (strlen(t)*4 - 1) * s) / 2, y, s, t, color);
}

/* game */
static void place_food(void) {
    int i, hit;
    do {
        fx = rand() % COLS; fy = rand() % ROWS;
        for (i = 0, hit = 0; i < len; i++)
            if (sx[i] == fx && sy[i] == fy) hit = 1;
    } while (hit);
}

static void reset(void) {
    int i;
    len = 4; dx = ndx = 1; dy = ndy = 0; score = 0; secs = 0;
    for (i = 0; i < len; i++) { sx[i] = 8 - i; sy[i] = 9; }
    place_food();
}

static void die(void) {
    state = OVER;
    if (score > best) best = score;
    play(392, 294, 196, 180);
}

static void step(void) {
    int i, nx, ny, grow;
    dx = ndx; dy = ndy;
    nx = sx[0] + dx; ny = sy[0] + dy;
    grow = (nx == fx && ny == fy);
    if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS) { die(); return; }
    for (i = 0; i < len - (grow ? 0 : 1); i++)
        if (sx[i] == nx && sy[i] == ny) { die(); return; }
    if (grow && len < COLS*ROWS - 1) len++;
    for (i = len - 1; i > 0; i--) { sx[i] = sx[i-1]; sy[i] = sy[i-1]; }
    sx[0] = nx; sy[0] = ny;
    if (grow) { score++; play(880, 1320, 0, 60); place_food(); }
}

static void draw(void) {
    int i, x, y, c, ox, oy, s, px, py;
    char buf[32];
    c = (W * 9 / 10) / COLS;
    if ((int)(H * 8 / 10) / ROWS < c) c = (H * 8 / 10) / ROWS;
    ox = (W - c * COLS) / 2; oy = (H - c * ROWS) * 2 / 3;
    s = H / 120;

    rect(0, 0, W, H, 0x0B1020);
    rect(ox - 6, oy - 6, c*COLS + 12, c*ROWS + 12, 0x4A90D9);
    for (y = 0; y < ROWS; y++)
        for (x = 0; x < COLS; x++)
            rect(ox + x*c, oy + y*c, c, c, (x + y) % 2 ? 0x1E3A24 : 0x22422A);

    if (state != TITLE) {
        px = ox + fx*c + c/2; py = oy + fy*c + c/2;
        disc(px, py, c*2/5, 0xE53935);
        disc(px - c/8, py - c/8, c/10, 0xFFB0B0);
        rect(px, py - c/2, c/4, c/6, 0x66DD44);
        for (i = len - 1; i >= 0; i--) {
            px = ox + sx[i]*c + c/2; py = oy + sy[i]*c + c/2;
            disc(px, py, c/2 - 1, i == 0 ? 0xFFD54F : (i % 2 ? 0x66BB6A : 0x9CCC65));
        }
        px = ox + sx[0]*c + c/2; py = oy + sy[0]*c + c/2;
        for (i = -1; i <= 1; i += 2) {
            x = px + dx*c/6 + dy*i*c/5;
            y = py + dy*c/6 + dx*i*c/5;
            disc(x, y, c/8, 0xFFFFFF);
            disc(x, y, c/16, 0x000000);
        }
    }

    sprintf(buf, "SCORE %d", score);
    draw_text(ox, oy/3, s, buf, 0xFFFFFF);
    sprintf(buf, "TIME %d", secs);
    center(oy/3, s, buf, 0x80D8FF);
    sprintf(buf, "BEST %d", best);
    draw_text(ox + c*COLS - 36*s, oy/3, s, buf, 0xFFD54F);

    if (state == TITLE) {
        center(H/3, s*5, "SNAKE", 0x9CFF57);
        center(H*2/3, s*2, "PRESS X", 0xFFFFFF);
    } else if (state == PAUSE) {
        center(H/2, s*3, "PAUSE", 0xFFFFFF);
    } else if (state == OVER) {
        center(H/3, s*4, "GAME OVER", 0xFF5252);
        center(H*2/3, s*2, "PRESS X", 0xFFFFFF);
    }
}

int main(void) {
    padInfo info;
    padData pad;
    int frame = 0, x_was = 0, st_was = 0, delay;
    time_t last = time(NULL);

    init_video();
    init_audio();
    ioPadInit(7);
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_event, NULL);
    srand(last);
    reset();

    while (running) {
        sysUtilCheckCallback();
        ioPadGetInfo(&info);
        if (info.status[0]) {
            ioPadGetData(0, &pad);
            if (pad.len > 0) {
                if (pad.BTN_UP && !dy)    { ndx = 0;  ndy = -1; }
                if (pad.BTN_DOWN && !dy)  { ndx = 0;  ndy = 1;  }
                if (pad.BTN_LEFT && !dx)  { ndx = -1; ndy = 0;  }
                if (pad.BTN_RIGHT && !dx) { ndx = 1;  ndy = 0;  }
                if (pad.BTN_CROSS && !x_was && (state == TITLE || state == OVER)) {
                    reset(); state = PLAY; frame = 0; play(523, 659, 784, 90);
                }
                if (pad.BTN_START && !st_was) {
                    if (state == PLAY) state = PAUSE;
                    else if (state == PAUSE) state = PLAY;
                }
                x_was = pad.BTN_CROSS;
                st_was = pad.BTN_START;
                if (pad.BTN_SELECT) running = 0;
            }
        }
        if (time(NULL) != last) {
            last = time(NULL);
            if (state == PLAY) secs++;
        }
        delay = 9 - score / 5;
        if (delay < 4) delay = 4;
        if (state == PLAY && ++frame >= delay) { frame = 0; step(); }
        feed_audio();
        draw();
        flip();
    }
    audioPortStop(port);
    audioPortClose(port);
    audioQuit();
    ioPadEnd();
    return 0;
}
