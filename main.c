#include <ppu-types.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>
#include <rsx/rsx.h>
#include <io/pad.h>

#define COLS 32
#define ROWS 18

static gcmContextData *ctx;
static u32 *fb[2], W, H;
static int cur = 0, running = 1;

static int sx[COLS*ROWS], sy[COLS*ROWS], len, dx, dy, fx, fy, dead, paused;

static void on_event(u64 status, u64 param, void *data) {
    if (status == SYSUTIL_EXIT_GAME) running = 0;
}

static void init_video(void) {
    videoState state;
    videoResolution res;
    videoConfiguration cfg;
    u32 i, offset;

    rsxInit(&ctx, 0x10000, 1024*1024, memalign(1024*1024, 1024*1024));
    videoGetState(0, 0, &state);
    videoGetResolution(state.displayMode.resolution, &res);
    W = res.width; H = res.height;

    memset(&cfg, 0, sizeof(cfg));
    cfg.resolution = state.displayMode.resolution;
    cfg.format = VIDEO_BUFFER_FORMAT_XRGB;
    cfg.aspect = state.displayMode.aspect;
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
    len = 4; dx = 1; dy = 0; dead = 0; paused = 0;
    for (i = 0; i < len; i++) { sx[i] = 8 - i; sy[i] = 9; }
    place_food();
}

static void step(void) {
    int i, nx = sx[0] + dx, ny = sy[0] + dy;
    int grow = (nx == fx && ny == fy);

    if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS) { dead = 1; return; }
    for (i = 0; i < len - (grow ? 0 : 1); i++)
        if (sx[i] == nx && sy[i] == ny) { dead = 1; return; }

    if (grow) len++;
    for (i = len - 1; i > 0; i--) { sx[i] = sx[i-1]; sy[i] = sy[i-1]; }
    sx[0] = nx; sy[0] = ny;
    if (grow) {
        if (len == COLS * ROWS) dead = 1;
        else place_food();
    }
}

static void draw(void) {
    int i, c, ox, oy;
    c = (W * 9 / 10) / COLS;
    if ((int)(H * 9 / 10) / ROWS < c) c = (H * 9 / 10) / ROWS;
    ox = (W - c * COLS) / 2; oy = (H - c * ROWS) / 2;

    rect(0, 0, W, H, 0x101018);
    rect(ox, oy, c * COLS, c * ROWS, dead ? 0x401010 : 0x202830);
    rect(ox + fx * c + 2, oy + fy * c + 2, c - 4, c - 4, 0xE04040);
    for (i = 0; i < len; i++)
        rect(ox + sx[i] * c + 1, oy + sy[i] * c + 1, c - 2, c - 2,
             i == 0 ? 0xA0FF80 : 0x40C040);
}

int main(void) {
    padInfo info;
    padData pad;
    int frame = 0, ndx = 1, ndy = 0, start_was = 0;

    init_video();
    ioPadInit(7);
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_event, NULL);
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
                if (pad.BTN_START && !start_was) {
                    if (dead) { reset(); ndx = 1; ndy = 0; }
                    else paused = !paused;
                }
                start_was = pad.BTN_START;
                if (pad.BTN_SELECT) running = 0;
            }
        }
        if (++frame >= 8) {
            frame = 0;
            if (!dead && !paused) { dx = ndx; dy = ndy; step(); }
        }
        draw();
        flip();
    }
    ioPadEnd();
    return 0;
}
